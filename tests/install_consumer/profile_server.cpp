#include <nebulabt/core/engine.hpp>
#include <iostream>

int main() {
  nebulabt::Engine engine;
  std::cout << engine.enableStudio(0) << std::endl;
  std::cin.get();
}
