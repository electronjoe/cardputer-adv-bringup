# The portable app sources are shared with the host build (../../src/app/BUILD.bazel).
set(SRC_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../src)

idf_component_register(
  SRCS
    main.cpp
    ${SRC_ROOT}/app/app.cpp
    ${SRC_ROOT}/app/keymap.cpp
    ${SRC_ROOT}/app/ping_stats.cpp
    ${SRC_ROOT}/app/sonar.cpp
    ${SRC_ROOT}/app/spectrum.cpp
  INCLUDE_DIRS . ${SRC_ROOT}
  REQUIRES M5Unified M5GFX esp_timer esp_app_format esp_driver_rmt esp_driver_i2s
           esp_wifi esp_netif esp_event nvs_flash lwip)

if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/../wifi_config.local.hpp")
  target_compile_definitions(${COMPONENT_LIB} PRIVATE WIFI_CONFIG_LOCAL=1)
else()
  target_compile_definitions(${COMPONENT_LIB} PRIVATE WIFI_CONFIG_LOCAL=0)
  message(WARNING
    "No WiFi credentials configured for the ping demo app. "
    "Copy firmware/wifi_config.hpp.example to firmware/wifi_config.local.hpp "
    "and fill in kSsid (and kPassword if needed). Building with WiFi unconfigured.")
endif()
