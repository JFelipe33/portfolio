cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(apisens_test_weight)

# U-04: the same weight.c the weight node runs, tested on the host (native_sim)
set(NODE_SRC ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_include_directories(app PRIVATE ${NODE_SRC})
target_sources(app PRIVATE src/main.c ${NODE_SRC}/weight.c)
