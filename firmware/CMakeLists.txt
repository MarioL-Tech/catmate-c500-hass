cmake_minimum_required(VERSION 3.16)

if(NOT DEFINED CATMATE_OTA_VERSION)
    set(CATMATE_OTA_VERSION 7)
endif()
set(PROJECT_VER "catmate-${CATMATE_OTA_VERSION}")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
project(catmate)
