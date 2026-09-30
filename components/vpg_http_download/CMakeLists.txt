# VPG HTTP Download - Dual-mode CMakeLists
# ESP-IDF: used as a component (idf_component_register)
# Standalone: add_subdirectory() produces a static library

set(VHD_SOURCES "src/vpg_http_download.c")
set(VHD_INCLUDE_DIRS "include")

if(COMMAND idf_component_register)
    # ESP-IDF component mode
    idf_component_register(
        SRCS ${VHD_SOURCES}
        INCLUDE_DIRS ${VHD_INCLUDE_DIRS}
        REQUIRES esp_http_client nvs_flash littlefs
    )
else()
    # Standard CMake library mode
    add_library(vpg_http_download STATIC ${VHD_SOURCES})

    target_include_directories(vpg_http_download PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/${VHD_INCLUDE_DIRS}
    )
endif()
