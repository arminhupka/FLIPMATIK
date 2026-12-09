cmake_minimum_required(VERSION 3.22)
project(FLIPMATIK VERSION 0.8.4 LANGUAGES C CXX)

set(JUCE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/JUCE" CACHE PATH "Local JUCE checkout")
add_subdirectory("${JUCE_SOURCE_DIR}" juce)

# A build that is not the shipping one must never be called plain "FLIPMATIK": installed beside the real plug-in it
# would be indistinguishable in the host's list, and the host would hand it the shipping plug-in's cached scan and
# its saved sessions. Setting a suffix renames the product, the bundle id and the four-character code the host keys
# its cache on, so a test build is its own plug-in:
#
#     cmake -B build-lab -DFLIPMATIK_BUILD_SUFFIX=LAB
#
# The licence and the preset library are deliberately NOT suffixed: they key off kProductName in
# Source/licensing/LicenseConfig.h, which stays "FLIPMATIK", so a test build sees the activation and the presets
# that are already on the machine.
set(FLIPMATIK_BUILD_SUFFIX "" CACHE STRING
    "Marks a build as not the shipping one: suffixes the product name, bundle id and plug-in code.")
set(flipmatik_product "FLIPMATIK")
set(flipmatik_bundle "com.producersources.flipmatik")
set(flipmatik_code "Tpm2")
if(FLIPMATIK_BUILD_SUFFIX)
    string(TOUPPER "${FLIPMATIK_BUILD_SUFFIX}" flipmatik_suffix)
    string(REGEX REPLACE "[^A-Za-z0-9]" "" flipmatik_suffix "${flipmatik_suffix}")
    if(flipmatik_suffix STREQUAL "")
        message(FATAL_ERROR "FLIPMATIK_BUILD_SUFFIX needs at least one letter or digit.")
    endif()
    string(TOLOWER "${flipmatik_suffix}" flipmatik_suffix_lower)
    set(flipmatik_product "FLIPMATIK ${flipmatik_suffix}")
    set(flipmatik_bundle "com.producersources.flipmatik${flipmatik_suffix_lower}")
    # Exactly four characters, as JUCE requires, and distinct from Tpm2 for any suffix.
    string(SUBSTRING "${flipmatik_suffix_lower}xxx" 0 3 flipmatik_code_tail)
    set(flipmatik_code "T${flipmatik_code_tail}")
    message(STATUS "flipmatik: test build \"${flipmatik_product}\" (${flipmatik_bundle}, code ${flipmatik_code})")
else()
    message(STATUS "flipmatik: shipping identity \"FLIPMATIK\" (code Tpm2)")
endif()

juce_add_plugin(FLIPMATIK
    COMPANY_NAME "Producersources"
    BUNDLE_ID "${flipmatik_bundle}"
    PRODUCT_NAME "${flipmatik_product}"
    PLUGIN_MANUFACTURER_CODE Tprj
    PLUGIN_CODE "${flipmatik_code}"
    VST3_CATEGORIES Fx Modulation
    NEEDS_MIDI_INPUT TRUE
    FORMATS VST3 Standalone
    COPY_PLUGIN_AFTER_BUILD FALSE)

set_target_properties(FLIPMATIK_Standalone PROPERTIES OUTPUT_NAME "${flipmatik_product}")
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
    Source/EffectGuide.cpp
    Source/RetroArt.h
    Source/EffectNames.h
    Source/RackPresets.h
    Source/ImpulsePack.cpp
    Source/ImpulsePack.h
    Source/licensing/LicenseManager.cpp
    Source/licensing/LicenseManager.h
    Source/licensing/LicenseApiClient.cpp
    Source/licensing/LicenseApiClient.h
    Source/licensing/LicenseStorage.cpp
    Source/licensing/LicenseStorage.h
    Source/licensing/LicenseConfig.h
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
target_link_libraries(FLIPMATIK PRIVATE FLIPMATIKArt FLIPMATIKPresets FLIPMATIKImpulses juce::juce_audio_processors juce::juce_audio_utils juce::juce_dsp
    juce::juce_cryptography)   # REQUIRED by the licence client: RSAKey, SHA256, BlowFish

# Declared HERE, above the licence block, because that block reads BUILD_TESTING to
# decide whether to compile the test bypass. CMake evaluates top to bottom: if the
# option() were declared further down (as it was originally), the licence block would
# read an undefined value, skip the bypass, and the tests would still be built and
# then fail on a silent processBlock.
option(BUILD_TESTING "Build JUCE editor and transport tests" ON)

# ---- Producersources licence (auth2) ----------------------------------------
# A -D on the cmake line only sets a CMake cache variable; it is NOT handed to
# the compiler. Without this block the plug-in silently builds legacy-only and
# a v2 test looks like it passes. Watch the configure log for these messages.
if(DEFINED PS_LICENSE_V2)
  target_compile_definitions(FLIPMATIK PRIVATE PS_LICENSE_V2=${PS_LICENSE_V2})
  message(STATUS "license: PS_LICENSE_V2=${PS_LICENSE_V2}")
endif()
if(DEFINED PS_LICENSE_BASE_URL)
  target_compile_definitions(FLIPMATIK PRIVATE PS_LICENSE_BASE_URL="${PS_LICENSE_BASE_URL}")
  message(STATUS "license: base url = ${PS_LICENSE_BASE_URL}")
endif()
# Every build gets the Producersources secret, on Mac and Windows, test builds included: build/windows-x64 and
# build/test as much as the release folders. A secret given with -D or through the PS_LICENSE_SECRET environment
# variable (the release presets pass it on) wins over this default.
if(NOT PS_LICENSE_SECRET)
  set(PS_LICENSE_SECRET "flip-ps-ps-matik-1990" CACHE STRING "Producersources licence secret" FORCE)
endif()
if(DEFINED PS_LICENSE_SECRET)
  target_compile_definitions(FLIPMATIK PRIVATE PS_LICENSE_SECRET="${PS_LICENSE_SECRET}")
  message(STATUS "license: legacy-fallback secret set")
endif()

# The audio gate has ONE bypass, for the test suite: the tests drive the real
# processor through processBlock and would otherwise all read silence. It is
# compiled in only while BUILD_TESTING is on, so a shipping build configured
# with -DBUILD_TESTING=OFF contains no bypass at all. Never ship BUILD_TESTING=ON.
if(BUILD_TESTING)
  # PUBLIC: the tests include RackEditor.h and must agree with the library on
  # the initial value of rack::licenseGateBypassed, or that inline variable is an
  # ODR violation.
  target_compile_definitions(FLIPMATIK PUBLIC FLIPMATIK_LICENSE_TEST_HOOK=1)
  message(STATUS "license: TEST HOOK COMPILED IN (BUILD_TESTING=ON) - not shippable")
else()
  message(STATUS "license: no test hook (BUILD_TESTING=OFF) - shippable")
endif()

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

if(BUILD_TESTING)
    enable_testing()
    add_subdirectory(Tests)
endif()
