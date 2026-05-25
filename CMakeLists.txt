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

add_executable(shm_subscriber
    src/shm_subscriber.cpp
)

target_include_directories(udp_forwarder PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(udp_receiver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(shm_subscriber PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

find_library(EXANIC_LIB NAMES exanic PATHS /usr/lib64 /usr/lib)
if(EXANIC_LIB)
    target_compile_definitions(udp_forwarder PRIVATE MD_FORWARDER_HAS_EXANIC=1)
    target_link_libraries(udp_forwarder PRIVATE ${EXANIC_LIB})
else()
    target_compile_definitions(udp_forwarder PRIVATE MD_FORWARDER_HAS_EXANIC=0)
endif()

find_package(Threads REQUIRED)
target_link_libraries(udp_forwarder PRIVATE Threads::Threads)
target_link_libraries(udp_receiver PRIVATE Threads::Threads)
target_link_libraries(shm_subscriber PRIVATE Threads::Threads)
target_link_libraries(udp_forwarder PRIVATE rt)
target_link_libraries(shm_subscriber PRIVATE rt)
