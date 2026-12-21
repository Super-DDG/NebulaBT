// Test consumer for the trusted, locally generated Studio fixture only.
#include "nebulabt/core/engine.hpp"
#include <chrono>
#include <fstream>
#include <iostream>

int main(int argc, char** argv) {
  if (argc != 2)
    return 1;
  std::ifstream stream(argv[1]);
  auto project = nlohmann::json::parse(stream);
  if (project.at("format") != "nebulabt.task-group/1")
    return 2;
  nebulabt::TaskGroup group;
  for (const auto& item : project.at("tasks")) {
    nebulabt::GroupTask task;
    task.name = item.at("name").get<std::string>();
    task.xml = item.at("xml").get<std::string>();
    task.depends_on = item.at("depends_on").get<std::vector<std::string>>();
    group.tasks.push_back(std::move(task));
  }
  nebulabt::Engine engine;
  auto run = engine.submitGroup(std::move(group));
  if (!run) {
    std::cerr << run.error() << '\n';
    return 3;
  }
  return run.waitFor(std::chrono::seconds(5)) == nebulabt::TaskState::Succeeded ? 0 : 4;
}
