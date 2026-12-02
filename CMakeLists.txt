cmake_minimum_required(VERSION 3.21)
project(SFXRebuilder VERSION 0.1.26 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
if(NOT DEFINED ENV{GEODE_SDK})
  message(FATAL_ERROR "Set GEODE_SDK to Geode SDK")
endif()
add_library(${PROJECT_NAME} SHARED src/main.cpp src/matcher.cpp)
add_subdirectory($ENV{GEODE_SDK} ${CMAKE_CURRENT_BINARY_DIR}/geode)
setup_geode_mod(${PROJECT_NAME})

# Retry release build after transient external CPM download failure.
