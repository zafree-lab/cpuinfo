cmake_minimum_required(VERSION 3.16)

project(clog VERSION 2.1.0 LANGUAGES C CXX)

include(GNUInstallDirs)

option(CLOG_BUILD_SHARED "Build clog as a shared library" ${BUILD_SHARED_LIBS})
option(CLOG_BUILD_TESTS "Build clog C11 and C++17 unit tests" ON)
if(ANDROID)
  option(CLOG_LOG_TO_STDIO "Log to stdout/stderr by default" OFF)
else()
  option(CLOG_LOG_TO_STDIO "Log to stdout/stderr by default" ON)
endif()

if(CLOG_BUILD_SHARED)
  add_library(clog SHARED src/clog.c)
  target_compile_definitions(clog
    PUBLIC CLOG_SHARED
    PRIVATE CLOG_BUILD_DLL)
else()
  add_library(clog STATIC src/clog.c)
endif()

add_library(clog::clog ALIAS clog)

set_target_properties(clog PROPERTIES
  C_STANDARD 11
  C_STANDARD_REQUIRED ON
  C_EXTENSIONS OFF
  PUBLIC_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/include/clog.h;${CMAKE_CURRENT_SOURCE_DIR}/include/clog.hpp")

target_include_directories(clog
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)

if(CLOG_LOG_TO_STDIO)
  target_compile_definitions(clog PRIVATE CLOG_LOG_TO_STDIO=1)
else()
  target_compile_definitions(clog PRIVATE CLOG_LOG_TO_STDIO=0)
endif()

if(MSVC)
  target_compile_options(clog PRIVATE /W4)
else()
  target_compile_options(clog PRIVATE -Wall -Wextra)
  find_package(Threads REQUIRED)
  target_link_libraries(clog PRIVATE Threads::Threads)
endif()

if(ANDROID AND NOT CLOG_LOG_TO_STDIO)
  target_link_libraries(clog PRIVATE log)
endif()

install(TARGETS clog
  EXPORT clog-targets
  RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
  LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
  PUBLIC_HEADER DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")

install(EXPORT clog-targets
  NAMESPACE clog::
  DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/clog")

if(CLOG_BUILD_TESTS)
  enable_testing()

  add_executable(test_clog test/test_clog.c)
  set_target_properties(test_clog PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF)
  if(MSVC)
    target_compile_options(test_clog PRIVATE /W4)
  else()
    target_compile_options(test_clog PRIVATE -Wall -Wextra)
  endif()
  target_link_libraries(test_clog PRIVATE clog::clog)
  add_test(NAME test_clog COMMAND test_clog)

  add_executable(test_clog_cpp test/test_clog_cpp.cpp)
  set_target_properties(test_clog_cpp PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF)
  if(MSVC)
    target_compile_options(test_clog_cpp PRIVATE /W4)
  else()
    target_compile_options(test_clog_cpp PRIVATE -Wall -Wextra)
  endif()
  target_link_libraries(test_clog_cpp PRIVATE clog::clog)
  add_test(NAME test_clog_cpp COMMAND test_clog_cpp)
endif()
