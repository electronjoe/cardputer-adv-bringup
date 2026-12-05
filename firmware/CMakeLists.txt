# ESP-IDF project for the Cardputer ADV. Build with `make fw` (see Makefile).
cmake_minimum_required(VERSION 3.16)

# Use the pinned submodules in third_party/ directly: one copy of each library,
# no component-manager downloads, builds offline once ESP-IDF is installed.
# (M5Unified finds its sibling third_party/M5GFX by directory name.)
set(ENV{IDF_COMPONENT_MANAGER} 0)
set(EXTRA_COMPONENT_DIRS
    ${CMAKE_CURRENT_LIST_DIR}/../third_party/M5GFX
    ${CMAKE_CURRENT_LIST_DIR}/../third_party/M5Unified)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(cardputer_adv_bringup)
