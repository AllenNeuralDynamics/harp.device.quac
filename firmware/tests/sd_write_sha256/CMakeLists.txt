cmake_minimum_required(VERSION 3.13)

set(PICO_BOARD pico2)
set(PICO_PLATFORM rp2350-arm-s)
if (NOT DEFINED PICO_SDK_PATH)
    set(PICO_SDK_PATH "$ENV{PICO_SDK_PATH}")
endif()
include("${PICO_SDK_PATH}/pico_sdk_init.cmake")

project(test_sd_write_sha256)
set(CMAKE_CXX_STANDARD 23)
pico_sdk_init()

add_subdirectory(../../lib/no-OS-FatFS-SD-SDIO-SPI-RPi-Pico/src lib_build/no_os_fatfs)
add_subdirectory(../../lib/rp2040.pio-ltc264x lib_build/pio-ltc264x)

add_executable(${PROJECT_NAME} src/main.cpp ../../src/sd_hw_config.cpp)
target_include_directories(${PROJECT_NAME} PRIVATE ../../inc)
# Share the board's SD pin setup without letting Harp's TinyUSB config override
# the Pico SDK's USB console configuration for the rest of the test target.
set_property(SOURCE ../../src/sd_hw_config.cpp APPEND PROPERTY INCLUDE_DIRECTORIES
    "${CMAKE_CURRENT_SOURCE_DIR}/../../lib/core.pico/firmware/inc")
target_link_libraries(${PROJECT_NAME}
    pico_stdlib
    pico_sha256
    pio_ltc264x
    no-OS-FatFS-SD-SDIO-SPI-RPi-Pico
)
pico_enable_stdio_usb(${PROJECT_NAME} 1)
pico_add_extra_outputs(${PROJECT_NAME})
