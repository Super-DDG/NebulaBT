add_executable(nebulabt_tests test_core.cpp)
target_link_libraries(nebulabt_tests PRIVATE nebulabt::nebulabt)
add_test(NAME nebulabt_tests COMMAND nebulabt_tests)
set_tests_properties(nebulabt_tests PROPERTIES TIMEOUT 120)

# 并发压力 + 引擎析构时序(测试加固)
add_executable(nebulabt_stress test_stress.cpp)
target_link_libraries(nebulabt_stress PRIVATE nebulabt::nebulabt)
add_test(NAME nebulabt_stress COMMAND nebulabt_stress)
set_tests_properties(nebulabt_stress PROPERTIES TIMEOUT 60)

# nebula CLI 冒烟(测试加固):需要 nebula 二进制路径
if(NEBULABT_BUILD_TOOLS)
  add_executable(nebulabt_cli_test test_cli.cpp)
  target_link_libraries(nebulabt_cli_test PRIVATE nebulabt::nebulabt)
  target_compile_definitions(nebulabt_cli_test PRIVATE
      NEBULA_BIN="$<TARGET_FILE:nebula>")
  if(DEFINED NEBULABT_CLI_HAS_DOC AND NOT NEBULABT_CLI_HAS_DOC)
    target_compile_definitions(nebulabt_cli_test PRIVATE NEBULABT_NO_DOC)
  endif()
  add_test(NAME nebulabt_cli COMMAND nebulabt_cli_test)
endif()

# 树嵌入(M7):XML 编译进二进制,无文件系统提交
include(nebulabt-embed)
add_executable(nebulabt_embed_test test_embed.cpp)
target_link_libraries(nebulabt_embed_test PRIVATE nebulabt::nebulabt)
nebulabt_embed_trees(nebulabt_embed_test embed_me trees/embed_me.xml)
add_test(NAME nebulabt_embed COMMAND nebulabt_embed_test)
set_tests_properties(nebulabt_embed PROPERTIES TIMEOUT 30)

# 恢复性质测试(M6):随机交错 × 200 轮,断言检查点副作用恰好一次
add_executable(nebulabt_property test_property_recovery.cpp)
target_link_libraries(nebulabt_property PRIVATE nebulabt::nebulabt)
add_test(NAME nebulabt_property COMMAND nebulabt_property)
set_tests_properties(nebulabt_property PROPERTIES TIMEOUT 300)

# kill -9 实机恢复测试(依赖 fork/SIGKILL,仅 POSIX)
if(UNIX AND NOT APPLE)
  add_executable(nebulabt_kill9 test_kill9.cpp)
  target_link_libraries(nebulabt_kill9 PRIVATE nebulabt::nebulabt)
  add_test(NAME nebulabt_kill9 COMMAND nebulabt_kill9)
  set_tests_properties(nebulabt_kill9 PROPERTIES TIMEOUT 60)
endif()

add_executable(nebulabt_runtime_regressions test_runtime_regressions.cpp)
target_link_libraries(nebulabt_runtime_regressions PRIVATE nebulabt::nebulabt)
add_test(NAME nebulabt_runtime_regressions
         COMMAND nebulabt_runtime_regressions "${CMAKE_CURRENT_BINARY_DIR}/runtime-fixtures")
set_tests_properties(nebulabt_runtime_regressions PROPERTIES TIMEOUT 30)

add_executable(nebulabt_resource_scheduling test_resource_scheduling.cpp)
target_link_libraries(nebulabt_resource_scheduling PRIVATE nebulabt::nebulabt)
add_test(NAME nebulabt_resource_scheduling COMMAND nebulabt_resource_scheduling)
set_tests_properties(nebulabt_resource_scheduling PROPERTIES TIMEOUT 30)

add_executable(nebulabt_device_recovery test_device_recovery.cpp)
target_link_libraries(nebulabt_device_recovery PRIVATE nebulabt::nebulabt)
add_test(NAME nebulabt_device_recovery
         COMMAND nebulabt_device_recovery "${CMAKE_CURRENT_BINARY_DIR}/device-recovery-fixtures")
set_tests_properties(nebulabt_device_recovery PROPERTIES TIMEOUT 30)

# Qt 宏兼容(1.5.0):`#define slots` 激活下包含公共头并提交任务
add_executable(nebulabt_qt_macro test_qt_macro.cpp)
target_link_libraries(nebulabt_qt_macro PRIVATE nebulabt::nebulabt)
add_test(NAME nebulabt_qt_macro COMMAND nebulabt_qt_macro)
set_tests_properties(nebulabt_qt_macro PROPERTIES TIMEOUT 30)

add_executable(nebulabt_lifecycle test_lifecycle.cpp)
target_link_libraries(nebulabt_lifecycle PRIVATE nebulabt::nebulabt)
add_test(NAME nebulabt_lifecycle COMMAND nebulabt_lifecycle)
set_tests_properties(nebulabt_lifecycle PROPERTIES TIMEOUT 30)

add_executable(nebulabt_executor test_executor.cpp)
target_link_libraries(nebulabt_executor PRIVATE nebulabt::nebulabt)
add_test(NAME nebulabt_executor COMMAND nebulabt_executor)
set_tests_properties(nebulabt_executor PROPERTIES TIMEOUT 60)

add_executable(nebulabt_resource_policy test_resource_policy.cpp)
target_link_libraries(nebulabt_resource_policy PRIVATE nebulabt::nebulabt)
add_test(NAME nebulabt_resource_policy COMMAND nebulabt_resource_policy)
set_tests_properties(nebulabt_resource_policy PROPERTIES TIMEOUT 45)
add_executable(nebulabt_events test_events.cpp)
target_link_libraries(nebulabt_events PRIVATE nebulabt::nebulabt)
add_test(NAME nebulabt_events COMMAND nebulabt_events)
set_tests_properties(nebulabt_events PROPERTIES TIMEOUT 45)
add_executable(nebulabt_task_group test_task_group.cpp)
target_link_libraries(nebulabt_task_group PRIVATE nebulabt::nebulabt)
add_test(NAME nebulabt_task_group COMMAND nebulabt_task_group)
set_tests_properties(nebulabt_task_group PROPERTIES TIMEOUT 45)

if(UNIX)
  add_executable(nebulabt_group_recovery test_group_recovery.cpp)
  target_link_libraries(nebulabt_group_recovery PRIVATE nebulabt::nebulabt)
  add_test(NAME nebulabt_group_recovery COMMAND nebulabt_group_recovery)
  set_tests_properties(nebulabt_group_recovery PROPERTIES TIMEOUT 60)
endif()

if(NEBULABT_RECORDER)
  add_executable(nebulabt_studio test_studio.cpp)
  target_link_libraries(nebulabt_studio PRIVATE nebulabt::nebulabt)
  add_test(NAME nebulabt_studio COMMAND nebulabt_studio)
  set_tests_properties(nebulabt_studio PROPERTIES TIMEOUT 45)
endif()

# End-to-end consumer invoked by studio_workspace.py with a generated fixture.
add_executable(nebulabt_studio_group studio_group.cpp)
target_link_libraries(nebulabt_studio_group PRIVATE nebulabt::nebulabt)

add_executable(nebulabt_adapter test_adapter.cpp)
target_link_libraries(nebulabt_adapter PRIVATE nebulabt::nebulabt)
add_test(NAME nebulabt_adapter COMMAND nebulabt_adapter)
set_tests_properties(nebulabt_adapter PROPERTIES TIMEOUT 30)

add_executable(nebulabt_ros2 test_ros2.cpp)
target_link_libraries(nebulabt_ros2 PRIVATE nebulabt::nebulabt)
add_test(NAME nebulabt_ros2 COMMAND nebulabt_ros2)
set_tests_properties(nebulabt_ros2 PROPERTIES TIMEOUT 30)

add_executable(nebulabt_game test_game.cpp)
target_link_libraries(nebulabt_game PRIVATE nebulabt::nebulabt)
add_test(NAME nebulabt_game COMMAND nebulabt_game)
set_tests_properties(nebulabt_game PROPERTIES TIMEOUT 30)

add_executable(nebulabt_board_io test_embedded.cpp)
target_link_libraries(nebulabt_board_io PRIVATE nebulabt::nebulabt)
add_test(NAME nebulabt_board_io COMMAND nebulabt_board_io)
set_tests_properties(nebulabt_board_io PROPERTIES TIMEOUT 30)

add_executable(nebulabt_memory test_memory.cpp)
target_link_libraries(nebulabt_memory PRIVATE nebulabt::nebulabt)
add_test(NAME nebulabt_memory COMMAND nebulabt_memory)
set_tests_properties(nebulabt_memory PROPERTIES TIMEOUT 30)
add_executable(nebulabt_templates test_templates.cpp)
target_link_libraries(nebulabt_templates PRIVATE nebulabt::nebulabt)
add_test(NAME nebulabt_templates COMMAND nebulabt_templates)
set_tests_properties(nebulabt_templates PROPERTIES TIMEOUT 30)
add_executable(nebulabt_scheduler_batch test_scheduler_batch.cpp)
target_link_libraries(nebulabt_scheduler_batch PRIVATE nebulabt::nebulabt)
add_test(NAME nebulabt_scheduler_batch COMMAND nebulabt_scheduler_batch)
set_tests_properties(nebulabt_scheduler_batch PROPERTIES TIMEOUT 30)
