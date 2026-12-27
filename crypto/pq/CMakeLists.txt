cmake_minimum_required(VERSION 3.16)
project(clever_pq VERSION 0.2.0 LANGUAGES C)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

option(CLEVER_PQ_BUILD_SHARED "Build shared library" ON)
option(CLEVER_PQ_BUILD_STATIC "Build static library" ON)
option(CLEVER_PQ_NATIVE "Enable -mcpu=native / -march=native" ON)
if(WIN32)
  option(CLEVER_PQ_SIGNER "Build pthread multi-threaded SLH-DSA Signer" OFF)
else()
  option(CLEVER_PQ_SIGNER "Build pthread multi-threaded SLH-DSA Signer" ON)
endif()

# The core is an object compiled straight from LLVM IR. By default tools/ffi.sh builds it
# (tools/ffi/ship.py; needs clever and LLVM). CLEVER_PQ_CORE_LIB links a prebuilt libclv_pq.a.
# CLEVER_PQ_C compiles the C that tools/dist.sh generates, for hosts without a Direct LLVM target.
set(CLEVER_PQ_CORE_LIB "" CACHE FILEPATH "Prebuilt libclv_pq.a (default: built by tools/ffi.sh)")
set(CLEVER_PQ_C "" CACHE FILEPATH "Generated clever_pq.c to compile instead of the Direct LLVM core")
if(CLEVER_PQ_C)
  set(CLEVER_PQ_SOURCES "${CLEVER_PQ_C}")
  if(NOT MSVC)
    set_source_files_properties("${CLEVER_PQ_C}" PROPERTIES COMPILE_OPTIONS "-w")
  endif()
else()
  if(NOT CLEVER_PQ_CORE_LIB)
    if(CMAKE_SYSTEM_NAME STREQUAL "Darwin" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "arm64")
      set(CLEVER_PQ_TARGET darwin-arm64)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
      set(CLEVER_PQ_TARGET linux-x86_64)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
      set(CLEVER_PQ_TARGET linux-arm64)
    else()
      message(FATAL_ERROR "clever-pq: no Direct LLVM target for ${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}; run tools/dist.sh and set CLEVER_PQ_C to out/dist/clever_pq.c")
    endif()
    set(CLEVER_PQ_CORE_LIB "${CMAKE_CURRENT_SOURCE_DIR}/out/ffi/pq/lib/${CLEVER_PQ_TARGET}/libclv_pq.a")
    file(GLOB_RECURSE CLEVER_PQ_CLVR CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.clvr")
    add_custom_command(OUTPUT "${CLEVER_PQ_CORE_LIB}"
      COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tools/ffi.sh"
      DEPENDS ${CLEVER_PQ_CLVR} "${CMAKE_CURRENT_SOURCE_DIR}/ffi.toml" "${CMAKE_CURRENT_SOURCE_DIR}/clever.toml"
      COMMENT "Building the clever-pq core from LLVM IR" VERBATIM)
  endif()
  set(CLEVER_PQ_CORE_OBJ "${CMAKE_CURRENT_BINARY_DIR}/clv_pq.o")
  add_custom_command(OUTPUT "${CLEVER_PQ_CORE_OBJ}"
    COMMAND "${CMAKE_AR}" x "${CLEVER_PQ_CORE_LIB}" clv_pq.o
    COMMAND "${CMAKE_COMMAND}" -E touch "${CLEVER_PQ_CORE_OBJ}"
    DEPENDS "${CLEVER_PQ_CORE_LIB}" WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" VERBATIM)
  add_custom_target(clever_pq_core DEPENDS "${CLEVER_PQ_CORE_OBJ}")
  set_source_files_properties("${CLEVER_PQ_CORE_OBJ}" PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
  set(CLEVER_PQ_SOURCES "${CLEVER_PQ_CORE_OBJ}")
endif()
set(CLEVER_PQ_HEADERS "${CMAKE_CURRENT_SOURCE_DIR}/include/clever_pq.h")
if(CLEVER_PQ_SIGNER)
  list(APPEND CLEVER_PQ_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/bindings/c/clever_pq_signer.c")
  list(APPEND CLEVER_PQ_HEADERS "${CMAKE_CURRENT_SOURCE_DIR}/bindings/c/clever_pq_signer.h")
  find_package(Threads REQUIRED)
endif()

set(CLEVER_PQ_CORE_CFLAGS "")
if(MSVC)
  list(APPEND CLEVER_PQ_CORE_CFLAGS /O2 /W0 /DNDEBUG)
else()
  list(APPEND CLEVER_PQ_CORE_CFLAGS -O3 -DNDEBUG)
  if(CLEVER_PQ_NATIVE)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|aarch64|ARM64)$")
      list(APPEND CLEVER_PQ_CORE_CFLAGS -mcpu=native)
    else()
      list(APPEND CLEVER_PQ_CORE_CFLAGS -march=native)
    endif()
  endif()
endif()

function(clever_pq_configure_target tgt)
  set_target_properties(${tgt} PROPERTIES LINKER_LANGUAGE C)
  if(TARGET clever_pq_core)
    add_dependencies(${tgt} clever_pq_core)
  endif()
  target_compile_features(${tgt} PUBLIC c_std_11)
  target_compile_options(${tgt} PRIVATE ${CLEVER_PQ_CORE_CFLAGS})
  target_include_directories(${tgt} PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/bindings/c>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
  )
  if(CLEVER_PQ_SIGNER)
    target_link_libraries(${tgt} PUBLIC Threads::Threads)
  endif()
endfunction()

if(CLEVER_PQ_BUILD_STATIC)
  add_library(clever_pq_static STATIC ${CLEVER_PQ_SOURCES})
  set_target_properties(clever_pq_static PROPERTIES OUTPUT_NAME clever_pq POSITION_INDEPENDENT_CODE ON)
  clever_pq_configure_target(clever_pq_static)
  add_library(clever_pq::static ALIAS clever_pq_static)
  add_library(clever_pq::clever_pq ALIAS clever_pq_static)
endif()

if(CLEVER_PQ_BUILD_SHARED)
  add_library(clever_pq_shared SHARED ${CLEVER_PQ_SOURCES})
  set_target_properties(clever_pq_shared PROPERTIES
    OUTPUT_NAME clever_pq
    VERSION ${PROJECT_VERSION}
    SOVERSION 0
    C_VISIBILITY_PRESET default
    WINDOWS_EXPORT_ALL_SYMBOLS ON
  )
  clever_pq_configure_target(clever_pq_shared)
  add_library(clever_pq::shared ALIAS clever_pq_shared)
  if(NOT CLEVER_PQ_BUILD_STATIC)
    add_library(clever_pq::clever_pq ALIAS clever_pq_shared)
  endif()
endif()

# Header-only C++20 wrapper interface target
add_library(clever_pq_cpp INTERFACE)
target_include_directories(clever_pq_cpp INTERFACE
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/bindings/cpp>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_link_libraries(clever_pq_cpp INTERFACE clever_pq::clever_pq)
if(NOT CLEVER_PQ_SIGNER)
  target_compile_definitions(clever_pq_cpp INTERFACE CLEVER_PQ_NO_SIGNER=1)
endif()
add_library(clever_pq::cpp ALIAS clever_pq_cpp)

set(CLEVER_PQ_PC_LIBS_PRIVATE "")
if(CLEVER_PQ_SIGNER AND NOT WIN32)
  set(CLEVER_PQ_PC_LIBS_PRIVATE "-lpthread")
endif()

configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/cmake/clever-pq.pc.in"
  "${CMAKE_CURRENT_BINARY_DIR}/clever-pq.pc"
  @ONLY
)

set(CLEVER_PQ_EXPORT_TARGETS clever_pq_cpp)
if(CLEVER_PQ_BUILD_STATIC)
  list(APPEND CLEVER_PQ_EXPORT_TARGETS clever_pq_static)
endif()
if(CLEVER_PQ_BUILD_SHARED)
  list(APPEND CLEVER_PQ_EXPORT_TARGETS clever_pq_shared)
endif()

install(TARGETS ${CLEVER_PQ_EXPORT_TARGETS}
  EXPORT clever_pqTargets
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
  LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
  RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
)
install(FILES ${CLEVER_PQ_HEADERS} "${CMAKE_CURRENT_SOURCE_DIR}/bindings/cpp/clever_pq.hpp"
  DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/clever-pq.pc"
  DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig"
)
install(EXPORT clever_pqTargets
  FILE clever_pqTargets.cmake
  NAMESPACE clever_pq::
  DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/clever_pq"
)
