cmake_minimum_required(VERSION 3.16)

set(ESPP4A "${CMAKE_CURRENT_LIST_DIR}/third_party/ESPP4-A")
set(SDK "${CMAKE_CURRENT_LIST_DIR}/third_party/openai-live-esp32")
set(DEPS "${CMAKE_CURRENT_LIST_DIR}/.deps")
if(NOT EXISTS "${ESPP4A}/components/espp4_a_boards" OR NOT EXISTS "${SDK}/components/live")
    message(FATAL_ERROR "Missing sources. Run: git submodule update --init")
endif()
if(NOT EXISTS "${DEPS}/mbedtls/mbedtls/library")
    message(FATAL_ERROR "Missing WebRTC sources. Run: python tools/prepare.py")
endif()

# Read by the SDK's live_peer component.
set(ENV{LIVE_PEER_DEPS_DIR} "${DEPS}")

set(BMGR "${ESPP4A}/examples/lcd_lvgl/components/gen_bmgr_codes")
set(EXTRA_COMPONENT_DIRS
    "${SDK}/components/live" "${SDK}/components/live_esp32" "${SDK}/components/live_peer"
    "${DEPS}/mbedtls"
    "${ESPP4A}/components/p4_wireless" "${ESPP4A}/components/gc4023" "${BMGR}")
set(SDKCONFIG_DEFAULTS "sdkconfig.defaults;${BMGR}/board_manager.defaults")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)
set(PROJECT_VER "0.1.0")
project(live_voice)
