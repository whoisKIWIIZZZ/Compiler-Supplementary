cmake_minimum_required(VERSION 3.20)
project(ToyCCompiler CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

add_compile_options(-Wall -Wextra)

# src/main.cpp 加上 src/Impls/ 下所有 .cpp; 新增 .cpp 后重新 make 会自动加入.
file(GLOB IMPL_SOURCES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/src/Impls/*.cpp)

add_executable(compiler src/main.cpp ${IMPL_SOURCES})
target_include_directories(compiler PRIVATE ${CMAKE_SOURCE_DIR}/src)

# 课程要求在项目根目录运行 ./compiler
set_target_properties(compiler PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR})
