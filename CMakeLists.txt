cmake_minimum_required(VERSION 3.16)
project(nebulabt VERSION 1.18.7 LANGUAGES CXX)
set(NEBULABT_VERSION_SUFFIX "-rc.1")
include(cmake/CheckVersion.cmake)

include(GNUInstallDirs)

# 提前开启:examples 子目录也注册 add_test(示例即测试)
enable_testing()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(NEBULABT_BUILD_EXAMPLES "Build NebulaBT examples" ON)
option(NEBULABT_BUILD_TESTS "Build NebulaBT tests" ON)
option(NEBULABT_BUILD_TOOLS "Build the nebula CLI" ON)
option(NEBULABT_BUILD_BENCH "Build the core performance benchmark" ON)
# 树包清单可选 YAML 支持(规范格式为 pack.json,零依赖不变;
# 开启后 <pack>/pack.yaml 亦可,需系统安装 yaml-cpp)
option(NEBULABT_WITH_YAML "Support pack.yaml manifests via yaml-cpp" OFF)
# Groot2 实时可视化(M7):BT.CPP 编译期开启 BTCPP_GROOT_INTERFACE 才有
# Groot2Publisher 符号(需 ZeroMQ)。选项必须在 FetchContent 之前声明
option(NEBULABT_WITH_GROOT2 "Enable Groot2 live visualization (needs ZeroMQ)" OFF)

option(NEBULABT_WITH_STUDIO "Build the Linux read-only telemetry server" ON)
option(NEBULABT_EMBED_STUDIO_UI "Also serve Studio HTML from the runtime" ON)
include(cmake/Profiles.cmake)

# 消毒器(测试加固):address | undefined | thread | 组合(逗号分隔)
#   cmake -S . -B build-asan -DNEBULABT_SANITIZE=address
set(NEBULABT_SANITIZE "" CACHE STRING "Sanitizer: address|undefined|thread")
if(NEBULABT_SANITIZE)
  add_compile_options(-fsanitize=${NEBULABT_SANITIZE} -fno-omit-frame-pointer -g)
  add_link_options(-fsanitize=${NEBULABT_SANITIZE})
endif()

# 树嵌入(M7):nebulabt_embed_trees() 随安装包分发,下游可 include
list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)

# BehaviorTree.CPP: system package first, then local source, then git fetch.
set(NEBULABT_BT_CPP_SOURCE_DIR "" CACHE PATH
    "Local BehaviorTree.CPP source directory (skips vendored source and git fetch)")

# 默认使用随库发布的 vendored 源码(third_party/BehaviorTree.CPP):
# 使用方零网络依赖,且 BT.CPP 版本与 NebulaBT 验证过的组合钉死。
# NEBULABT_BT_CPP_SOURCE_DIR 显式覆盖 > vendored > 系统安装 > git tag
option(NEBULABT_BT_CPP_VENDOR
    "Build the vendored BehaviorTree.CPP shipped in third_party (default ON; OFF = prefer find_package)" ON)
if(NOT NEBULABT_BT_CPP_SOURCE_DIR AND NEBULABT_BT_CPP_VENDOR AND
   EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/BehaviorTree.CPP/CMakeLists.txt")
  set(NEBULABT_BT_CPP_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/BehaviorTree.CPP")
endif()

if(NOT NEBULABT_BT_CPP_SOURCE_DIR)
  find_package(behaviortree_cpp QUIET CONFIG)
  if(behaviortree_cpp_VERSION AND NOT behaviortree_cpp_VERSION MATCHES "^4([.]|$)")
    message(FATAL_ERROR "NebulaBT requires BehaviorTree.CPP 4.x")
  endif()
endif()
if(NEBULABT_BT_CPP_SOURCE_DIR OR NOT behaviortree_cpp_FOUND)
  include(FetchContent)
  # Keep BT.CPP lean: no tools, no examples, no tests, no sqlite extras.
  set(BTCPP_SHARED_LIBS OFF CACHE BOOL "" FORCE)
  set(BTCPP_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
  set(BTCPP_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(BTCPP_SQLITE_LOGGING OFF CACHE BOOL "" FORCE)
  set(BTCPP_GROOT_INTERFACE ${NEBULABT_WITH_GROOT2} CACHE BOOL "" FORCE)
  set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
  if(NEBULABT_BT_CPP_SOURCE_DIR)
    FetchContent_Declare(behaviortree_cpp
      SOURCE_DIR ${NEBULABT_BT_CPP_SOURCE_DIR})
  else()
    FetchContent_Declare(behaviortree_cpp
      GIT_REPOSITORY https://github.com/BehaviorTree/BehaviorTree.CPP.git
      # 注意:BT.CPP 的 tag 不带 v 前缀(tag 4.11.0,不是 v4.11.0)
      GIT_TAG 4.11.0)
  endif()
  FetchContent_MakeAvailable(behaviortree_cpp)
  # ROS middleware may load a different TinyXML2 ABI into the same process.
  # Rename the private copy and its BT.CPP references without changing host headers.
  if(USE_VENDORED_TINYXML2 AND TARGET tinyxml2 AND TARGET behaviortree_cpp)
    get_target_property(_xml_imported tinyxml2 IMPORTED)
    if(NOT _xml_imported)
      target_compile_definitions(tinyxml2 PRIVATE tinyxml2=nebulabt_private_tinyxml2)
      target_compile_definitions(behaviortree_cpp PRIVATE tinyxml2=nebulabt_private_tinyxml2)
      set(NEBULABT_PRIVATE_TINYXML2 ON)
    endif()
  endif()
  set(NEBULABT_BT_FROM_SOURCE ON)
endif()

# 目标名因来源而异:ROS/ament 提供 behaviortree_cpp::behaviortree_cpp,
# FetchContent/普通安装提供 behaviortree_cpp
if(TARGET behaviortree_cpp::behaviortree_cpp)
  set(NEBULABT_BT_CPP_TARGET behaviortree_cpp::behaviortree_cpp)
elseif(TARGET BT::behaviortree_cpp)
  set(NEBULABT_BT_CPP_TARGET BT::behaviortree_cpp)
elseif(TARGET behaviortree_cpp)
  set(NEBULABT_BT_CPP_TARGET behaviortree_cpp)
else()
  message(FATAL_ERROR "BehaviorTree.CPP target not found")
endif()

add_library(nebulabt
  src/core/failure.cpp
  src/core/journal.cpp
  src/core/journal_file.cpp
  src/core/pack.cpp
  src/core/scheduler.cpp
  src/core/schema.cpp
  src/core/engine.cpp
  src/core/engine_pool.cpp
  src/core/executor.cpp
  src/core/adapter.cpp
  src/core/engine_core.cpp
  src/core/journal_host.cpp
  src/core/compensation.cpp
  src/core/pack_router.cpp
  src/core/resource_queue.cpp
  src/core/resource_policy.cpp
  src/core/events.cpp
  src/core/task_group.cpp
  src/core/group_store.cpp
  src/core/group_persistence.cpp
  src/core/signals.cpp
  src/core/bridge_node.cpp
  src/core/node_stats.cpp
  src/core/manifest_io.cpp
  src/core/nebula_ctx.cpp
  src/core/task.cpp
  src/core/lifecycle.cpp
  src/core/tree_check.cpp
  src/nodes/checkpoint.cpp
  src/nodes/compensable.cpp
  src/nodes/for_each.cpp
  src/nodes/llm_decision.cpp
  src/nodes/reactive_guard.cpp
  src/nodes/retry_with_delay.cpp
  src/nodes/switch_n.cpp
  src/nodes/while_loop.cpp)
add_library(nebulabt::nebulabt ALIAS nebulabt)

if(NEBULABT_RECORDER)
  target_sources(nebulabt PRIVATE src/core/studio.cpp)
else()
  target_compile_definitions(nebulabt INTERFACE NEBULABT_NO_STUDIO_RECORDER)
endif()

target_include_directories(nebulabt PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>
  PRIVATE $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>)

target_compile_features(nebulabt PUBLIC cxx_std_17)
target_link_libraries(nebulabt PUBLIC ${NEBULABT_BT_CPP_TARGET})

# BT.CPP's static source export omits its private vendored archives.
set(NEBULABT_BT_PRIVATE_ARCHIVES "")
if(NEBULABT_BT_FROM_SOURCE)
  foreach(dependency IN ITEMS tinyxml2 minitrace)
    if(TARGET ${dependency})
      list(APPEND NEBULABT_BT_PRIVATE_ARCHIVES ${dependency})
      install(FILES "$<TARGET_FILE:${dependency}>" DESTINATION "${CMAKE_INSTALL_LIBDIR}/nebulabt"
              RENAME "${CMAKE_STATIC_LIBRARY_PREFIX}${dependency}${CMAKE_STATIC_LIBRARY_SUFFIX}")
      target_link_libraries(nebulabt PRIVATE $<INSTALL_INTERFACE:nebulabt::bt_${dependency}>)
    endif()
  endforeach()
endif()

if(NEBULABT_WITH_YAML)
  find_package(yaml-cpp REQUIRED)
  if(TARGET yaml-cpp::yaml-cpp)
    target_link_libraries(nebulabt PUBLIC yaml-cpp::yaml-cpp)
  else()
    target_link_libraries(nebulabt PUBLIC yaml-cpp)
  endif()
  target_compile_definitions(nebulabt PUBLIC NEBULABT_HAVE_YAML)
endif()

# Groot2 实时可视化(M7):显式关闭时以 NEBULABT_NO_GROOT2 守护,
# TaskSpec.groot2_port 仅告警不生效(选项声明在文件顶部:FetchContent
# 之前必须已可读取)
if(NEBULABT_WITH_GROOT2)
  if(TARGET libzmq)
    target_link_libraries(nebulabt PRIVATE $<BUILD_INTERFACE:libzmq>)
  else()
    find_library(NEBULABT_ZMQ_LIBRARY NAMES zmq libzmq.so.5)
    if(NOT NEBULABT_ZMQ_LIBRARY)
      message(FATAL_ERROR "Groot2 requires ZeroMQ (or disable NEBULABT_WITH_GROOT2)")
    endif()
    target_link_libraries(nebulabt PRIVATE $<BUILD_INTERFACE:${NEBULABT_ZMQ_LIBRARY}>)
  endif()
  target_link_libraries(nebulabt PRIVATE $<INSTALL_INTERFACE:nebulabt::zmq>)
else()
  target_compile_definitions(nebulabt PUBLIC NEBULABT_NO_GROOT2)
endif()

if(NEBULABT_BUILD_EXAMPLES)
  foreach(sample IN ITEMS inspection shift_handoff)
    add_executable(${sample} examples/${sample}.cpp)
    target_link_libraries(${sample} PRIVATE nebulabt::nebulabt)
    if(NEBULABT_BUILD_TESTS)
      add_test(NAME ${sample} COMMAND ${sample})
      set_tests_properties(${sample} PROPERTIES TIMEOUT 15)
    endif()
  endforeach()
  add_executable(embedded_board examples/embedded_board.cpp)
  target_link_libraries(embedded_board PRIVATE nebulabt::nebulabt)
  if(NEBULABT_BUILD_TESTS)
    add_test(NAME embedded_board COMMAND embedded_board)
  endif()
  add_executable(adapter_plugin examples/adapter_plugin.cpp)
  target_link_libraries(adapter_plugin PRIVATE nebulabt::nebulabt)
  if(NEBULABT_BUILD_TESTS)
    add_test(NAME adapter_plugin COMMAND adapter_plugin)
  endif()
  add_subdirectory(examples/hello_tree)
  add_subdirectory(examples/robot_delivery)
  add_subdirectory(examples/game_npc)
  add_subdirectory(examples/order_fulfillment)
  add_subdirectory(examples/zero_compile)
endif()

if(NEBULABT_BUILD_TOOLS)
  add_subdirectory(tools)
endif()

if(NEBULABT_BUILD_TESTS)
  add_subdirectory(tests)
endif()

if(NEBULABT_BUILD_BENCH)
  add_subdirectory(benchmarks)
endif()

# ---------------------------------------------------------------------------
# 安装与 CMake 导出:下游可 find_package(nebulabt) 消费
# ---------------------------------------------------------------------------
install(TARGETS nebulabt
        EXPORT nebulabtTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(DIRECTORY include/nebulabt DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT nebulabtTargets
        FILE nebulabtTargets.cmake
        NAMESPACE nebulabt::
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/nebulabt)

include(CMakePackageConfigHelpers)
configure_package_config_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/cmake/nebulabtConfig.cmake.in"
  "${CMAKE_CURRENT_BINARY_DIR}/nebulabtConfig.cmake"
  INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/nebulabt
  PATH_VARS CMAKE_INSTALL_LIBDIR)
write_basic_package_version_file(
  "${CMAKE_CURRENT_BINARY_DIR}/nebulabtConfigVersion.cmake"
  VERSION ${PROJECT_VERSION}
  COMPATIBILITY SameMajorVersion)
install(FILES
  "${CMAKE_CURRENT_BINARY_DIR}/nebulabtConfig.cmake"
  "${CMAKE_CURRENT_BINARY_DIR}/nebulabtConfigVersion.cmake"
  "${CMAKE_CURRENT_SOURCE_DIR}/cmake/nebulabt-embed.cmake"
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/nebulabt)

target_sources(nebulabt PRIVATE src/core/studio_server.cpp)
if(NEBULABT_SERVER)
  if(NEBULABT_UI)
    set_property(SOURCE src/core/studio_server.cpp APPEND PROPERTY COMPILE_DEFINITIONS NEBULABT_STUDIO_UI)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS studio/studio.html)
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/studio/studio.html" STUDIO_HTML)
    configure_file(tools/studio_template.hpp.in embedded/studio_template.hpp @ONLY)
    set_property(SOURCE src/core/studio_server.cpp APPEND PROPERTY INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}/embedded")
  endif()
  set_property(SOURCE src/core/studio_server.cpp APPEND PROPERTY COMPILE_DEFINITIONS NEBULABT_EMBED_STUDIO)
endif()
if(NEBULABT_BUILD_EXAMPLES AND NEBULABT_SERVER)
  add_executable(studio_host examples/studio_host.cpp)
  target_link_libraries(studio_host PRIVATE nebulabt::nebulabt)
endif()
