# 核心性能基准:嵌入式选型数据(tick 吞吐/周转/journal 开销/内存峰值)
add_executable(nebulabt_bench bench_core.cpp)
target_link_libraries(nebulabt_bench PRIVATE nebulabt::nebulabt)

add_executable(nebulabt_isolation_bench bench_isolation.cpp)
target_link_libraries(nebulabt_isolation_bench PRIVATE nebulabt::nebulabt)

add_executable(nebulabt_game_bench bench_game.cpp)
target_link_libraries(nebulabt_game_bench PRIVATE nebulabt::nebulabt)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_executable(nebulabt_memory_bench bench_memory.cpp)
  target_link_libraries(nebulabt_memory_bench PRIVATE nebulabt::nebulabt)
  target_compile_definitions(nebulabt_memory_bench PRIVATE NEBULA_MEMORY_PROFILE="${NEBULABT_PROFILE}")
endif()

add_executable(nebulabt_templates_bench bench_templates.cpp)
target_link_libraries(nebulabt_templates_bench PRIVATE nebulabt::nebulabt)

add_executable(nebulabt_scheduler_bench bench_scheduler.cpp)
target_link_libraries(nebulabt_scheduler_bench PRIVATE nebulabt::nebulabt)

add_executable(nebulabt_engine_pool_bench bench_engine_pool.cpp)
target_link_libraries(nebulabt_engine_pool_bench PRIVATE nebulabt::nebulabt)
