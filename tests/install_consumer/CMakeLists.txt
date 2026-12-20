cmake_minimum_required(VERSION 3.16)
project(nebulabt_install_consumer LANGUAGES CXX)

find_package(nebulabt 1.1 CONFIG REQUIRED)
add_executable(nebulabt_install_consumer main.cpp)
target_link_libraries(nebulabt_install_consumer PRIVATE nebulabt::nebulabt)
target_compile_definitions(nebulabt_install_consumer PRIVATE
  EXPECTED_PACKAGE_VERSION="${nebulabt_VERSION}")
