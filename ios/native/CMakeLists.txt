#
# PeepeeBox for iOS: the platform layer of the emulator.
#
#              Built inside PeepeeBox's own CMake tree, as android/native is:
#              on iOS, src/CMakeLists.txt makes the emulator a shared library
#              (libPeepeeBox.dylib) and adds this directory in place of the Qt
#              front end.  Most of it is the Android layer's portable half.
#
set(A ${CMAKE_SOURCE_DIR}/android/native)
add_library(ios_plat OBJECT
    ios_main.cpp
    ios_ui.c
    ios_plat_unix.c
    ${A}/android_plat.c
    ${A}/android_dynld.c
    ${A}/android_globals.c
    ${A}/android_joystick.c
    ${CMAKE_SOURCE_DIR}/src/unix/unix_netsocket.c
    ${CMAKE_SOURCE_DIR}/src/unix/dummy_cdrom_ioctl.c
    ${CMAKE_SOURCE_DIR}/src/unix/dummy_floppy_ioctl.c
)
target_link_libraries(86Box ios_plat ${CMAKE_DL_LIBS})
# The Android files lean on what bionic's headers bring in with them.
target_compile_options(ios_plat PRIVATE "SHELL:-include stdint.h" "SHELL:-include stdio.h" "SHELL:-include stdbool.h")
