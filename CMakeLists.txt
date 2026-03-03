# For more information about build system see
# https://docs.espressif.com/projects/esp-idf/en/latest/api-guides/build-system.html
# The following five lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.16)

# Disable ccache to prevent Windows file-locking race condition during parallel builds
set(IDF_CCACHE_ENABLE 0)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(test_valitadtion)
