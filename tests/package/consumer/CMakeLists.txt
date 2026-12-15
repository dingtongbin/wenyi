cmake_minimum_required(VERSION 3.25)
project(wenyi_package_consumer LANGUAGES CXX)

find_package(wenyi CONFIG REQUIRED)

add_executable(wenyi_package_consumer main.cpp)
target_link_libraries(wenyi_package_consumer PRIVATE wenyi::client)
target_compile_features(wenyi_package_consumer PRIVATE cxx_std_23)
