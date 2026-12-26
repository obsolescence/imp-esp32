idf_component_register(SRCS
    "app_main.c"
    "platform_esp32.c"
    "streams.c"
    "config.c"
    "scpt.c"
    "wifi.c"
    "impdefaults.c"
  INCLUDE_DIRS ""
  PRIV_REQUIRES simh esp_wifi esp_netif nvs_flash esp_timer lwip spi_flash mdns)

# scpt.c reads the IMP interface blocks (h316_imp.h is behind VM_IMPTIP)
target_compile_definitions(${COMPONENT_LIB} PRIVATE VM_IMPTIP)
