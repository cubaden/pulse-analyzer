cmake_minimum_required(VERSION 3.20)
project(loadgen LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)

set(JSON_BuildTests OFF CACHE INTERNAL "")
FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
)

FetchContent_Declare(
    httplib
    GIT_REPOSITORY https://github.com/yhirose/cpp-httplib.git
    GIT_TAG v0.15.3
)

FetchContent_MakeAvailable(nlohmann_json httplib)

add_executable(loadgen
    src/main.cpp
)

if(MSVC)
    target_compile_options(loadgen PRIVATE /W4)
else()
    target_compile_options(loadgen PRIVATE -Wall -Wextra -Wpedantic)
endif()

target_link_libraries(loadgen PRIVATE
    nlohmann_json::nlohmann_json
    httplib::httplib
)

if(UNIX AND NOT APPLE)
    target_link_libraries(loadgen PRIVATE pthread)
endif()
