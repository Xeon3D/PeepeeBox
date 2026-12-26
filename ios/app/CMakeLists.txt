#
# PeepeeBox for iOS: the app.  A project of its own, generated for Xcode, which
# signs it and puts it on the device:
#
#   cmake -S ios/app -B <build>/app -G Xcode -DCMAKE_SYSTEM_NAME=iOS \
#         -DPPB_CORE=<dir with libPeepeeBox.dylib> -DPPB_BUNDLE_ID=<unique id>
#
# ios/scripts/build.sh does this after building the emulator library.
#
cmake_minimum_required(VERSION 3.24)
project(PeepeeBoxApp LANGUAGES C OBJC)

set(PPB_CORE "" CACHE PATH "Directory holding libPeepeeBox.dylib")
set(PPB_BUNDLE_ID "io.github.xeon3d.peepeebox" CACHE STRING "Bundle identifier (unique per Apple ID)")
set(PPB_TEAM "" CACHE STRING "Apple development team id (or pick the team in Xcode)")
get_filename_component(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(DYLIB "${PPB_CORE}/libPeepeeBox.dylib")
if(NOT EXISTS "${DYLIB}")
    message(FATAL_ERROR "No ${DYLIB}: build the emulator first (ios/scripts/build.sh)")
endif()

set(RES "${ROOT}/roms" "${ROOT}/nvr" "${CMAKE_CURRENT_SOURCE_DIR}/Assets.xcassets") # and the icon (android/art/icon.png, on the launcher colour)
add_executable(PeepeeBox MACOSX_BUNDLE PPBApp.m ${RES})
set_source_files_properties(${RES} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
target_include_directories(PeepeeBox PRIVATE "${ROOT}/ios/native")
target_compile_options(PeepeeBox PRIVATE -fobjc-arc)
target_link_libraries(PeepeeBox PRIVATE "${DYLIB}" "-framework UIKit" "-framework Foundation"
    "-framework CoreGraphics" "-framework QuartzCore" "-framework UniformTypeIdentifiers")

set_target_properties(PeepeeBox PROPERTIES
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist"
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${PPB_BUNDLE_ID}"
    XCODE_ATTRIBUTE_CODE_SIGN_STYLE "Automatic"
    XCODE_ATTRIBUTE_DEVELOPMENT_TEAM "${PPB_TEAM}"
    XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
    XCODE_ATTRIBUTE_IPHONEOS_DEPLOYMENT_TARGET "15.0"
    XCODE_ATTRIBUTE_ENABLE_BITCODE "NO"
    XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "AppIcon"
    XCODE_ATTRIBUTE_LD_RUNPATH_SEARCH_PATHS "@executable_path/Frameworks"
    XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC "YES"
    XCODE_EMBED_FRAMEWORKS "${DYLIB}"
    XCODE_EMBED_FRAMEWORKS_CODE_SIGN_ON_COPY ON
    XCODE_EMBED_FRAMEWORKS_REMOVE_HEADERS_ON_COPY ON
)
