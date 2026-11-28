cmake_minimum_required(VERSION 3.20)
project(cast_history_clang_tool LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(LLVM REQUIRED CONFIG)
find_package(Clang REQUIRED CONFIG)

message(STATUS "Found LLVM ${LLVM_PACKAGE_VERSION}")
message(STATUS "Using LLVMConfig.cmake in: ${LLVM_DIR}")
message(STATUS "Using ClangConfig.cmake in: ${Clang_DIR}")

list(APPEND CMAKE_MODULE_PATH "${LLVM_CMAKE_DIR}")
include(AddLLVM)
include(HandleLLVMOptions)

add_executable(cast-history-tool
  src/main.cpp
)

target_include_directories(cast-history-tool PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/include
  ${LLVM_INCLUDE_DIRS}
  ${CLANG_INCLUDE_DIRS}
)

target_compile_definitions(cast-history-tool PRIVATE ${LLVM_DEFINITIONS})

# Default clang resource directory (builtin headers) of the LLVM we build
# against; see src/main.cpp.  An explicit -resource-dir still overrides it.
set(CAST_HISTORY_DEFAULT_RESOURCE_DIR
    "${LLVM_LIBRARY_DIR}/clang/${LLVM_VERSION_MAJOR}"
    CACHE PATH "Clang resource directory used when none is given")
target_compile_definitions(cast-history-tool PRIVATE
  CAST_HISTORY_DEFAULT_RESOURCE_DIR="${CAST_HISTORY_DEFAULT_RESOURCE_DIR}")

# Match LLVM's RTTI setting: a -fno-rtti LLVM (e.g. a source build of LLVM 23)
# provides no typeinfo for llvm::cl / clang::tooling classes the tool derives
# from.  Distribution packages (Ubuntu LLVM 18) are built with RTTI.
if (NOT LLVM_ENABLE_RTTI AND NOT MSVC)
  target_compile_options(cast-history-tool PRIVATE -fno-rtti)
endif()

target_link_libraries(cast-history-tool PRIVATE
  clangAnalysis
  clangAST
  clangBasic
  clangFrontend
  clangLex
  clangRewrite
  clangSerialization
  clangTooling
  clangToolingCore
)

if (MSVC)
  target_compile_options(cast-history-tool PRIVATE /W4)
else()
  target_compile_options(cast-history-tool PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Regression tests (ctest); see design/regression-testing.md.
option(CAST_HISTORY_ENABLE_TESTS "Register regression tests with ctest" ON)
if (CAST_HISTORY_ENABLE_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
