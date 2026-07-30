idf_component_register(
        SRCS "wifi_sensing_module.cpp"
        INCLUDE_DIRS "include"
        REQUIRES esp_wifi esp_wifi_sensing
)
