cmake_minimum_required(VERSION 3.10)
project(md_forwarder_proto LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_compile_options(-Wall -Wextra -Wpedantic)

add_executable(udp_forwarder
    src/forwarder.cpp
)

add_executable(udp_receiver
    src/receiver.cpp
)

target_include_directories(udp_forwarder PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(udp_receiver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

find_package(Threads REQUIRED)
target_link_libraries(udp_forwarder PRIVATE Threads::Threads)
target_link_libraries(udp_receiver PRIVATE Threads::Threads)
