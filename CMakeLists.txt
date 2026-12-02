cmake_minimum_required(VERSION 3.22)
project(FLIPMATIK VERSION 0.8.4 LANGUAGES C CXX)

set(JUCE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/JUCE" CACHE PATH "Local JUCE checkout")
add_subdirectory("${JUCE_SOURCE_DIR}" juce)

juce_add_plugin(FLIPMATIK
    COMPANY_NAME "Producersources"
    BUNDLE_ID "com.producersources.flipmatik"
    PRODUCT_NAME "FLIPMATIK"
    PLUGIN_MANUFACTURER_CODE Tprj
    PLUGIN_CODE Tpm2
    VST3_CATEGORIES Fx Modulation
    NEEDS_MIDI_INPUT TRUE
    FORMATS VST3 Standalone
    COPY_PLUGIN_AFTER_BUILD FALSE)

set_target_properties(FLIPMATIK_Standalone PROPERTIES OUTPUT_NAME "FLIPMATIK")
set(flipmatik_font_licenses
    "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Fonts/Fontshare-FFL.txt"
    "${CMAKE_CURRENT_SOURCE_DIR}/Assets/Fonts/AzeretMono-OFL.txt")
if(APPLE)
    # Bundle layout: only executables belong in Contents/MacOS.
    set(flipmatik_standalone_license_dir "$<TARGET_FILE_DIR:FLIPMATIK_Standalone>/../Resources")
else()
    set(flipmatik_standalone_license_dir "$<TARGET_FILE_DIR:FLIPMATIK_Standalone>")
endif()
add_custom_command(TARGET FLIPMATIK_Standalone POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${flipmatik_standalone_license_dir}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${flipmatik_font_licenses} "${flipmatik_standalone_license_dir}"
    VERBATIM)
add_custom_command(TARGET FLIPMATIK_VST3 POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:FLIPMATIK_VST3>/../Resources"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${flipmatik_font_licenses} "$<TARGET_FILE_DIR:FLIPMATIK_VST3>/../Resources"
    VERBATIM)

# The editor artwork is drawn in code (Source/RetroArt.cpp); only the typefaces are embedded.
juce_add_binary_data(FLIPMATIKArt HEADER_NAME CartridgeArt.h NAMESPACE CartridgeArt
    SOURCES
        Assets/Fonts/TechnorSemibold.otf
        Assets/Fonts/PilcrowRoundedMedium.otf
        Assets/Fonts/PilcrowRoundedSemibold.otf
        Assets/Fonts/AzeretMonoRegular.otf)

# The preset library ships inside the plug-in as one zip and is unpacked into the user's data folder on first run.
file(GLOB_RECURSE flipmatik_preset_files CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Resources/Presets/*")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${flipmatik_preset_files})
set(flipmatik_preset_zip "${CMAKE_CURRENT_BINARY_DIR}/FlipmatikPresets.zip")
file(REMOVE "${flipmatik_preset_zip}")
execute_process(
    COMMAND ${CMAKE_COMMAND} -E tar cf "${flipmatik_preset_zip}" --format=zip Presets
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/Resources"
    RESULT_VARIABLE flipmatik_zip_result)
if(NOT flipmatik_zip_result EQUAL 0)
    message(FATAL_ERROR "Could not pack Resources/Presets")
endif()
juce_add_binary_data(FLIPMATIKPresets HEADER_NAME FlipmatikPresets.h NAMESPACE FlipmatikPresets
    SOURCES "${flipmatik_preset_zip}")

# The Convolution card's impulse library: one scrambled pack built by Tools/impulses/build_pack.py.
juce_add_binary_data(FLIPMATIKImpulses HEADER_NAME FlipmatikImpulses.h NAMESPACE FlipmatikImpulses
    SOURCES Resources/Impulses/impulses.pack)

set(plugin_sources
    Source/RackProcessor.cpp
    Source/RackEditor.cpp
    Source/RackEditor.h
    Source/RetroArt.cpp
    Source/RetroArt.h
    Source/EffectNames.h
    Source/RackPresets.h
    Source/ImpulsePack.cpp
    Source/ImpulsePack.h
    Source/PresetLibrary.h
    Source/PresetFile.h
    Source/Dsp/Effects.h
    Source/Dsp/GlobalEffects.h
    Source/Dsp/Modulation.h
    Source/Dsp/ReverseReverb.h
    Source/Dsp/SpatialEffects.h
    Source/Dsp/TapeDsp.h
    Source/Dsp/TapeTexture.h
    Source/Dsp/TimeStretch.h
    Source/Dsp/VhsDegrade.h
    Source/Dsp/TapeTransport.h
    Source/Dsp/GenerationLoss.h
    Source/Dsp/Convolver.h)
target_sources(FLIPMATIK PRIVATE ${plugin_sources})
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/Source" PREFIX Source FILES ${plugin_sources})
target_include_directories(FLIPMATIK PRIVATE Source/Dsp)
target_include_directories(FLIPMATIK SYSTEM PRIVATE ThirdParty/Signalsmith)
target_compile_features(FLIPMATIK PRIVATE cxx_std_20)
target_compile_options(FLIPMATIK PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>")
target_compile_definitions(FLIPMATIK PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(FLIPMATIK PRIVATE FLIPMATIKArt FLIPMATIKPresets FLIPMATIKImpulses juce::juce_audio_processors juce::juce_audio_utils juce::juce_dsp)

# Reverse-engineering hardening for Release builds: hide internal symbol names and
# strip local/debug symbols from the macOS binaries so a disassembler doesn't get a
# map of the implementation. No LTO here: it was bisected out after it broke the
# transport bar's VFD flicker animation (Display::flicker in Source/RackEditor.cpp)
# on a running build -- confirmed via A/B testing, not caught by the automated tests.
set_target_properties(FLIPMATIK PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)

if(APPLE AND CMAKE_BUILD_TYPE STREQUAL "Release")
    add_custom_command(TARGET FLIPMATIK_VST3 POST_BUILD
        COMMAND strip -x "$<TARGET_FILE:FLIPMATIK_VST3>"
        COMMAND codesign --force --sign - "$<TARGET_BUNDLE_DIR:FLIPMATIK_VST3>"
        VERBATIM)
    add_custom_command(TARGET FLIPMATIK_Standalone POST_BUILD
        COMMAND strip "$<TARGET_FILE:FLIPMATIK_Standalone>"
        COMMAND codesign --force --sign - "$<TARGET_BUNDLE_DIR:FLIPMATIK_Standalone>"
        VERBATIM)
endif()

option(BUILD_TESTING "Build JUCE editor and transport tests" ON)
if(BUILD_TESTING)
    enable_testing()
    add_subdirectory(Tests)
endif()
