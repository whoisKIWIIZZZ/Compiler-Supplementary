cmake_minimum_required(VERSION 3.20)
project(ToyTensor CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

add_compile_options(-Wall -Wextra)

# src/main.cpp 加上 src/Impls/ 下所有 .cpp; 新增 .cpp 后重新构建 会自动加入.
file(GLOB IMPL_SOURCES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/src/Impls/*.cpp)

add_executable(ttc src/main.cpp ${IMPL_SOURCES})
target_include_directories(ttc PRIVATE ${CMAKE_SOURCE_DIR}/src)

