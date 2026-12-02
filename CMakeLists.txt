# qbert (QBERT.CVP): Gottlieb's 1982 Q*bert arcade game on the ColecoVision.
# The cart runs the arcade board (an 8088, a 6502 with its RIOT, the DAC and
# the Votrax SC-01-A: src/qbert/qb.c, from MAME 0.288) from the user's ROMs on
# the card (NEEDS /ARCADE/qbert.zip), and qbcv sends the picture and the sound to the console
# as the Game Boy kernel's lists. RESET goes back to the menu.
#
#   cmake -B build -G Ninja -DPICO_SDK_PATH=$HOME/pico-sdk
#   ninja -C build                      -> build/QBERT.CVP
#
# Copy QBERT.CVP into the card's /PLUGINS folder.
cmake_minimum_required(VERSION 3.13)

# the cart's SDK: the copy in sdk/ (sdk/README.md)
set(PARROTCART_SDK ${CMAKE_CURRENT_LIST_DIR}/sdk/firmware/revc)
set(PICO_BOARD_HEADER_DIRS ${PARROTCART_SDK}/cvcart_revc/boards)
set(PICO_BOARD cvcart_revc)
set(PICO_PLATFORM rp2350-arm-s)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
# the USB host: sdk/tinyusb (TinyUSB 0.21 and its fixes since), not the pico-sdk's 0.18
include(${PARROTCART_SDK}/sdk/cvpad_tinyusb.cmake)
include(${CMAKE_CURRENT_LIST_DIR}/cmake/pico_sdk_import.cmake)

project(qbert C CXX ASM)
pico_sdk_init()
include(${PARROTCART_SDK}/sdk/cvplugin.cmake)

# The same source makes the same file, whenever it's built: the compiler's
# __DATE__ and __TIME__ (the build date in the binary info) come from
# SOURCE_DATE_EPOCH, fixed here at the tested build's day, 2026-11-21.
set(BUILD_EPOCH 1795262400)
set(CMAKE_C_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=${BUILD_EPOCH})
set(CMAKE_CXX_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=${BUILD_EPOCH})

# the plugin's code (the cart's firmware/revc/qbert/, with plugin/ beside it)
set(S ${CMAKE_CURRENT_LIST_DIR}/src/qbert)
# the kit's lib/ (lib/dips: the settings page), copied here
set(PARROTCART_DIR ${CMAKE_CURRENT_LIST_DIR})

set(OURS ${S}/qbert.c ${S}/qb.c ${S}/m6502.c ${S}/votrax.c ${S}/qbcv.c ${S}/qbrun.c ${S}/qbcard.c ${S}/qbroms.c ${S}/qbopts.c ${CMAKE_CURRENT_LIST_DIR}/src/starwars/swzip.c)
set_source_files_properties(${OURS} PROPERTIES COMPILE_OPTIONS "-Wall;-Wno-unused-function;-fstack-usage")
# the emulation's state is many small statics: in one section each, every
# use needs a separate address loaded (the 6502's code grows by half), so not
set_source_files_properties(${S}/qb.c ${S}/m6502.c ${S}/votrax.c PROPERTIES COMPILE_OPTIONS
                            "-Wall;-Wno-unused-function;-fstack-usage;-fno-data-sections")
# the card's code runs at the start and on the way back to the menu, so it is
# built for size (it saves 10K, which the picture's faster code needs to fit
# below the launch block)
set_source_files_properties(${S}/qbcard.c ${S}/qbroms.c ${S}/qbopts.c ${CMAKE_CURRENT_LIST_DIR}/src/starwars/swzip.c PROPERTIES COMPILE_OPTIONS
                            "-Wall;-Wno-unused-function;-fstack-usage;-Os")
set_source_files_properties(${PARROTCART_SDK}/sdplayer/fsro.c PROPERTIES COMPILE_OPTIONS "-Os")

add_executable(qbert ${OURS} ${PARROTCART_SDK}/midihello/vdp.c
               ${PARROTCART_DIR}/lib/dips/dips.c ${PARROTCART_DIR}/lib/dips/dipscard.c)
target_include_directories(qbert PRIVATE ${S} ${PARROTCART_SDK}/midihello ${PARROTCART_DIR}/lib)
# the Votrax in single precision (the M33's FPU has no double: README.md),
# and the sound's bins and ring for the cart's 5,962 samples a second
target_compile_definitions(qbert PRIVATE PICO_PRINTF_SUPPORT_FLOAT=0 PICO_PRINTF_SUPPORT_EXPONENTIAL=0
                           VT_REAL=float VT_IS_FLOAT=1 QB_NBIN=256 QB_AUD_RING=256)
cvframes_use(qbert)
cvframes_serve2(qbert)      # core 1's bus loop acts on two samples of the pins that agree (sdk/cvfserve.S)
cvsd_use(qbert)
cvpad_use(qbert)                            # USB game pads: the port is a host
# The USB code at -Os: with the USB pad fix (TinyUSB's RP2 host driver polls
# every interrupt endpoint in software, and the Xbox pads) the plugin no
# longer fit below the launch block at -O3. Only core 0 runs it.
file(GLOB_RECURSE usb_os ${PICO_TINYUSB_PATH}/src/*.c)
foreach(f cvpad.c swpro.c hidpad.c xinput.c)
    list(APPEND usb_os ${PARROTCART_SDK}/sdk/${f})
endforeach()
set_property(SOURCE ${usb_os} APPEND PROPERTY COMPILE_OPTIONS -Os)
pico_enable_stdio_usb(qbert 0)
pico_enable_stdio_uart(qbert 0)
cvcart_plugin(qbert ID parrotcart.qbert NAME "Q*bert" VERSION 0.1.14 BY "Parrot Cart"
              NEEDS /ARCADE/qbert.zip USES usb-host dips ICON src/qbert/qbert_icon.txt FILE QBERT.CVP README CART-README.md)
