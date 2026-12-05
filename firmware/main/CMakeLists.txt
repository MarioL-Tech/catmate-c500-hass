idf_component_register(SRCS "zigbee.c" "ota.c" "hardware.c" WHOLE_ARCHIVE
                       PRIV_REQUIRES nvs_flash esp_timer app_update esp_driver_gpio esp_driver_ledc espressif__esp-zigbee-lib
                       REQUIRED_IDF_TARGETS esp32h2)

if(NOT CONFIG_ZB_ENABLED OR NOT CONFIG_ZB_ZED)
    message(FATAL_ERROR "Enable Zigbee end-device support in sdkconfig")
endif()

if(NOT CONFIG_PARTITION_TABLE_CUSTOM OR NOT CONFIG_ESPTOOLPY_FLASHSIZE_4MB OR NOT CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE)
    message(FATAL_ERROR "OTA requires the 4 MB rollback-enabled partition layout in sdkconfig.defaults; regenerate the generated sdkconfig")
endif()

if(NOT EXISTS "${CATMATE_ZIG_LIBRARY}")
    message(FATAL_ERROR "Build the Zig firmware with zig build firmware")
endif()

add_prebuilt_library(catmate_zig "${CATMATE_ZIG_LIBRARY}")
target_link_libraries(${COMPONENT_LIB} PRIVATE catmate_zig)
if(NOT DEFINED CATMATE_POSITION_ACTIVE_LOW)
    set(CATMATE_POSITION_ACTIVE_LOW 0)
endif()
target_compile_definitions(${COMPONENT_LIB} PRIVATE CATMATE_OTA_VERSION=${CATMATE_OTA_VERSION}
                                                    CATMATE_POSITION_ACTIVE_LOW=${CATMATE_POSITION_ACTIVE_LOW})
