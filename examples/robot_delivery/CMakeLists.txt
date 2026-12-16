add_executable(robot_delivery main.cpp)
target_link_libraries(robot_delivery PRIVATE nebulabt::nebulabt)
target_compile_definitions(robot_delivery PRIVATE
  ROBOT_DELIVERY_PACK_DIR="${CMAKE_CURRENT_SOURCE_DIR}/pack"
  ROBOT_HANDOFF_PACK_DIR="${CMAKE_CURRENT_SOURCE_DIR}/handoff_pack")
add_test(NAME robot_delivery COMMAND robot_delivery)
set_tests_properties(robot_delivery PROPERTIES TIMEOUT 60)
