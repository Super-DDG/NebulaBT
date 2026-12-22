#include <behaviortree_cpp/contrib/json.hpp>
#include <nebulabt/version.hpp>
#include <array>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <regex>
#include <set>
#include <vector>

namespace {
using Json = nlohmann::json;
namespace fs = std::filesystem;
using Version = std::array<int, 3>;
constexpr Version sdk{NEBULABT_VERSION_MAJOR, NEBULABT_VERSION_MINOR, NEBULABT_VERSION_PATCH};

void require(bool ok, const std::string& message) {
  if (!ok)
    throw std::invalid_argument(message);
}
bool identifier(const std::string& s) {
  static const std::regex pattern("[A-Za-z][A-Za-z0-9_]{0,79}");
  return s.size() <= 80 && std::regex_match(s, pattern);
}
Version version(const std::string& s) {
  Version v{};
  const char* p = s.data();
  const char* end = p + s.size();
  for (int i = 0; i < 3; ++i) {
    auto r = std::from_chars(p, end, v[i]);
    require(r.ec == std::errc{} && *p != '-' && (r.ptr - p == 1 || *p != '0') &&
                (i == 2 ? r.ptr == end : (r.ptr != end && *r.ptr == '.')),
            "invalid version: " + s);
    p = r.ptr + (i != 2);
  }
  return v;
}

void write(const fs::path& path, const std::string& content) {
  std::ofstream file;
  file.exceptions(std::ios::failbit | std::ios::badbit);
  file.open(path);
  file << content;
  file.close();
}

void init(const std::string& id, const fs::path& dir) {
  require(identifier(id + "_Ping") && identifier(id), "invalid plugin ID");
  require(fs::create_directory(dir), "destination already exists: " + dir.string());
  Json manifest = Json::parse(R"({
 "format":"nebulabt.plugin/1","version":"1.0.0","sdk_min":"1.17.5","dependencies":{},
 "nodes":{"Ping":[{"name":"count","direction":"input_port","type":"int","value":"1"},
                  {"name":"echo","direction":"output_port","type":"int","value":"{echo}"}]}
 })");
  manifest["id"] = id;
  write(dir / "plugin.json", manifest.dump(2) + "\n");
  write(dir / "CMakeLists.txt", R"(cmake_minimum_required(VERSION 3.16)
project(nebula_plugin LANGUAGES CXX)
find_package(nebulabt 1.17.5 CONFIG REQUIRED)
add_library(adapter INTERFACE)
target_link_libraries(adapter INTERFACE nebulabt::nebulabt)
target_include_directories(adapter INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
add_executable(smoke main.cpp)
target_link_libraries(smoke PRIVATE adapter)
enable_testing()
add_test(NAME smoke COMMAND smoke)
)");
  write(dir / "plugin.hpp", R"(#pragma once
#include <nebulabt/core/engine.hpp>

namespace plugin_)" + id + R"( {
class Ping final : public nebulabt::NebulaAction {
public:
  BT::PortsList providedPorts() const override {
    return {BT::InputPort<int>("count", 1, "Value to echo"), BT::OutputPort<int>("echo")};
  }
  BT::NodeStatus start(nebulabt::NebulaCtx& ctx, const nebulabt::Done&) override {
    const int value = ctx.in<int>("count", 0);
    if (value <= 0) {
      ctx.fail("INVALID_COUNT", "expected a positive count");
      return BT::NodeStatus::FAILURE;
    }
    ctx.out("echo", value);
    return BT::NodeStatus::SUCCESS;
  }
};

inline nebulabt::AdapterPlugin make() {
  return {")" + id + R"(", "1.0.0", [](nebulabt::AdapterBuilder& b) {
    b.action("Ping", std::make_shared<Ping>());
  }};
}
}
)");
  write(dir / "main.cpp", R"cpp(#include "plugin.hpp"
int main() {
  nebulabt::Engine engine;
  engine.installAdapter(plugin_)cpp" +
                              id + R"cpp(::make());
  auto t = engine.submitFromText(R"(<root BTCPP_format="4"><BehaviorTree ID="Test">
    <)cpp" + id + R"cpp(_Ping count="2" echo="{result}"/>
  </BehaviorTree></root>)");
  return t && t.waitFor(std::chrono::seconds(5)) == nebulabt::TaskState::Succeeded ? 0 : 1;
}
)cpp");
  write(dir / "README.md", "# " + id +
                               "\n\nBuild with the installed NebulaBT SDK.\n\n```sh\ncmake -S . -B "
                               "build\ncmake --build build\nctest --test-dir build\nnebula plugin "
                               "check plugin.json > catalog.json\n```\n\nKeep plugin.hpp and "
                               "plugin.json in sync. Import catalog.json in Studio.\n");
}

void checkPorts(const Json& ports) {
  require(ports.is_array(), "ports must be an array");
  std::set<std::string> names;
  for (const auto& p : ports) {
    auto name = p.at("name").get<std::string>();
    auto dir = p.at("direction").get<std::string>();
    auto type = p.at("type").get<std::string>();
    auto value = p.at("value").get<std::string>();
    require(identifier(name) && name != "name" && name != "ID" && names.insert(name).second,
            "invalid or duplicate port: " + name);
    require(dir == "input_port" || dir == "output_port" || dir == "inout_port",
            "invalid direction: " + name);
    require(type == "int" || type == "double" || type == "bool" || type == "string",
            "unsupported type: " + type);
    if (value.size() >= 3 && value.front() == '{' && value.back() == '}' &&
        identifier(value.substr(1, value.size() - 2)))
      continue;
    require(dir == "input_port", "expected blackboard binding: " + name);
    if (type == "int") {
      int number;
      const auto end = value.data() + value.size();
      auto r = std::from_chars(value.data(), end, number);
      require(r.ec == std::errc{} && r.ptr == end, "invalid int: " + name);
    } else if (type == "double") {
      require(value.find_first_not_of("0123456789+-.eE") == std::string::npos &&
                  Json::parse(value, nullptr, false).is_number(),
              "invalid double: " + name);
    } else if (type == "bool")
      require(value == "true" || value == "false", "invalid bool: " + name);
  }
}

Json check(int argc, char** argv) {
  std::map<std::string, Json> plugins;
  std::set<std::string> tags;
  for (int i = 3; i < argc; ++i) {
    fs::path path = argv[i];
    require(fs::is_regular_file(path) && fs::file_size(path) <= 1024 * 1024,
            "expected manifest up to 1 MiB: " + path.string());
    std::ifstream input(path);
    // A repeated dependency key must not silently override its first constraint.
    std::vector<std::set<std::string>> scopes;
    auto m = Json::parse(input, [&](int depth, Json::parse_event_t event, Json& value) {
      require(depth <= 16, "manifest nesting too deep");
      if (event == Json::parse_event_t::object_start)
        scopes.emplace_back();
      if (event == Json::parse_event_t::key)
        require(scopes.back().insert(value.get<std::string>()).second,
                "duplicate manifest key: " + value.dump());
      if (event == Json::parse_event_t::object_end)
        scopes.pop_back();
      return true;
    });
    require(m.at("format") == "nebulabt.plugin/1", "unknown plugin format");
    auto id = m.at("id").get<std::string>();
    require(identifier(id) && !plugins.count(id), "invalid or duplicate plugin: " + id);
    version(m.at("version").get<std::string>());
    auto minimum = version(m.at("sdk_min").get<std::string>());
    require(minimum[0] == sdk[0] && minimum <= sdk, "incompatible SDK: " + id);
    require(m.at("dependencies").is_object() && m.at("nodes").is_object() && !m.at("nodes").empty(),
            "invalid dependencies or nodes: " + id);
    for (auto& item : m.at("nodes").items()) {
      auto tag = id + "_" + item.key();
      require(identifier(item.key()) && identifier(tag) && tags.insert(tag).second,
              "invalid or duplicate tag: " + tag);
      checkPorts(item.value());
    }
    plugins.emplace(id, std::move(m));
  }
  // Emit a deterministic install order. No plugin code or dependency scripts are executed.
  Json ordered = Json::array();
  std::set<std::string> ready;
  while (ready.size() < plugins.size()) {
    auto before = ready.size();
    for (const auto& [id, m] : plugins) {
      if (ready.count(id))
        continue;
      bool satisfied = true;
      for (auto& dep : m.at("dependencies").items()) {
        auto key = dep.key();
        require(plugins.count(key), id + " needs " + key);
        require(plugins.at(key).at("version") == dep.value(),
                "dependency version mismatch: " + key);
        if (!ready.count(key))
          satisfied = false;
      }
      if (satisfied) {
        ordered.push_back(m);
        ready.insert(id);
      }
    }
    require(ready.size() > before, "cyclic plugin dependencies");
  }
  return {{"format", "nebulabt.catalog/1"}, {"sdk", nebulabt::kVersion}, {"plugins", ordered}};
}
} // namespace

int pluginCommand(int argc, char** argv) {
  try {
    if ((argc == 4 || argc == 5) && std::string(argv[2]) == "init") {
      init(argv[3], argc == 5 ? argv[4] : argv[3]);
      return 0;
    }
    if (argc >= 4 && std::string(argv[2]) == "check") {
      std::cout << check(argc, argv).dump(2) << '\n';
      return 0;
    }
    std::cerr << "usage: nebula plugin init <ID> [directory] | plugin check <plugin.json>...\n";
    return 2;
  } catch (const std::exception& e) {
    std::cerr << "plugin: " << e.what() << '\n';
    return 1;
  }
}
