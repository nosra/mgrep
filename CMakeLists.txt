cmake_minimum_required(VERSION 3.23)
project(imgrep)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# setting up folder for binary data
set(DATA_DIR "${CMAKE_CURRENT_SOURCE_DIR}/data")

# setting up folder for config(s)
set(CONFIG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/config/config.json")

find_package(nlohmann_json CONFIG REQUIRED)

# main.cpp is our exec
add_executable(imgrep)
target_sources(imgrep
  PRIVATE
    src/main.cpp
)

target_compile_definitions(imgrep
  PRIVATE
    "CONFIG_PATH=\"${CONFIG_DIR}\""
)

target_compile_features(imgrep PRIVATE cxx_std_20)

# composing a library
add_library(scanlib)
target_sources(scanlib
  PRIVATE
    scanlib/dir_scanner.cpp
    scanlib/indexer.cpp
  PUBLIC
    FILE_SET HEADERS
    BASE_DIRS
      scanlib
    FILES
      scanlib/dir_scanner.hpp
      scanlib/indexer.hpp
)

target_compile_definitions(scanlib
  PRIVATE
    "DATA_PATH=\"${DATA_DIR}\""
    "CONFIG_PATH=\"${CONFIG_DIR}\""
)

target_compile_features(scanlib PUBLIC cxx_std_20)

# adding json to the scanlib library
target_link_libraries(scanlib
  PUBLIC
    nlohmann_json::nlohmann_json
)

# linking library to our exec
target_link_libraries(imgrep
  PRIVATE
    scanlib 
)




