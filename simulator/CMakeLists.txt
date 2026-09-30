cmake_minimum_required(VERSION 3.10)
project(simulator C)

find_package(SDL2 REQUIRED)

# Paths
set(LVGL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../managed_components/lvgl__lvgl")
set(PM_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../components/page_manager")
set(PAGES_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../components/app_pages")

# LVGL: compile all sources
file(GLOB_RECURSE LVGL_SOURCES "${LVGL_DIR}/src/*.c")
list(FILTER LVGL_SOURCES EXCLUDE REGEX "/test/")
list(FILTER LVGL_SOURCES EXCLUDE REGEX "/tests/")
list(FILTER LVGL_SOURCES EXCLUDE REGEX "Test")

add_library(lvgl STATIC ${LVGL_SOURCES})
target_include_directories(lvgl PUBLIC
    ${LVGL_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_compile_definitions(lvgl PUBLIC
    LV_CONF_PATH="${CMAKE_CURRENT_SOURCE_DIR}/lv_conf.h"
)

# Page manager (dual-mode library)
add_subdirectory(${PM_DIR} page_manager)

# Simulator executable
file(GLOB_RECURSE PAGES_SOURCES "${PAGES_DIR}/src/**.c")
set(PAGES_ASSETS_DIR "${PAGES_DIR}/assets")
file(GLOB_RECURSE PAGES_ASSETS "${PAGES_ASSETS_DIR}/**.c")


add_executable(simulator
    main.c
    ${PAGES_SOURCES}
    ${PAGES_ASSETS}
)
target_include_directories(simulator PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${PAGES_DIR}/include
    ${LVGL_DIR}
)
target_compile_definitions(simulator PRIVATE LV_LVGL_H_INCLUDE_SIMPLE SIMULATOR)
target_link_libraries(simulator page_manager lvgl SDL2::SDL2 m pthread)
