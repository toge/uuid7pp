cmake_minimum_required(VERSION 3.25)
project(uuid7pp VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)
list(PREPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# WASI (wasip1/wasip2) ターゲット判定 (CMAKE_SYSTEM_PROCESSOR + __wasi__ で検出)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "wasm32" AND CMAKE_SYSTEM_NAME STREQUAL "WASI")
  set(UUID7PP_WASI_TARGET ON)
else()
  set(UUID7PP_WASI_TARGET OFF)
endif()

option(UUID7PP_INSTALL "Generate install target" ${PROJECT_IS_TOP_LEVEL})

if(PROJECT_IS_TOP_LEVEL)
  option(UUID7PP_BUILD_TEST "Build tests" ON)
  option(UUID7PP_BUILD_SAMPLE "Build sample" ON)
  option(UUID7PP_STATIC "static binary for sample" OFF)

  set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

  ## C++ Standard selection (top-level only; 消費側は target_compile_features に従う)
  set(CMAKE_CXX_STANDARD 23)
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
  set(CMAKE_CXX_EXTENSIONS OFF)

  if(UUID7PP_WASI_TARGET)
    set(CMAKE_CROSSCOMPILING_EMULATOR "wasmtime" CACHE FILEPATH "WASM runtime for tests")
  endif()

  ## 開発用の警告・最適化フラグ (親プロジェクトには波及させない)
  if(MSVC)
    add_compile_options(/W4 /std:c++latest)
  elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    add_compile_options(-Wall -Wextra -pedantic)
    if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
      add_compile_options(-O3)
    endif()
    if(NOT UUID7PP_WASI_TARGET AND NOT CMAKE_CROSSCOMPILING)
      add_compile_options(-march=native)
    endif()
    include(CheckCXXCompilerFlag)
    check_cxx_compiler_flag(-fno-link-libatomic UUID7PP_CXX_HAS_NO_LINK_LIBATOMIC)
    if(UUID7PP_CXX_HAS_NO_LINK_LIBATOMIC)
      add_compile_options(-fno-link-libatomic)
      add_link_options(-fno-link-libatomic)
    endif()
  endif()

  ## LTO (Interprocedural Optimization)
  include(CheckIPOSupported)
  check_ipo_supported(RESULT ipo_supported OUTPUT error)
  if(ipo_supported)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION TRUE)
  endif()
endif()

## Dependencies
find_package(simde REQUIRED)

## Library Definition (Header-only)
add_library(uuid7pp INTERFACE)
add_library(uuid7pp::uuid7pp ALIAS uuid7pp)
target_include_directories(uuid7pp INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_link_libraries(uuid7pp INTERFACE simde::simde)
target_compile_features(uuid7pp INTERFACE cxx_std_23)

## Testing
if(PROJECT_IS_TOP_LEVEL AND UUID7PP_BUILD_TEST)
    enable_testing()
    add_subdirectory(test)
endif()

## Sample Application
if(PROJECT_IS_TOP_LEVEL AND UUID7PP_BUILD_SAMPLE AND NOT UUID7PP_WASI_TARGET)
    add_executable(sample sample.cpp)
    target_link_libraries(sample PRIVATE uuid7pp)
    if(UUID7PP_STATIC AND (CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID STREQUAL "Clang"))
        target_link_options(sample PRIVATE -static -static-libstdc++ -static-libgcc)
    endif()
endif()

if(UUID7PP_INSTALL)
    ## Installation
    install(TARGETS uuid7pp EXPORT uuid7ppTargets)
    install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/uuid7pp.hpp DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

    install(EXPORT uuid7ppTargets
        FILE uuid7ppTargets.cmake
        NAMESPACE uuid7pp::
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/uuid7pp
    )

    # Config file for find_package
    include(CMakePackageConfigHelpers)
    configure_package_config_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/uuid7ppConfig.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/uuid7ppConfig.cmake"
        INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/uuid7pp"
    )

    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/uuid7ppConfigVersion.cmake"
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY AnyNewerVersion
    )

    install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/uuid7ppConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/uuid7ppConfigVersion.cmake"
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/Findsimde.cmake"
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/uuid7pp
    )
endif()
