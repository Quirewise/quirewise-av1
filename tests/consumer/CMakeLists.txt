cmake_minimum_required(VERSION 3.16)

project(quirewise_av1_consumer LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# Consumer that uses ONLY the installed public header and installed CMake
# package.  It has no reference to the quirewise-av1 source tree.
find_package(QuirewiseAv1 0.1 CONFIG REQUIRED)

option(CONSUMER_LINK_SHARED "Link against Quirewise::av1-shared" OFF)

add_executable(qwav1_consumer main.c)
if(CONSUMER_LINK_SHARED)
    target_link_libraries(qwav1_consumer PRIVATE Quirewise::av1-shared)
else()
    target_link_libraries(qwav1_consumer PRIVATE Quirewise::av1)
endif()
