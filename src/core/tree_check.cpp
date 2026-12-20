#include "tree_check.hpp"
#include "nebulabt/core/task.hpp"

#include <behaviortree_cpp/blackboard.h>
#include <behaviortree_cpp/bt_factory.h>
#include <behaviortree_cpp/control_node.h>
#include <behaviortree_cpp/decorator_node.h>
#include <behaviortree_cpp/tree_node.h>
#include <cctype>
#include <set>

namespace nebulabt {
namespace detail {

namespace {

struct KeyRef {
  std::string key;
  std::string node;
  std::string port;
  bool is_write;
};

bool parseKeyRef(const std::string& remap, std::string* keyOut) {
  if (remap.size() < 3 || remap.front() != '{' || remap.back() != '}') {
    return false;
  }
  std::string key = remap.substr(1, remap.size() - 2);
  // 去空白
  const auto first = key.find_first_not_of(" \t");
  const auto last = key.find_last_not_of(" \t");
  if (first == std::string::npos) {
    return false;
  }
  *keyOut = key.substr(first, last - first + 1);
  return !keyOut->empty();
}

// ---- Script 代码串的键引用提取(M11)----
// BT script(4.x)的变量就是黑板键;赋值目标(=/复合赋值)是脚本写入,
// 其余非保留字标识符是脚本读取。字符串字面量内容剥离,避免词被误认成键。
// 两趟扫描:先收集全部赋值目标,再对非目标发引用——脚本内自产自销的
// 局部变量不会误报"读了未声明键"。

bool isIdentStart(char c) {
  return std::isalpha(static_cast<unsigned char>(c)) || c == '_';
}
bool isIdentChar(char c) {
  return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

void collectScriptKeyRefs(const std::string& code, const BT::TreeNode* node,
                          std::vector<KeyRef>& refs) {
  // 剥离 "..." / '...' 字面量(转义安全)
  std::string stripped;
  stripped.reserve(code.size());
  for (size_t i = 0; i < code.size();) {
    const char c = code[i];
    if (c == '"' || c == '\'') {
      const char quote = c;
      ++i;
      while (i < code.size() && code[i] != quote) {
        if (code[i] == '\\' && i + 1 < code.size()) ++i;
        ++i;
      }
      ++i;
      continue;
    }
    stripped.push_back(c);
    ++i;
  }

  struct Tok {
    std::string text;
    size_t pos;
  };
  std::vector<Tok> toks;
  for (size_t i = 0; i < stripped.size();) {
    if (isIdentStart(stripped[i])) {
      const size_t start = i;
      while (i < stripped.size() && isIdentChar(stripped[i])) ++i;
      toks.push_back({stripped.substr(start, i - start), start});
      continue;
    }
    ++i;
  }

  static const std::set<std::string> kReserved = {"true", "false"};

  // 第一趟:赋值目标
  std::set<std::string> assigned;
  for (const auto& tok : toks) {
    if (kReserved.count(tok.text)) continue;
    size_t j = tok.pos + tok.text.size();
    while (j < stripped.size() && (stripped[j] == ' ' || stripped[j] == '\t')) ++j;
    bool isAssign = false;
    if (j < stripped.size()) {
      const char c = stripped[j];
      if (c == '=') {
        isAssign = j + 1 >= stripped.size() || stripped[j + 1] != '=';
      } else if (c == '+' || c == '-' || c == '*' || c == '/' || c == '%' ||
                 c == '&' || c == '|' || c == '^') {
        isAssign = j + 1 < stripped.size() && stripped[j + 1] == '=';
      } else if (c == '<' || c == '>') {
        isAssign = j + 2 < stripped.size() && stripped[j + 1] == c &&
                   stripped[j + 2] == '=';
      }
    }
    if (isAssign) assigned.insert(tok.text);
  }

  // 第二趟:目标 → 写;其他非保留字 → 读
  for (const auto& tok : toks) {
    if (kReserved.count(tok.text)) continue;
    if (assigned.count(tok.text)) {
      refs.push_back(KeyRef{tok.text, node->name(), "code", true});
    } else {
      refs.push_back(KeyRef{tok.text, node->name(), "code", false});
    }
  }
}

void collectKeyRefs(const BT::TreeNode* node, std::vector<KeyRef>& refs) {
  for (const auto& [port, remap] : node->config().input_ports) {
    std::string key;
    if (parseKeyRef(remap, &key)) {
      refs.push_back(KeyRef{key, node->name(), port, false});
    }
  }
  for (const auto& [port, remap] : node->config().output_ports) {
    std::string key;
    if (parseKeyRef(remap, &key)) {
      refs.push_back(KeyRef{key, node->name(), port, true});
    }
  }
  // Script/ScriptCondition 代码串的键引用(M11):词法提取,纳入 L2
  const std::string reg = node->registrationName();
  if (reg == "Script" || reg == "ScriptCondition") {
    const auto it = node->config().input_ports.find("code");
    if (it != node->config().input_ports.end()) {
      collectScriptKeyRefs(it->second, node, refs);
    }
  }
  if (auto ctrl = dynamic_cast<const BT::ControlNode*>(node)) {
    for (const BT::TreeNode* child : ctrl->children()) {
      collectKeyRefs(child, refs);
    }
  } else if (auto dec = dynamic_cast<const BT::DecoratorNode*>(node)) {
    if (dec->child()) {
      collectKeyRefs(dec->child(), refs);
    }
  }
}

} // namespace

void validateTreeKeys(const BT::Tree& tree,
                      const std::map<std::string, SlotDef>& defs,
                      std::vector<std::string>& errors) {
  std::vector<KeyRef> refs;
  collectKeyRefs(tree.rootNode(), refs);

  std::set<std::string> produced{"task_id", "task_type"};  // 框架注入
  for (const auto& [key, def] : defs) {
    produced.insert(key);
  }
  for (const auto& ref : refs) {
    if (ref.is_write) {
      produced.insert(ref.key);
    }
  }
  for (const auto& ref : refs) {
    if (!ref.is_write && !produced.count(ref.key)) {
      errors.push_back("node '" + ref.node + "' port '" + ref.port +
                       "' reads undeclared blackboard key '" + ref.key +
                       "' (not in schema and never written by the tree)");
    }
  }
}

void injectSlots(BT::Tree& tree, const TaskSpec& spec,
                 const std::map<std::string, SlotDef>& defs) {
  auto bb = tree.rootBlackboard();
  bb->set("task_id", spec.task_id);
  bb->set("task_type", spec.task_type);
  for (auto it = spec.params.begin(); it != spec.params.end(); ++it) {
    const auto& v = it.value();
    // schema 声明的标量类型按真实类型注入(类型已在 L1 校验通过)
    auto defIt = defs.find(it.key());
    if (defIt != defs.end()) {
      const auto& type = defIt->second.type;
      if (type == "int" && v.is_number_integer()) {
        bb->set(it.key(), v.get<int>());
        continue;
      }
      if (type == "double" && v.is_number()) {
        bb->set(it.key(), v.get<double>());
        continue;
      }
      if (type == "bool" && v.is_boolean()) {
        bb->set(it.key(), v.get<bool>());
        continue;
      }
    }
    // schema 声明的 json 类型:黑板存真实 json(结构化黑板)
    if (defIt != defs.end() && (defIt->second.type == "json" ||
                                defIt->second.type == "json_array")) {
      bb->set(it.key(), v);
      continue;
    }
    if (v.is_string()) {
      bb->set(it.key(), v.get<std::string>());
    } else if (v.is_boolean()) {
      // 无 schema 时 bool 按真实类型注入(旧规则 dump 成 "true" 字符串,
      // 是 ReactiveGuard/类型钉死一类坑的根源)
      bb->set(it.key(), v.get<bool>());
    } else if (v.is_array()) {
      bool allStrings = true;
      for (const auto& e : v) {
        if (!e.is_string()) {
          allStrings = false;
          break;
        }
      }
      if (allStrings) {
        // 兼容路径:string 数组 → vector<string>(ForEach/业务直接可用)
        std::vector<std::string> vec;
        vec.reserve(v.size());
        for (const auto& e : v) {
          vec.push_back(e.get<std::string>());
        }
        bb->set(it.key(), vec);
      } else {
        // 结构化数组(含对象/混合类型)→ 真实 json 数组
        bb->set(it.key(), v);
      }
    } else {
      bb->set(it.key(), v.dump());
    }
  }
}

void walkReactive(const BT::TreeNode* node, bool underReactive,
                  std::vector<std::string>& warnings) {
  const std::string reg = node->registrationName();
  const bool isReactive = reg == "ReactiveSequence" || reg == "ReactiveFallback";
  if (underReactive && (reg == "Compensable" || reg == "Checkpoint")) {
    warnings.push_back(std::string("node '") + node->name() + "' (" + reg +
                       ") sits under a reactive parent: completed nodes are "
                       "halt-reset and re-run on every wake, so its side "
                       "effects repeat; place it under a memory Sequence "
                       "(or make it idempotent)");
  }
  const bool childReactive = underReactive || isReactive;
  if (auto ctrl = dynamic_cast<const BT::ControlNode*>(node)) {
    for (const BT::TreeNode* child : ctrl->children()) {
      walkReactive(child, childReactive, warnings);
    }
  } else if (auto dec = dynamic_cast<const BT::DecoratorNode*>(node)) {
    if (dec->child()) {
      walkReactive(dec->child(), childReactive, warnings);
    }
  }
}

std::vector<std::string> warnSideEffectsUnderReactive(const BT::Tree& tree) {
  std::vector<std::string> warnings;
  if (tree.rootNode()) {
    walkReactive(tree.rootNode(), false, warnings);
  }
  return warnings;
}

namespace {

void checkYieldPoints(const BT::TreeNode& node, std::string unsafeParent,
                      bool& found, std::vector<std::string>& errors) {
  const auto& kind = node.registrationName();
  if (kind == "YieldPoint") {
    found = true;
    if (!unsafeParent.empty()) {
      errors.push_back("YieldPoint '" + node.name() + "' cannot run under " + unsafeParent);
    }
    return;
  }

  // These nodes preserve their current child when it returns RUNNING. Any
  // other parent may run siblings or reset a subtree while the task is paused.
  static const std::set<std::string> stableParents{
      "Sequence", "SequenceWithMemory", "Fallback", "IfThenElse", "SubTree",
      "WhileLoop", "ForEach", "Checkpoint", "RetryWithDelay"};
  if (unsafeParent.empty() && !stableParents.count(kind)) unsafeParent = kind;

  if (auto control = dynamic_cast<const BT::ControlNode*>(&node)) {
    for (const auto* child : control->children()) checkYieldPoints(*child, unsafeParent, found, errors);
  } else if (auto decorator = dynamic_cast<const BT::DecoratorNode*>(&node)) {
    if (const auto* child = decorator->child()) checkYieldPoints(*child, unsafeParent, found, errors);
  }
}

} // namespace

bool validateYieldPoints(const BT::Tree& tree, std::vector<std::string>& errors) {
  bool found = false;
  if (const auto* root = tree.rootNode()) checkYieldPoints(*root, {}, found, errors);
  return found;
}

// ---- 嵌套补偿(M11):补偿子树内的 Compensable 加载期报错 ----
// 此前是运行期静默陷阱:嵌套补偿在 runCompensations 弹栈后入栈,
// 条目无人消费,补偿不会执行
void checkCompensableNesting(const BT::TreeNode* node, bool inCompensation,
                             std::vector<std::string>& errors) {
  const std::string reg = node->registrationName();
  if (reg == "Compensable") {
    if (inCompensation) {
      errors.push_back("Compensable '" + node->name() +
                       "' is nested inside another Compensable's compensation "
                       "subtree: compensation entries pushed after the outer "
                       "pop are never consumed; flatten the compensation or "
                       "restructure the tree");
    }
    if (auto ctrl = dynamic_cast<const BT::ControlNode*>(node)) {
      const auto& children = ctrl->children();
      // children[0] = 主工作,children[1] = 补偿子树
      if (children.size() >= 2) {
        checkCompensableNesting(children[0], false, errors);
        checkCompensableNesting(children[1], true, errors);
      }
    }
    return;
  }
  if (auto ctrl = dynamic_cast<const BT::ControlNode*>(node)) {
    for (const BT::TreeNode* child : ctrl->children()) {
      checkCompensableNesting(child, inCompensation, errors);
    }
  } else if (auto dec = dynamic_cast<const BT::DecoratorNode*>(node)) {
    if (dec->child()) {
      checkCompensableNesting(dec->child(), inCompensation, errors);
    }
  }
}

void validateCompensableNesting(const BT::Tree& tree,
                                std::vector<std::string>& errors) {
  if (tree.rootNode()) {
    checkCompensableNesting(tree.rootNode(), false, errors);
  }
}

} // namespace detail
} // namespace nebulabt

namespace nebulabt::detail {
namespace {
// Phase boundaries must suspend the entire task. A reactive parent could
// restart an earlier action after its lease had already been surrendered.
void checkPhases(const BT::TreeNode& node, bool stable, bool& compensable,
                 std::set<std::string>& phases, std::vector<std::string>& errors) {
  const auto& kind = node.registrationName();
  if (kind == "Compensable") compensable = true;
  if (kind == "ResourcePhase") {
    if (!stable) errors.emplace_back("ResourcePhase requires a sequential parent chain");
    const auto& inputs = node.config().input_ports;
    const auto it = inputs.find("phase");
    if (it == inputs.end() || it->second.empty() || it->second.front() == '{')
      errors.emplace_back("ResourcePhase requires a literal phase name");
    else
      phases.insert(it->second);
    return;
  }
  const bool sequential = stable &&
      (kind == "Sequence" || kind == "SequenceWithMemory" || kind == "SubTree");
  if (auto control = dynamic_cast<const BT::ControlNode*>(&node)) {
    for (auto child : control->children())
      checkPhases(*child, sequential, compensable, phases, errors);
  } else if (auto decorator = dynamic_cast<const BT::DecoratorNode*>(&node)) {
    if (auto child = decorator->child())
      checkPhases(*child, sequential, compensable, phases, errors);
  }
}
} // namespace

void validatePhases(const BT::Tree& tree, const TaskSpec* spec, std::vector<std::string>& errors) {
  bool compensable = false;
  std::set<std::string> phases;
  if (tree.rootNode()) checkPhases(*tree.rootNode(), true, compensable, phases, errors);
  if (!phases.empty() && compensable)
    errors.emplace_back("ResourcePhase cannot transfer leases needed by Compensable");
  if (spec) {
    for (const auto& phase : phases)
      if (!spec->resource_phases.count(phase))
        errors.emplace_back("undeclared resource phase: " + phase);
  }
}
} // namespace nebulabt::detail
