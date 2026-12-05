# The portable app sources are shared with the host build (../../CMakeLists.txt).
set(SRC_ROOT ${CMAKE_CURRENT_LIST_DIR}/../../src)

idf_component_register(
  SRCS
    main.cpp
    ${SRC_ROOT}/app/app.cpp
    ${SRC_ROOT}/app/keymap.cpp
    ${SRC_ROOT}/app/sonar.cpp
    ${SRC_ROOT}/app/spectrum.cpp
  INCLUDE_DIRS . ${SRC_ROOT}
  REQUIRES M5Unified M5GFX esp_timer esp_app_format esp_driver_rmt esp_driver_i2s)
