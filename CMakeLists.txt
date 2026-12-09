# Patch Bay Router: VST3 and AU (macOS), VST3 (Windows).
#
#   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
#   cmake --build build
#
# Add -DFETCHCONTENT_SOURCE_DIR_VST3SDK=<path> to use a local copy of the VST3 SDK instead of downloading it.
# The UI images in resource/ are rendered from the Blender model of the rack (blender/make_ui_assets.py, then
# tools/slice_ui_assets.py, which also writes source/layout.h).
cmake_minimum_required(VERSION 3.25)

if(NOT DEFINED ENV{MACOSX_DEPLOYMENT_TARGET})
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "macOS deployment target")
endif()

project(PatchBayRouter VERSION 1.0.0.0 LANGUAGES C CXX)
if(APPLE)
    enable_language(OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(vst3sdk
    GIT_REPOSITORY https://github.com/steinbergmedia/vst3sdk.git
    GIT_TAG v3.8.1_build_84
    GIT_SHALLOW TRUE
    GIT_SUBMODULES base cmake pluginterfaces public.sdk vstgui4)

# The Audio Unit needs the Xcode generator:
#   cmake -S . -B build-xcode -G Xcode
#   cmake --build build-xcode --config Release --target PatchBayRouter_AU
if(APPLE AND CMAKE_GENERATOR STREQUAL "Xcode")
    # AudioUnitSDK 1.1.0: later releases need C++23. The SDK's AU wrapper builds it with xcodebuild.
    FetchContent_Declare(audiounitsdk
        GIT_REPOSITORY https://github.com/apple/AudioUnitSDK.git
        GIT_TAG AudioUnitSDK-1.1.0
        GIT_SHALLOW TRUE
        SOURCE_SUBDIR none)
    FetchContent_MakeAvailable(audiounitsdk)
    set(SMTG_AUDIOUNIT_SDK_PATH ${audiounitsdk_SOURCE_DIR} CACHE PATH "" FORCE)
    set(SMTG_ENABLE_AUV2_BUILDS ON CACHE BOOL "" FORCE)
    set(SMTG_CODE_SIGN_IDENTITY_MAC "-" CACHE STRING "macOS code signing identity")
endif()

set(SMTG_ENABLE_VST3_PLUGIN_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SMTG_ENABLE_VST3_HOSTING_EXAMPLES OFF CACHE BOOL "Build the SDK editorhost (for testing)")
set(SMTG_ENABLE_VSTGUI_SUPPORT ON CACHE BOOL "" FORCE)
set(SMTG_CREATE_PLUGIN_LINK OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(vst3sdk)
smtg_enable_vst3_sdk()

smtg_add_vst3plugin(PatchBayRouter
    source/version.h
    source/ids.h
    source/dsp.h
    source/presets.h
    source/layout.h
    source/processor.h
    source/processor.cpp
    source/controller.h
    source/controller.cpp
    source/editor.h
    source/editor.cpp
    source/entry.cpp)
target_include_directories(PatchBayRouter PRIVATE source)
target_link_libraries(PatchBayRouter PRIVATE sdk vstgui_support)
smtg_target_configure_version_file(PatchBayRouter)

file(GLOB PBR_IMAGES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/resource/pbr_*.png)
foreach(img ${PBR_IMAGES})
    file(RELATIVE_PATH rel ${CMAKE_CURRENT_SOURCE_DIR} ${img})
    smtg_target_add_plugin_resources(PatchBayRouter RESOURCES ${rel})
endforeach()

if(APPLE)
    smtg_target_set_bundle(PatchBayRouter
        BUNDLE_IDENTIFIER com.savannahdsp.patchbayrouter.vst3
        COMPANY_NAME "Savannah DSP"
        INFOPLIST "${CMAKE_CURRENT_SOURCE_DIR}/resource/Info.plist")
    set_target_properties(PatchBayRouter PROPERTIES MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/resource/Info.plist")

    list(APPEND CMAKE_MODULE_PATH "${vst3sdk_SOURCE_DIR}/cmake/modules")
    include(SMTG_AddVST3AuV2) # defines smtg_target_add_auv2 with Xcode + SMTG_ENABLE_AUV2_BUILDS
    if(COMMAND smtg_target_add_auv2)
        smtg_target_add_auv2(PatchBayRouter_AU
            BUNDLE_NAME "PatchBayRouter"
            BUNDLE_IDENTIFIER com.savannahdsp.patchbayrouter.au
            INFO_PLIST_TEMPLATE "${CMAKE_CURRENT_SOURCE_DIR}/resource/au-info.plist"
            VST3_PLUGIN_TARGET PatchBayRouter)
    endif()
endif()

# ---- Offline test of the audio engine: build/bin/dsp_check
add_executable(dsp_check tools/dsp_check.cpp)
target_include_directories(dsp_check PRIVATE source)
target_link_libraries(dsp_check PRIVATE pluginterfaces)
target_compile_definitions(dsp_check PRIVATE _USE_MATH_DEFINES)
if(APPLE)
    target_link_libraries(dsp_check PRIVATE "-framework CoreFoundation")
endif()
set_target_properties(dsp_check PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

# ---- Test tool: opens the editor off-screen and saves PNGs of it (macOS).
if(APPLE)
    add_executable(ui_capture
        tools/ui_capture.mm
        ${vst3sdk_SOURCE_DIR}/public.sdk/source/vst/hosting/module.cpp
        ${vst3sdk_SOURCE_DIR}/public.sdk/source/vst/hosting/module_mac.mm
        ${vst3sdk_SOURCE_DIR}/public.sdk/source/vst/hosting/plugprovider.cpp
        ${vst3sdk_SOURCE_DIR}/public.sdk/source/common/memorystream.cpp)
    set_source_files_properties(tools/ui_capture.mm ${vst3sdk_SOURCE_DIR}/public.sdk/source/vst/hosting/module_mac.mm
        PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    target_include_directories(ui_capture PRIVATE source)
    target_link_libraries(ui_capture PRIVATE sdk_hosting "-framework Cocoa")
    set_target_properties(ui_capture PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

    # The demo film: plays film/music.f32 through the plug-in and records its window (film/README.md)
    add_executable(film_host
        film/film_host.mm
        ${vst3sdk_SOURCE_DIR}/public.sdk/source/vst/hosting/module.cpp
        ${vst3sdk_SOURCE_DIR}/public.sdk/source/vst/hosting/module_mac.mm
        ${vst3sdk_SOURCE_DIR}/public.sdk/source/vst/hosting/plugprovider.cpp
        ${vst3sdk_SOURCE_DIR}/public.sdk/source/common/memorystream.cpp)
    set_source_files_properties(film/film_host.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
    target_include_directories(film_host PRIVATE source)
    target_link_libraries(film_host PRIVATE sdk_hosting "-framework Cocoa")
    set_target_properties(film_host PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
endif()
