cmake_minimum_required(VERSION 3.20)
project(RoboEdge LANGUAGES C CXX)

option(ROBOEDGE_BUILD_TESTS "构建 RoboEdge 单元与集成测试" ON)

add_library(roboedge_core STATIC
    core/src/base/log_sink.cpp
    core/src/protocol/crc16.cpp
    core/src/protocol/binary_sensor_protocol.cpp
    core/src/transport/serial_transport.cpp
    core/src/transport/udp_transport.cpp
)
add_library(roboedge::core ALIAS roboedge_core)
target_include_directories(roboedge_core PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/core/include>"
)
target_compile_features(roboedge_core PUBLIC cxx_std_20)
set_target_properties(roboedge_core PROPERTIES CXX_EXTENSIONS OFF)
target_compile_options(roboedge_core PRIVATE -Wall -Wextra -Wpedantic)

add_executable(roboedge-sim tools/simulator/main.cpp)
target_link_libraries(roboedge-sim PRIVATE roboedge::core)
set_target_properties(roboedge-sim PROPERTIES CXX_EXTENSIONS OFF)
target_compile_options(roboedge-sim PRIVATE -Wall -Wextra -Wpedantic)

if(ROBOEDGE_BUILD_TESTS)
    enable_testing()
    find_package(Threads REQUIRED)
    option(ROBOEDGE_GTEST_FROM_SOURCE "强制从本地源码构建 GoogleTest" OFF)
    set(ROBOEDGE_GTEST_SOURCE_DIR "/usr/src/googletest" CACHE PATH "GoogleTest 源码目录")

    # 交叉编译时跳过宿主机包查找，避免导入错误架构的预编译库。
    if(NOT CMAKE_CROSSCOMPILING AND NOT ROBOEDGE_GTEST_FROM_SOURCE)
        find_package(GTest QUIET)
    endif()
    if(NOT TARGET GTest::gtest_main)
        set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
        set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
        add_subdirectory("${ROBOEDGE_GTEST_SOURCE_DIR}"
                         "${CMAKE_BINARY_DIR}/_deps/googletest" EXCLUDE_FROM_ALL)
    endif()

    function(roboedge_add_unit_test target)
        add_executable(${target} tests/unit/${target}.cpp)
        set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF)
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
        target_link_libraries(${target} PRIVATE roboedge::core GTest::gtest_main Threads::Threads)
        add_test(NAME ${target} COMMAND ${target})
        set_tests_properties(${target} PROPERTIES TIMEOUT 15)
    endfunction()

    roboedge_add_unit_test(unique_fd_test)
    roboedge_add_unit_test(serial_transport_test)
    roboedge_add_unit_test(udp_transport_test)
    roboedge_add_unit_test(binary_sensor_protocol_test)
    # 仅在测试可执行文件内模拟 PTY 难以稳定触发的系统调用返回值。
    target_link_options(unique_fd_test PRIVATE "LINKER:--wrap=close")
    target_link_options(serial_transport_test PRIVATE
        "LINKER:--wrap=read" "LINKER:--wrap=write" "LINKER:--wrap=tcgetattr")

    add_executable(transport_integration_test tests/integration/transport_integration_test.cpp)
    set_target_properties(transport_integration_test PROPERTIES CXX_EXTENSIONS OFF)
    target_compile_options(transport_integration_test PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(transport_integration_test PRIVATE
        roboedge::core GTest::gtest_main Threads::Threads)
    add_test(NAME transport_integration_test COMMAND transport_integration_test)
    set_tests_properties(transport_integration_test PROPERTIES TIMEOUT 15)
endif()
