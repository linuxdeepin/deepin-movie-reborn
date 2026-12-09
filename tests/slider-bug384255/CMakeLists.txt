# SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.10)
project(slider_bug384255_test)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_AUTOMOC ON)

# Qt modules needed for DMRSlider (DSlider, QWidget, QMouseEvent, QSignalSpy)
set(QtModule Core Gui Widgets Test)
find_package(Qt6 REQUIRED ${QtModule})

# DTK widget library (DSlider)
find_package(PkgConfig REQUIRED)
pkg_check_modules(DTK REQUIRED IMPORTED_TARGET dtk6widget dtk6gui)

# Include project source directories for DMRSlider
include_directories(${CMAKE_SOURCE_DIR}/src)
include_directories(${CMAKE_SOURCE_DIR}/src/widgets)
include_directories(${CMAKE_SOURCE_DIR}/src/common)
include_directories(${CMAKE_SOURCE_DIR}/src/libdmr)

# Source files: compile slider.cpp + ddlog.cpp (logging category) + test file
set(SUT_SOURCES
    ${CMAKE_SOURCE_DIR}/src/widgets/slider.cpp
    ${CMAKE_SOURCE_DIR}/src/common/ddlog.cpp
)

add_executable(${PROJECT_NAME}
    ${SUT_SOURCES}
    test_slider_bug384255.cpp
)

# Coverage flags (Debug build, no sanitizer to preserve gcov atexit flush)
set(CMAKE_CXX_FLAGS "-g -fprofile-arcs -ftest-coverage")

# Link DTK and Qt libraries
target_link_libraries(${PROJECT_NAME} PkgConfig::DTK)

foreach(module ${QtModule})
    list(APPEND QtLibs "Qt6::${module}")
endforeach()
list(APPEND QtLibs Qt6::GuiPrivate)
target_link_libraries(${PROJECT_NAME} ${QtLibs})

target_link_libraries(${PROJECT_NAME} gmock gtest gcov)
