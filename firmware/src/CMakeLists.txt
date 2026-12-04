set(COMMON_SOURCES
    main.c rgb.c savedata.c config.c commands.c cli.c lzfx.c
    usb_descriptors.c gesture.c hid.c ps4key.c)

function(make_firmware board board_def)
    if (board_def STREQUAL "BOARD_DIVA_PRO")
        # ZhouSensor DIVA Pro sub-boards over serial instead of GPIO/MPR121/hall keys
        set(HW_SOURCES links.c zios.c button_zios.c slider_zios.c hebtn_ir.c)
    else()
        set(HW_SOURCES slider.c button.c mpr121.c hebtn.c)
    endif()

    add_executable(${board} ${COMMON_SOURCES} ${HW_SOURCES})
    target_compile_definitions(${board} PUBLIC ${board_def})
    pico_enable_stdio_usb(${board} 1)
    pico_enable_stdio_uart(${board} 0)

    pico_generate_pio_header(${board} ${CMAKE_CURRENT_LIST_DIR}/ws2812.pio)

    target_compile_options(${board} PRIVATE -Wall -Werror -Wfatal-errors -O3)
    target_include_directories(${board} PRIVATE ${CMAKE_CURRENT_LIST_DIR})

    target_link_libraries(${board} PRIVATE
        pico_multicore pico_stdlib hardware_pio hardware_flash
        hardware_adc hardware_i2c hardware_uart hardware_watchdog pico_rand pico_mbedtls
        tinyusb_device tinyusb_board)

    pico_add_extra_outputs(${board})

    # portable replacements for the original "touch" / "cp" steps
    add_custom_command(TARGET ${board} PRE_BUILD
        COMMAND ${CMAKE_COMMAND} -E touch ${CMAKE_CURRENT_SOURCE_DIR}/cli.c)

    add_custom_command(TARGET ${board} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy ${board}.uf2 ${CMAKE_CURRENT_LIST_DIR}/..)
endfunction()

option(BUILD_DIVA_PICO "Also build the original Diva Pico target" OFF)
if (BUILD_DIVA_PICO)
    make_firmware(diva_pico BOARD_DIVA_PICO)
endif()
make_firmware(diva_pro BOARD_DIVA_PRO)
