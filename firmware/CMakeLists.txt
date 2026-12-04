cmake_minimum_required(VERSION 3.13)
find_package(Git REQUIRED)
# Look up the firmware revision in the source tree, even for an out-of-tree build.
execute_process(
    COMMAND "${GIT_EXECUTABLE}" rev-parse --short HEAD
    WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}"
    RESULT_VARIABLE GIT_RESULT
    OUTPUT_VARIABLE COMMIT_ID
    OUTPUT_STRIP_TRAILING_WHITESPACE
)
if (NOT GIT_RESULT STREQUAL "0")
    message(FATAL_ERROR "Could not determine the firmware Git commit.")
endif()
message(STATUS "Computed Git Hash: ${COMMIT_ID}")
add_definitions(-DGIT_HASH="${COMMIT_ID}") # Usable in source code.
# Advertise the hash of the same interface definition used to generate the clients.
file(SHA1 "${CMAKE_CURRENT_LIST_DIR}/../device.yml" INTERFACE_HASH_STR)
# Reconfigure when the interface changes so the advertised hash does not go stale.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/../device.yml")
set(BYTE_ARRAY "")
string(LENGTH "${INTERFACE_HASH_STR}" HEX_LEN)
math(EXPR LOOP_MAX "${HEX_LEN} - 1")
foreach(I RANGE 0 ${LOOP_MAX} 2)
    string(SUBSTRING "${INTERFACE_HASH_STR}" ${I} 2 HEX_BYTE)
    list(APPEND BYTE_ARRAY "0x${HEX_BYTE}")
endforeach()
string(JOIN ", " INTERFACE_HASH ${BYTE_ARRAY})
message(STATUS "Device Interface SHA-1 Hash: ${INTERFACE_HASH_STR}")


set(CMAKE_EXPORT_COMPILE_COMMANDS ON) # for clang

set(PICO_BOARD pico2)
set(PICO_PLATFORM rp2350-arm-s)

# Specify USB Manufacturer and Product descriptions.
add_definitions(-DUSBD_MANUFACTURER="Allen Institute")
add_definitions(-DUSBD_PRODUCT="Quad DAC")

if (DEFINED PICO_SDK_PATH)
  message("Using explicitly defined PICO_SDK_PATH.")
elseif (DEFINED ENV{PICO_SDK_PATH} AND NOT DEFINED PICO_SDK_PATH)
  set(PICO_SDK_PATH "$ENV{PICO_SDK_PATH}")
  add_definitions(-DPICO_SDK_PATH="$ENV{PICO_SDK_PATH}")
  message("Using environment variable PICO_SDK_PATH.")
else()
  message(SEND_ERROR "PICO_SDK_PATH is not defined either as an environment "
"variable or explicitly via 'cmake -DPICO_SDK_PATH=<path to pico sdk> ..'")
endif()
include(${PICO_SDK_PATH}/pico_sdk_init.cmake)

set(CMAKE_CXX_STANDARD 23)

project(quac)
pico_sdk_init()


#add_compile_definitions(USE_PRINTF) # for debuggins sd card lib.

add_subdirectory(lib/no-OS-FatFS-SD-SDIO-SPI-RPi-Pico/src lib_build/no_os_fatfs_sd_sdio_spi_rpi_pico)
add_subdirectory(lib/core.pico/firmware lib_build/pico-core)
add_subdirectory(lib/rp2040.pio-ltc264x lib_build/pio-ltc264x)
add_subdirectory(lib/etl lib_build/etl)


add_executable(${PROJECT_NAME}
    src/main.cpp
    src/sd_hw_config.cpp
    src/sd_upload.cpp
    src/quac_app.cpp
    src/core1_file_player.cpp
)

target_compile_definitions(${PROJECT_NAME} PRIVATE
    "INTERFACE_HASH={${INTERFACE_HASH}}"
)

include_directories(inc)

add_library(dma_double_buffer INTERFACE)
target_sources(dma_double_buffer INTERFACE
    inc/dma_double_buffer.h
)

add_library(file_player INTERFACE)
target_sources(file_player INTERFACE
    inc/file_player.h
)

target_link_libraries(dma_double_buffer INTERFACE
  hardware_dma
)

target_link_libraries(file_player INTERFACE
    pio_ltc264x
    no-OS-FatFS-SD-SDIO-SPI-RPi-Pico
    dma_double_buffer
)

target_link_libraries(${PROJECT_NAME}
    pico_stdlib
    pio_ltc264x
    harp_c_app
    harp_sync
    file_player
    no-OS-FatFS-SD-SDIO-SPI-RPi-Pico
    pico_multicore
    pico_sha256 # DMA-backed hash of uploaded file contents.
    pico_util
    etl::etl # CRC-32 of the extended Harp frame.
)

pico_add_extra_outputs(${PROJECT_NAME})

if(DEBUG)
  # Keep SD diagnostics off the USB CDC channel used by Harp.
  target_compile_definitions(${PROJECT_NAME} PRIVATE DEBUG)
  message(STATUS "Debug printf() messages to UART at 921600 baud.")
  pico_enable_stdio_uart(${PROJECT_NAME} 1) # UART stdio for printf.
  # Additional libraries need to have stdio init also.
endif()
