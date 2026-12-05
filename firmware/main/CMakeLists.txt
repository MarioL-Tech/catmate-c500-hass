idf_component_register(REQUIRED_IDF_TARGETS esp32h2)

if(NOT EXISTS "${CATMATE_ZIG_LIBRARY}")
    message(FATAL_ERROR "Build the Zig firmware with zig build firmware")
endif()

add_prebuilt_library(catmate_zig "${CATMATE_ZIG_LIBRARY}")
target_link_libraries(${COMPONENT_LIB} INTERFACE catmate_zig)
