cmake_minimum_required(VERSION 3.16)
project(meal_forensics LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

add_executable(meal-forensics src/meal_forensics.cpp)
target_compile_options(meal-forensics PRIVATE -Wall -Wextra -Wno-unused-parameter)

add_executable(receipt_fields fixture/receipt_fields.cpp)

enable_testing()
add_test(NAME selfcheck
         COMMAND meal-forensics selfcheck --root ${CMAKE_CURRENT_SOURCE_DIR}/samples)
add_test(NAME analyze-smoke
         COMMAND meal-forensics analyze --root ${CMAKE_CURRENT_SOURCE_DIR}/samples
                 --out ${CMAKE_BINARY_DIR}/smoke-out --no-bench --quiet)
