cmake_minimum_required(VERSION 3.21)
project(SFXRebuilder VERSION 0.1.30 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
if(NOT DEFINED ENV{GEODE_SDK})
  message(FATAL_ERROR "Set GEODE_SDK to Geode SDK")
endif()
add_library(${PROJECT_NAME} SHARED src/main.cpp src/matcher.cpp)
add_subdirectory($ENV{GEODE_SDK} ${CMAKE_CURRENT_BINARY_DIR}/geode)
# Official OAuth cryptographic identity verification.
include(FetchContent)
set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(USE_SHARED_MBEDTLS_LIBRARY OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MBEDTLS_LIBRARY ON CACHE BOOL "" FORCE)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
FetchContent_Declare(sfx_mbedtls GIT_REPOSITORY https://github.com/Mbed-TLS/mbedtls.git GIT_TAG v3.6.7 GIT_SHALLOW TRUE GIT_SUBMODULES_RECURSE TRUE)
FetchContent_MakeAvailable(sfx_mbedtls)
target_link_libraries(${PROJECT_NAME} mbedcrypto)
if(WIN32)
 target_link_libraries(${PROJECT_NAME} ws2_32)
endif()
setup_geode_mod(${PROJECT_NAME})

# Retry release build after transient external CPM download failure.

# Retry v0.1.30 build after missing push workflow.
