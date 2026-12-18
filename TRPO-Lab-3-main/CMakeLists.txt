cmake_minimum_required(VERSION 3.20)
project(autosalon_lab4 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)
set(HTTPLIB_USE_OPENSSL_IF_AVAILABLE OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    httplib
    GIT_REPOSITORY https://github.com/yhirose/cpp-httplib.git
    GIT_TAG v0.18.3
)
FetchContent_MakeAvailable(httplib)

FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
)
FetchContent_MakeAvailable(nlohmann_json)

find_package(PostgreSQL REQUIRED)

add_executable(autosalon_server src/main.cpp)
target_link_libraries(autosalon_server PRIVATE
    httplib::httplib
    nlohmann_json::nlohmann_json
    PostgreSQL::PostgreSQL
)
target_include_directories(autosalon_server PRIVATE ${PostgreSQL_INCLUDE_DIRS})
