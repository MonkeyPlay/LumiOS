cmake_minimum_required(VERSION 3.16)
# The Ito voice, kept out of the repository because of its licence
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/ito/components")
    set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/ito/components")
endif()
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(lumios)
