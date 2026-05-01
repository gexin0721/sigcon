# 做什么：
# 1. 为 NetworkCore 模块提供独立自测构建入口。
# 2. 直接构建被测源码与自测主程序，不依赖上层 desktop 主工程。
#
# 怎么做：
# 1. 编译 ../src/NetworkCore.cpp 作为被测静态库。
# 2. 编译 NetworkCore_self_test_main.cpp 作为当前有效的自测入口。
# 3. 接入本地 IXWebSocket 与线程库依赖。
#
# 为什么：
# 1. 避免改动上层工程结构。
# 2. 让模块能力验证可以独立配置、独立编译、独立运行。
# 3. 当前仓库中真正参与编译的测试入口是 NetworkCore_self_test_main.cpp。
#
# 说明：
# 1. 当前环境若缺少 ZLIB，可在配置阶段显式传入 -DUSE_ZLIB=OFF。
# 2. 本测试已验证可在 USE_ZLIB=OFF 下完成构建与运行。
cmake_minimum_required(VERSION 3.16)

# 做什么：为 NetworkCore 模块提供独立自测构建入口。
# 怎么做：直接编译被测源码与自测主程序，并接入本地 IXWebSocket 依赖。
# 为什么：避免改动上层工程，先把模块能力验证闭环跑通。
project(NetworkCore_self_test LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Threads REQUIRED)

set(IXWEBSOCKET_DIR ${CMAKE_CURRENT_LIST_DIR}/../../../../lib/IXWebSocket)
if(NOT EXISTS ${IXWEBSOCKET_DIR}/CMakeLists.txt)
    message(FATAL_ERROR "IXWebSocket 未找到，请先补全 desktop/lib/IXWebSocket 依赖后再运行 NetworkCore 自测。")
endif()

add_subdirectory(${IXWEBSOCKET_DIR} ${CMAKE_CURRENT_BINARY_DIR}/ixwebsocket)

add_library(networkcore_under_test STATIC
    ../src/NetworkCore.cpp
)
target_include_directories(networkcore_under_test PUBLIC
    ../incldue
)
target_link_libraries(networkcore_under_test PUBLIC
    ixwebsocket
    Threads::Threads
)

add_executable(NetworkCore_self_test
    NetworkCore_self_test_main.cpp
)
target_link_libraries(NetworkCore_self_test PRIVATE
    networkcore_under_test
    ixwebsocket
    Threads::Threads
)
