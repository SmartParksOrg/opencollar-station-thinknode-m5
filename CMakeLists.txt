# OpenCollar station for the Elecrow ThinkNode M5. Build with ESP-IDF v5.5.6 (docs/decisions.md, D11).
cmake_minimum_required(VERSION 3.16)

# Build only what main needs, directly or through its components.
set(COMPONENTS main)
set(EXTRA_COMPONENT_DIRS third_party)
set(PROJECT_VER "0.1.0-dev")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(opencollar-station-thinknode-m5)
