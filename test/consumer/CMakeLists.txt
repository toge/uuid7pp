cmake_minimum_required(VERSION 3.25)
project(uuid7pp_consumer LANGUAGES CXX)

find_package(uuid7pp REQUIRED CONFIG)

add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE uuid7pp::uuid7pp)
target_compile_features(consumer PRIVATE cxx_std_23)
