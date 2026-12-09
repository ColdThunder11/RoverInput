cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# Minimal build: only compile components actually required by main/ (much faster builds).
idf_build_set_property(MINIMAL_BUILD ON)
project(RoverInput)
