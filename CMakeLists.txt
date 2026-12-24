cmake_minimum_required(VERSION 3.21)
project(FH2PimpMyBulbs VERSION 0.10.1 LANGUAGES CXX RC)

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "FH2 Pimp My Bulbs requires a Windows x64 toolchain")
endif()

find_path(FH2_PLATFORM_INCLUDE_DIR fh2mod.h DOC "FH2 Mod Platform SDK include directory")
if(NOT FH2_PLATFORM_INCLUDE_DIR)
    message(FATAL_ERROR "Set FH2_PLATFORM_INCLUDE_DIR to the directory containing fh2mod.h")
endif()

add_library(pimp_my_bulbs_state STATIC src/lighting.cpp)
target_compile_features(pimp_my_bulbs_state PUBLIC cxx_std_17)
target_include_directories(pimp_my_bulbs_state PUBLIC src)

configure_file(src/version.rc.in version.rc @ONLY)
add_library(FH2PimpMyBulbs MODULE src/mod.cpp src/selector.cpp src/beam_preview.cpp
    "${CMAKE_CURRENT_BINARY_DIR}/version.rc")
set_property(SOURCE "${CMAKE_CURRENT_BINARY_DIR}/version.rc" APPEND PROPERTY OBJECT_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/headlights.swatchbin"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/taillights.swatchbin")
option(PIMP_MY_BULBS_TRACE "Log native Paint Car, picker and headlight preview activity" ON)
target_include_directories(FH2PimpMyBulbs PRIVATE "${FH2_PLATFORM_INCLUDE_DIR}")
target_compile_definitions(FH2PimpMyBulbs PRIVATE
    NOMINMAX WIN32_LEAN_AND_MEAN
    PIMP_MY_BULBS_VERSION="${PROJECT_VERSION}"
    PIMP_MY_BULBS_TRACE=$<BOOL:${PIMP_MY_BULBS_TRACE}>
)
target_link_libraries(FH2PimpMyBulbs PRIVATE pimp_my_bulbs_state)
set_target_properties(FH2PimpMyBulbs PROPERTIES PREFIX "")

if(MINGW)
    target_compile_options(FH2PimpMyBulbs PRIVATE -fms-extensions)
    target_link_options(FH2PimpMyBulbs PRIVATE -static)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(lighting_tests tests/lighting.cpp)
    target_link_libraries(lighting_tests PRIVATE pimp_my_bulbs_state)
    if(MINGW)
        target_link_options(lighting_tests PRIVATE -static)
    endif()
    add_test(NAME lighting_state COMMAND lighting_tests)
endif()
