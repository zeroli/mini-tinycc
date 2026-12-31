cmake_minimum_required(VERSION 3.16)
project(mini_tinycc LANGUAGES CXX)

# 使用 C++17，禁止编译器扩展，保证代码可移植
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug)
endif()

if(MSVC)
  add_compile_options(/W4 /utf-8)
else()
  add_compile_options(-Wall -Wextra)
endif()

# 核心库：除 main.cpp 以外的所有源文件（对应 tcc 中的 libtcc）
file(GLOB CORE_SOURCES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/src/*.cpp)
list(REMOVE_ITEM CORE_SOURCES ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(minitcc_core STATIC ${CORE_SOURCES})
target_include_directories(minitcc_core PUBLIC ${CMAKE_SOURCE_DIR}/src)
# 类 Unix 系统上查找宿主符号需要 dlopen/dlsym（Windows 上为空）
target_link_libraries(minitcc_core PUBLIC ${CMAKE_DL_LIBS})
# 自带头文件的目录（stdio.h、string.h 等的精简版）
target_compile_definitions(minitcc_core PRIVATE MINITCC_INCLUDE_DIR="${CMAKE_SOURCE_DIR}/include")

# 命令行驱动程序入口（对应 tcc.c；参数解析等逻辑在核心库的 driver.cpp 中）
add_executable(minitcc src/main.cpp)
target_link_libraries(minitcc PRIVATE minitcc_core)

# 单元测试
file(GLOB TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/tests/*.cpp)
add_executable(unit_tests ${TEST_SOURCES})
target_link_libraries(unit_tests PRIVATE minitcc_core)
target_include_directories(unit_tests PRIVATE ${CMAKE_SOURCE_DIR}/tests)
# 测试需要找到 examples/ 目录
target_compile_definitions(unit_tests PRIVATE MINITCC_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

if(MINGW)
  # 静态链接运行库，避免运行时找不到 libstdc++ 等 DLL
  target_link_options(minitcc PRIVATE -static)
  target_link_options(unit_tests PRIVATE -static)
endif()

enable_testing()
add_test(NAME unit_tests COMMAND unit_tests WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}/tests)
