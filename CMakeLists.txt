cmake_minimum_required(VERSION 3.24)
project(jemz_modules LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)
FetchContent_Declare(
    nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d
    DOWNLOAD_EXTRACT_TIMESTAMP ON
)
FetchContent_MakeAvailable(nlohmann_json)

if(MSVC)
    set(JEMZ_WARNINGS /W4 /permissive-)
else()
    set(JEMZ_WARNINGS -Wall -Wextra -Wpedantic)
endif()

file(GLOB JEMZ_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)
add_library(jemz_modules STATIC ${JEMZ_SOURCES})
target_include_directories(jemz_modules PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(jemz_modules PUBLIC nlohmann_json::nlohmann_json)
target_compile_definitions(jemz_modules PUBLIC SGGW_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
target_compile_options(jemz_modules PRIVATE ${JEMZ_WARNINGS})

enable_testing()

# One executable per test file. Each runs one case by name, so every case is its own CTest test.
file(GLOB JEMZ_TEST_FILES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tests/*Testing.cpp)
foreach(TEST_FILE ${JEMZ_TEST_FILES})
    get_filename_component(TEST_NAME ${TEST_FILE} NAME_WE)
    add_executable(${TEST_NAME} ${TEST_FILE})
    target_link_libraries(${TEST_NAME} PRIVATE jemz_modules)
    target_compile_options(${TEST_NAME} PRIVATE ${JEMZ_WARNINGS})
    file(STRINGS ${TEST_FILE} CASE_LINES REGEX "^[ \t]*\\{\"[a-z_0-9]+\", *[a-z_0-9]+\\},?[ \t]*$")
    foreach(CASE_LINE ${CASE_LINES})
        string(REGEX REPLACE "^[ \t]*\\{\"([a-z_0-9]+)\".*" "\\1" CASE_NAME "${CASE_LINE}")
        add_test(NAME ${TEST_NAME}.${CASE_NAME} COMMAND ${TEST_NAME} ${CASE_NAME})
    endforeach()
endforeach()
