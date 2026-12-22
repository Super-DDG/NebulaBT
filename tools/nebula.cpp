// nebula CLI — NebulaBT 命令行工具
//
// 用法:
//   nebula validate <tree.xml> [schema.json]
//     加载期校验:树可解析、节点已注册、端口引用的黑板键可溯源
//     (schema 声明 / 框架注入 / 树内 Output 写出)。供 CI 门禁使用。
//   nebula journal <file>
//     检查持久化的 journal(帧格式或裸 JSONL,自适应):解析容错统计、
//     事件类型分布、检查点清单——恢复前排查用。
//   nebula replay <journal-file> [--until N]
//     恢复态预演(M6):给定 journal,回答"恢复重跑会发生什么"——
//     哪些检查点会被跳过、恢复哪些黑板键、上次运行终态。不执行树,
//     无需注册业务动作;--until N 只考虑前 N 个事件(时间旅行点)。
//   nebula explain <journal-file> [task_id]
//     还原任务执行轨迹:时间线 + 节点迁移 + 失败记录。
//   nebula doc <tree.xml>
//     树 -> mermaid 流程图(自动流程文档)。

#include <nebulabt/core/engine.hpp>
#include <nebulabt/core/journal.hpp>
#include <nebulabt/core/journal_file.hpp>
#include <nebulabt/version.hpp>

#ifndef NEBULABT_NO_DOC
#include <tinyxml2.h>
#endif

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <limits>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <vector>

static bool readFile(const std::string& path, std::string* out) {
  std::ifstream f(path, std::ios::binary);
  if (!f) {
    return false;
  }
  std::ostringstream ss;
  ss << f.rdbuf();
  *out = ss.str();
  return true;
}

// 读取 journal 事件:优先帧格式(M4 JournalFileWriter 落盘),退回裸 JSONL。
// 返回可解析事件;bad 记入 badCount(帧格式下 torn_tail 也计入)
static std::vector<nebulabt::JournalEvent> loadJournalAuto(
    const std::string& path, int* okCount, int* badCount,
    std::string* tornNote = nullptr) {
  std::vector<nebulabt::JournalEvent> out;
  *okCount = 0;
  *badCount = 0;
  nlohmann::json arr;
  nebulabt::JournalFileReadStats stats;
  std::string err;
  if (nebulabt::readJournalFile(path, arr, &stats, &err) &&
      stats.good_records > 0) {
    for (const auto& e : arr) {
      try {
        out.push_back(e.get<nebulabt::JournalEvent>());
        ++(*okCount);
      } catch (const std::exception&) {
        ++(*badCount);
      }
    }
    if (stats.torn_tail && tornNote) {
      *tornNote = "torn tail discarded (power-loss window)";
    }
    return out;
  }
  // 裸 JSONL
  std::ifstream f(path);
  std::string line;
  while (std::getline(f, line)) {
    if (line.empty()) continue;
    try {
      out.push_back(
          nlohmann::json::parse(line).get<nebulabt::JournalEvent>());
      ++(*okCount);
    } catch (const std::exception&) {
      ++(*badCount);
    }
  }
  return out;
}

static int cmdValidate(int argc, char** argv) {
  bool jsonOut = false;
  std::string xmlPath, schemaPath;
  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--json") {
      jsonOut = true;
    } else if (xmlPath.empty()) {
      xmlPath = a;
    } else if (schemaPath.empty()) {
      schemaPath = a;
    } else {
      std::cerr << "usage: nebula validate <tree.xml> [schema.json] [--json]\n";
      return 2;
    }
  }
  if (xmlPath.empty()) {
    std::cerr << "usage: nebula validate <tree.xml> [schema.json] [--json]\n";
    return 2;
  }
  std::string xml;
  if (!readFile(xmlPath, &xml)) {
    std::cerr << "error: cannot read " << xmlPath << "\n";
    return 2;
  }
  nlohmann::json schema = nlohmann::json::object();
  if (!schemaPath.empty()) {
    std::string schemaText;
    if (!readFile(schemaPath, &schemaText)) {
      std::cerr << "error: cannot read " << schemaPath << "\n";
      return 2;
    }
    try {
      schema = nlohmann::json::parse(schemaText);
    } catch (const std::exception& e) {
      std::cerr << "error: schema parse: " << e.what() << "\n";
      return 2;
    }
  }

  nebulabt::Engine engine;
  const auto errors = engine.validate(xml, schema);
  if (jsonOut) {
    // 机器可读输出(M8):LLM 生成树草稿 -> validate --json -> 错误回灌
    // 修复 -> 人审入库的护栏闭环
    nlohmann::json out{
      {"file", xmlPath},
      {"ok", errors.empty()},
      {"errors", errors},
    };
    std::cout << out.dump() << "\n";
    return errors.empty() ? 0 : 1;
  }
  if (errors.empty()) {
    std::cout << xmlPath << ": OK\n";
    return 0;
  }
  for (const auto& e : errors) {
    std::cerr << "error: " << e << "\n";
  }
  std::cerr << xmlPath << ": " << errors.size() << " error(s)\n";
  return 1;
}

// nebula journal <file>:检查持久化 journal(恢复前排查;帧格式/JSONL 自适应)
static int cmdJournal(int argc, char** argv) {
  if (argc < 3) {
    std::cerr << "usage: nebula journal <file>\n";
    return 2;
  }
  int ok = 0, bad = 0;
  std::string tornNote;
  const auto events = loadJournalAuto(argv[2], &ok, &bad, &tornNote);

  int tasks = 0;
  std::string lastTask;
  std::map<std::string, int> byEvent;
  std::map<std::string, std::string> lastState;  // task_id -> finished state
  std::map<std::string, std::string> lastType;
  std::vector<std::string> checkpoints;

  for (const auto& e : events) {
    if (e.task_id.empty() || e.event.empty()) {
      ++bad;
      continue;
    }
    ++byEvent[e.event];
    if (e.task_id != lastTask) {
      ++tasks;
      lastTask = e.task_id;
    }
    lastType[e.task_id] = e.task_type;
    if (e.event == "checkpoint" && e.data.contains("id")) {
      checkpoints.push_back(e.data["id"].get<std::string>());
    }
    if (e.event == "finished" && e.data.contains("state")) {
      lastState[e.task_id] = e.data["state"].get<std::string>();
    }
  }
  (void)ok;

  std::cout << "file: " << argv[2] << "\n"
            << "events ok: " << events.size() << ", bad: " << bad << "\n";
  if (!tornNote.empty()) {
    std::cout << "note: " << tornNote << "\n";
  }
  std::cout << "tasks: " << tasks << "\n";
  for (const auto& [ev, n] : byEvent) {
    std::cout << "  " << ev << ": " << n << "\n";
  }
  for (const auto& [id, st] : lastState) {
    std::cout << "task " << id << " (" << lastType[id] << "): " << st << "\n";
  }
  if (!checkpoints.empty()) {
    std::cout << "checkpoints recorded:";
    for (const auto& c : checkpoints) std::cout << " " << c;
    std::cout << "\n";
  }
  return bad == 0 ? 0 : 1;
}

// ---------------------------------------------------------------------------
// nebula doc <tree.xml>:树 -> mermaid flowchart(自动流程文档)
// 只依赖 XML 结构,不要求节点已注册——评审/交接时给树"拍快照"。
// ---------------------------------------------------------------------------
#ifndef NEBULABT_NO_DOC
static void docWalk(tinyxml2::XMLElement* el, const std::string& parentVar,
                    int* counter, std::ostringstream* out) {
  const std::string var = "n" + std::to_string((*counter)++);
  std::string label = el->Name();
  if (const char* name = el->Attribute("name")) {
    label += " : ";
    label += name;
  }
  // 转义 mermaid 标签中的引号与方括号
  for (auto& ch : label) {
    if (ch == '"' || ch == '[' || ch == ']') ch = '\'';
  }
  *out << "  " << var << "[\"" << label << "\"]\n";
  if (!parentVar.empty()) {
    *out << "  " << parentVar << " --> " << var << "\n";
  }
  for (tinyxml2::XMLElement* child = el->FirstChildElement(); child;
       child = child->NextSiblingElement()) {
    docWalk(child, var, counter, out);
  }
}

static int cmdDoc(int argc, char** argv) {
  if (argc < 3) {
    std::cerr << "usage: nebula doc <tree.xml>\n";
    return 2;
  }
  tinyxml2::XMLDocument doc;
  if (doc.LoadFile(argv[2]) != tinyxml2::XML_SUCCESS) {
    std::cerr << "error: " << doc.ErrorStr() << "\n";
    return 2;
  }
  tinyxml2::XMLElement* root = doc.RootElement();
  if (!root) {
    std::cerr << "error: empty xml\n";
    return 2;
  }
  tinyxml2::XMLElement* bt = root->FirstChildElement("BehaviorTree");
  if (!bt) {
    std::cerr << "error: no <BehaviorTree> element\n";
    return 2;
  }
  std::ostringstream out;
  out << "flowchart TD\n";
  int counter = 0;
  for (tinyxml2::XMLElement* top = bt->FirstChildElement(); top;
       top = top->NextSiblingElement()) {
    docWalk(top, "", &counter, &out);
  }
  std::cout << out.str();
  return 0;
}
#else
static int cmdDoc(int, char**) {
  std::fprintf(stderr, "nebula doc requires tinyxml2 at build time\n");
  return 2;
}
#endif


// ---------------------------------------------------------------------------
// nebula explain <journal.jsonl> [task_id]:任务事后分析
// 时间线 + 检查点 + 终态原因;"这单为什么走了这条路"的命令行入口。
// ---------------------------------------------------------------------------
static double journalSeconds(const std::string& ts) {
  // "YYYY-MM-DD HH:MM:SS.mmm" -> 当日秒数(同一任务的相对比较够用)
  int Y, M, D, h, m, s, ms = 0;
  if (std::sscanf(ts.c_str(), "%d-%d-%d %d:%d:%d.%d", &Y, &M, &D, &h, &m, &s,
                  &ms) < 6) {
    return 0.0;
  }
  return h * 3600.0 + m * 60.0 + s + ms / 1000.0;
}

// ============================================================================
// nebula replay — 恢复态预演(M6)
//
// 读 journal(帧格式,兼容裸 JSONL),回答"恢复重跑会发生什么":
//   - 哪些 Checkpoint 会被跳过(已完成段,副作用不重复执行)
//   - 每个跳过段恢复哪些黑板键
//   - 上一次运行的终态与原因
// 不执行树(无需注册业务动作),纯 journal 分析,恢复前排查用。
// ============================================================================
struct LogOptions {
  std::string path;
  std::string task;
  size_t until = std::numeric_limits<size_t>::max();
  bool json = false;
};

static bool readLogOptions(int argc, char** argv, LogOptions& options) {
  for (int i = 2; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--json") {
      options.json = true;
    } else if (arg == "--task" && i + 1 < argc) {
      options.task = argv[++i];
      if (options.task.empty() || options.task.front() == '-') return false;
    } else if (arg == "--until" && i + 1 < argc) {
      const std::string count = argv[++i];
      const auto end = count.data() + count.size();
      const auto parsed = std::from_chars(count.data(), end, options.until);
      if (parsed.ec != std::errc() || parsed.ptr != end) return false;
    } else if (!arg.empty() && arg.front() != '-' && options.path.empty()) {
      options.path = arg;
    } else {
      return false;
    }
  }
  return !options.path.empty();
}

struct LogSelection {
  nebulabt::JournalEvent submission;
  std::vector<nebulabt::JournalEvent> events;
};

static LogSelection selectAttempt(const std::vector<nebulabt::JournalEvent>& all,
                                  const LogOptions& options, bool wholeLineage) {
  LogSelection out;
  const size_t count = std::min(all.size(), options.until);
  size_t latestSubmission = count;
  std::string selected = options.task;
  for (size_t i = count; i > 0; --i) {
    const auto& e = all[i - 1];
    if (e.event == "submitted" && (options.task.empty() || e.task_id == options.task)) {
      out.submission = e;
      selected = e.task_id;
      latestSubmission = i - 1;
      break;
    }
  }
  if (latestSubmission == count && selected.empty() && count) selected = all[count - 1].task_id;
  const auto lineage = out.submission.data.value("recovery_id", "");
  size_t end = count;
  if (wholeLineage && latestSubmission < count && !lineage.empty()) {
    for (size_t i = latestSubmission + 1; i < count; ++i) {
      if (all[i].event == "submitted" && all[i].data.value("recovery_id", "") == lineage) {
        end = i;
        break;
      }
    }
  }
  std::map<std::string, std::string> lineageByTask;
  for (size_t i = 0; i < end; ++i) {
    const auto& e = all[i];
    if (e.event == "submitted") lineageByTask[e.task_id] = e.data.value("recovery_id", "");
    const bool selectedAttempt = e.task_id == selected &&
        (latestSubmission == count || i >= latestSubmission);
    if (selectedAttempt || (wholeLineage && !lineage.empty() && lineageByTask[e.task_id] == lineage)) {
      out.events.push_back(e);
    }
  }
  if (out.submission.task_id.empty()) out.submission.task_id = selected;
  return out;
}

static int cmdReplay(int argc, char** argv) {
  LogOptions options;
  if (!readLogOptions(argc, argv, options)) {
    std::cerr << "usage: nebula replay <journal-file> [--task ID] [--until N] [--json]\n";
    return 2;
  }
  int good = 0, bad = 0;
  std::string torn;
  const auto all = loadJournalAuto(options.path, &good, &bad, &torn);
  const auto selection = selectAttempt(all, options, true);
  if (selection.events.empty()) {
    std::cerr << "no events to replay\n";
    return 1;
  }

  const auto& submission = selection.submission;
  std::map<std::string, nlohmann::json> checkpoints;
  std::map<std::string, const char*> operations;
  std::map<std::string, std::string> compensation;
  nlohmann::json finished = nullptr;
  for (const auto& event : selection.events) {
    const auto& data = event.data;
    if (event.event == "submitted") {
      finished = nullptr;
      for (const auto& record : data.value("operation_history", nlohmann::json::array())) {
        operations[record.value("id", "")] = record.contains("result") ? "committed" : "reconcile";
      }
    } else if (event.event == "checkpoint" && data.contains("id")) {
      checkpoints[data.value("id", "")] = data.value("blackboard", nlohmann::json::object());
    } else if (event.event == "operation_intent") {
      operations.try_emplace(data.value("id", ""), "reconcile");
    } else if (event.event == "operation_committed") {
      operations[data.value("id", "")] = "committed";
    } else if (event.event == "compensation_started" || event.event == "compensation_done") {
      compensation[data.value("id", "")] = data.value("status", "RUNNING");
    } else if (event.event == "finished") {
      finished = data;
    }
  }
  if (options.json) {
    std::cout << nlohmann::json{{"schema_version", 1}, {"task_id", submission.task_id},
      {"pack", submission.data.value("pack", "")}, {"pack_version", submission.data.value("pack_version", "")},
      {"finished", finished}, {"checkpoints", checkpoints}, {"operations", operations},
      {"compensation", compensation}, {"records_considered", selection.events.size()},
      {"bad_records", bad}, {"torn_tail", !torn.empty()}}.dump(2) << '\n';
    return 0;
  }

  std::cout << "replay preview: " << options.path << '\n';
  std::cout << "  events considered : " << selection.events.size() << " / " << good << " good records\n";
  if (!torn.empty()) std::cout << "  " << torn << '\n';
  std::cout << "  task              : " << submission.task_id << " (" << submission.task_type << ")\n";
  std::cout << "  last finished     : " << (finished.is_null() ? "(none)" : finished.value("state", "")) << '\n';
  std::cout << "  resume would skip : ";
  if (checkpoints.empty()) {
    std::cout << "(no completed checkpoints — full re-run)\n";
  } else {
    std::cout << checkpoints.size() << " checkpoint(s):\n";
    for (const auto& [id, snapshot] : checkpoints) {
      std::cout << "    - " << id << "  restores blackboard keys:";
      if (snapshot.is_object()) {
        for (auto it = snapshot.begin(); it != snapshot.end(); ++it) std::cout << " " << it.key();
      }
      std::cout << '\n';
    }
  }
  for (const auto& [id, state] : operations) std::cout << "  operation " << id << ": " << state << '\n';
  for (const auto& [id, state] : compensation) std::cout << "  compensation " << id << ": " << state << '\n';
  return 0;
}

static int cmdTrace(int argc, char** argv) {
  LogOptions options;
  if (!readLogOptions(argc, argv, options)) {
    std::cerr << "usage: nebula trace <journal-file> [--task ID] [--until N] [--json]\n";
    return 2;
  }
  int good = 0, bad = 0;
  std::string torn;
  const auto all = loadJournalAuto(options.path, &good, &bad, &torn);
  const auto selection = selectAttempt(all, options, false);
  if (selection.events.empty()) {
    std::cerr << "no events to trace\n";
    return 1;
  }
  if (options.json) {
    std::cout << nlohmann::json{{"schema_version", 1}, {"task_id", selection.submission.task_id},
      {"bad_records", bad}, {"torn_tail", !torn.empty()}, {"events", selection.events}}.dump(2) << '\n';
    return 0;
  }
  std::cout << "task " << selection.submission.task_id << '\n';
  if (!torn.empty()) std::cout << torn << '\n';
  for (const auto& e : selection.events) {
    if (e.sequence) std::cout << "#" << e.sequence << " +" << e.elapsed_ms << "ms ";
    else std::cout << "[" << e.timestamp << "] ";
    std::cout << e.event;
    if (e.event == "node_status") {
      std::cout << " " << e.data.value("path", "") << " " << e.data.value("from", "")
                << " -> " << e.data.value("to", "");
    } else if (!e.data.empty()) {
      std::cout << " " << e.data.dump();
    }
    std::cout << '\n';
  }
  return 0;
}

static int cmdExplain(int argc, char** argv) {
  if (argc < 3) {
    std::cerr << "usage: nebula explain <journal-file> [task_id]\n";
    return 2;
  }
  int okCount = 0, badCount = 0;
  const auto all = loadJournalAuto(argv[2], &okCount, &badCount);
  const std::string filter = argc >= 4 ? argv[3] : "";

  // 收集每个任务的事件(保序)
  std::vector<std::string> taskOrder;
  std::map<std::string, std::vector<nebulabt::JournalEvent>> byTask;
  for (auto& e : all) {
    if (e.task_id.empty()) continue;
    if (!filter.empty() && e.task_id != filter) continue;
    if (!byTask.count(e.task_id)) taskOrder.push_back(e.task_id);
    byTask[e.task_id].push_back(std::move(e));
  }
  if (taskOrder.empty()) {
    std::cout << "no events found"
              << (filter.empty() ? "" : " for task " + filter) << "\n";
    return 1;
  }

  // 默认只展示最后一个任务(排查焦点);传 task_id 可指定
  const std::string& taskId = taskOrder.back();
  const auto& events = byTask[taskId];

  std::string taskType, pack, packVersion, state, reason;
  double t0 = -1, t1 = -1;
  std::cout << "task " << taskId << "\n";
  for (const auto& e : events) {
    taskType = e.task_type.empty() ? taskType : e.task_type;
    if (e.data.contains("pack") && e.data["pack"].is_string()) {
      pack = e.data["pack"].get<std::string>();
      packVersion = e.data.value("pack_version", std::string());
    }
    const double sec = journalSeconds(e.timestamp);
    if (t0 < 0) t0 = sec;
    t1 = sec;
    std::cout << "  [" << e.timestamp << "] " << e.event;
    if (e.event == "checkpoint" || e.event == "checkpoint_restored") {
      std::cout << " " << e.data.value("id", std::string());
    }
    if (e.event == "finished") {
      state = e.data.value("state", std::string());
      reason = e.data.value("reason", std::string());
      std::cout << " " << state << (reason.empty() ? "" : " (" + reason + ")");
    }
    std::cout << "\n";
  }
  std::cout << "task_type: " << taskType;
  if (!pack.empty()) {
    std::cout << ", pack: " << pack << " v" << packVersion;
  }
  if (state == "SUCCEEDED" || state == "FAILED" || state == "CANCELED") {
    std::cout << "\nduration: " << (t1 - t0) << " s, state: " << state
              << (reason.empty() ? "" : " (" + reason + ")");
  } else {
    std::cout << "\n(no terminal event — task likely crashed mid-run; "
                 "resume via TaskSpec.resume_journal)";
  }
  std::cout << "\n";
  return 0;
}

int pluginCommand(int argc, char** argv);
int studioCommand(int argc, char** argv);

int main(int argc, char** argv) {
  if (argc < 2) {
    std::cerr << "usage: nebula <command> [args]\n"
              << "commands:\n"
              << "  plugin init <ID> [directory] | plugin check <plugin.json>...\n"
              << "  studio <output.html> [recording.json|--sample] or studio --stream\n"
              << "  validate <tree.xml> [schema.json] [--json]\n"
              << "  journal  <file.jsonl>\n"
              << "  doc      <tree.xml>\n"
              << "  explain  <journal.jsonl> [task_id]\n"
              << "  replay   <journal-file> [--task ID] [--until N] [--json]\n"
              << "  trace    <journal-file> [--task ID] [--until N] [--json]\n";
    return 2;
  }
  const std::string cmd = argv[1];
  if (cmd == "plugin") return pluginCommand(argc, argv);
  if (cmd == "studio") return studioCommand(argc, argv);
  if (cmd == "--version") {
    std::cout << "NebulaBT " << nebulabt::kVersion << '\n';
    return 0;
  }
  if (cmd == "validate") {
    return cmdValidate(argc, argv);
  }
  if (cmd == "journal") {
    return cmdJournal(argc, argv);
  }
  if (cmd == "doc") {
    return cmdDoc(argc, argv);
  }
  if (cmd == "explain") {
    return cmdExplain(argc, argv);
  }
  if (cmd == "replay" || cmd == "trace") {
    try {
      return cmd == "replay" ? cmdReplay(argc, argv) : cmdTrace(argc, argv);
    } catch (const std::exception& error) {
      std::cerr << "invalid journal: " << error.what() << '\n';
      return 2;
    }
  }
  std::cerr << "error: unknown command '" << cmd << "'\n";
  return 2;
}
