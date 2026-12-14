idf_component_register(
    SRCS "yierbubu_app.cpp" "canvas2d.cpp" "orig_bear.cpp" "orig_devices.cpp"
         "pet_logic.cpp" "pet_sprites.cpp" "pet_ble.c"
    INCLUDE_DIRS "."
    REQUIRES brookesia_core esp_timer esp_partition bt nvs_flash
    WHOLE_ARCHIVE
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
