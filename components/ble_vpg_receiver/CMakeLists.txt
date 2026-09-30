# BLE VPG Sender - Dual-mode CMakeLists
# ESP-IDF: used as a component (idf_component_register)
# Standalone: add_subdirectory() produces a static library

set(BVS_SOURCES "src/ble_vpg_receiver.c")
set(BVS_INCLUDE_DIRS "include")

if(COMMAND idf_component_register)
    # ESP-IDF component mode
    idf_component_register(
        SRCS ${BVS_SOURCES}
        INCLUDE_DIRS ${BVS_INCLUDE_DIRS}
        REQUIRES bt nvs_flash
    )
else()
    # Standard CMake library mode
    add_library(ble_vpg_receiver STATIC ${BVS_SOURCES})

    target_include_directories(ble_vpg_receiver PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/${BVS_INCLUDE_DIRS}
    )
endif()
