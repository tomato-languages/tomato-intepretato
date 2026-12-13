cmake_minimum_required(VERSION 3.14)

project(
    tomato-intepretato
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 23)

if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

include(FetchContent)
FetchContent_Declare(
    json
    URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
)
FetchContent_MakeAvailable(json)

add_subdirectory(lib)
add_subdirectory(bin)

include(CTest)
if(BUILD_TESTING)
    find_package(Python3 3.8 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME regression
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/regression.py
                    $<TARGET_FILE:${PROJECT_NAME}> ${CMAKE_CXX_COMPILER} -v)
    endif()
endif()
