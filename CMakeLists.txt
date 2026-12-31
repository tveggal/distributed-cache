cmake_minimum_required(VERSION 3.16)
project(distributed_cache LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(DCACHE_BUILD_TESTS "Build unit tests" ON)

add_library(dcache
    src/protocol.cpp
    src/net.cpp
    src/cache_store.cpp
    src/hash_ring.cpp
    src/cluster_client.cpp
)
target_include_directories(dcache PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_options(dcache PRIVATE -Wall -Wextra -Wpedantic)
find_package(Threads REQUIRED)
target_link_libraries(dcache PUBLIC Threads::Threads)

add_executable(cache_node apps/cache_node.cpp)
target_link_libraries(cache_node PRIVATE dcache)
target_compile_options(cache_node PRIVATE -Wall -Wextra -Wpedantic)

add_executable(cache_cli apps/cache_cli.cpp)
target_link_libraries(cache_cli PRIVATE dcache)
target_compile_options(cache_cli PRIVATE -Wall -Wextra -Wpedantic)

if(DCACHE_BUILD_TESTS)
    enable_testing()
    add_executable(dcache_tests tests/unit_tests.cpp)
    target_link_libraries(dcache_tests PRIVATE dcache)
    target_compile_options(dcache_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME dcache_unit_tests COMMAND dcache_tests)
endif()
