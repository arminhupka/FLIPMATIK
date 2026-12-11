add_executable(FLIPMATIKTransportTest test_transport.cpp)
add_executable(FLIPMATIKEditorTest test_editor.cpp)
add_executable(FLIPMATIKSpectralTest test_spectral.cpp)
add_executable(FLIPMATIKVoicesTest test_voices.cpp)
add_executable(FLIPMATIKPigmentTest test_pigment.cpp)
add_executable(FLIPMATIKParadoxTest test_paradox.cpp)
add_executable(FLIPMATIKMoodringTest test_moodring.cpp)
add_executable(FLIPMATIKTimeDebtTest test_timedebt.cpp)
add_executable(FLIPMATIKRicochetTest test_ricochet.cpp)
add_executable(FLIPMATIKFalseMemoryTest test_falsememory.cpp)
add_executable(FLIPMATIKMoltingTest test_molting.cpp)
add_executable(FLIPMATIKFeralTest test_feral.cpp)
add_executable(FLIPMATIKAlloyTest test_alloy.cpp)
add_executable(FLIPMATIKChainTest test_chain.cpp)
add_executable(FLIPMATIKSwayTest test_sway.cpp)
add_executable(FLIPMATIKAzimuthTest test_azimuth.cpp)
add_executable(FLIPMATIKWhiplashTest test_whiplash.cpp)
add_executable(FLIPMATIKStereoChainTest test_stereo_chain.cpp)
add_executable(FLIPMATIKMorphPathTest test_morphpath.cpp)
add_executable(FLIPMATIKShapesTest test_shapes.cpp)
# Not a test: it draws every label to one sheet so the art can be looked at.
add_executable(FLIPMATIKLabelSheet render_labels.cpp)

foreach(test_target IN ITEMS FLIPMATIKTransportTest FLIPMATIKEditorTest FLIPMATIKSpectralTest
                             FLIPMATIKVoicesTest FLIPMATIKPigmentTest
                             FLIPMATIKParadoxTest FLIPMATIKMoodringTest FLIPMATIKTimeDebtTest FLIPMATIKRicochetTest
                             FLIPMATIKFalseMemoryTest FLIPMATIKMoltingTest FLIPMATIKFeralTest
                             FLIPMATIKAlloyTest FLIPMATIKChainTest FLIPMATIKSwayTest FLIPMATIKAzimuthTest FLIPMATIKStereoChainTest
                             FLIPMATIKWhiplashTest FLIPMATIKMorphPathTest FLIPMATIKShapesTest FLIPMATIKLabelSheet)
    target_compile_features(${test_target} PRIVATE cxx_std_20)
    target_include_directories(${test_target} PRIVATE
        "${PROJECT_SOURCE_DIR}/Source"
        "${PROJECT_SOURCE_DIR}/Source/Dsp"
        "${JUCE_SOURCE_DIR}/modules")
    target_compile_definitions(${test_target} PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
    target_link_libraries(${test_target} PRIVATE FLIPMATIK)
endforeach()

add_test(NAME FLIPMATIK.Transport COMMAND FLIPMATIKTransportTest)
add_test(NAME FLIPMATIK.Voices COMMAND FLIPMATIKVoicesTest)
add_test(NAME FLIPMATIK.Pigment COMMAND FLIPMATIKPigmentTest)
add_test(NAME FLIPMATIK.Paradox COMMAND FLIPMATIKParadoxTest "${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME FLIPMATIK.Moodring COMMAND FLIPMATIKMoodringTest "${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME FLIPMATIK.TimeDebt COMMAND FLIPMATIKTimeDebtTest)
add_test(NAME FLIPMATIK.Ricochet COMMAND FLIPMATIKRicochetTest)
add_test(NAME FLIPMATIK.FalseMemory COMMAND FLIPMATIKFalseMemoryTest)
add_test(NAME FLIPMATIK.Molting COMMAND FLIPMATIKMoltingTest)
add_test(NAME FLIPMATIK.Feral COMMAND FLIPMATIKFeralTest)
add_test(NAME FLIPMATIK.Alloy COMMAND FLIPMATIKAlloyTest)
add_test(NAME FLIPMATIK.Chain COMMAND FLIPMATIKChainTest)
add_test(NAME FLIPMATIK.Sway COMMAND FLIPMATIKSwayTest)
add_test(NAME FLIPMATIK.MorphPath COMMAND FLIPMATIKMorphPathTest)
add_test(NAME FLIPMATIK.Shapes COMMAND FLIPMATIKShapesTest)
add_test(NAME FLIPMATIK.Azimuth COMMAND FLIPMATIKAzimuthTest)
add_test(NAME FLIPMATIK.Whiplash COMMAND FLIPMATIKWhiplashTest)
add_test(NAME FLIPMATIK.StereoChain COMMAND FLIPMATIKStereoChainTest)
add_test(NAME FLIPMATIK.Spectral COMMAND FLIPMATIKSpectralTest
    "${PROJECT_SOURCE_DIR}/Resources/Presets/004 BASIC FX/REVERSE/-OCTAVE 1-2.vstpreset")
add_test(NAME FLIPMATIK.Editor COMMAND FLIPMATIKEditorTest
    "${CMAKE_CURRENT_BINARY_DIR}/editor-preview.png"
    "${PROJECT_SOURCE_DIR}/Resources/Presets/004 BASIC FX/REVERSE/-OCTAVE 1-2.vstpreset"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-chorus.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-wide.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-four-effects.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-saturation.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-saturation-125.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-compact-consistency.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-plus-przewijanie.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-stretch.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-stretch-map.png"
    "${CMAKE_CURRENT_BINARY_DIR}/electric-frame.png"
    "${CMAKE_CURRENT_BINARY_DIR}/knob-drop.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-vhs.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-cables.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-cables-scrolled.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-mod-drawer.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-mod-lfo.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-grain.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-grain-controls.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-mod-xy.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-cables-docked.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-cable-feedthrough.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-spectral.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-convolution.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-resonator.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-vocoder.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-full-rack.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-shape.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-logo-flipping.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-logo.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-login.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-patch-bay.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-new-cards.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-cell-panel.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-pigment-panel.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-sway.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-azimuth.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-sway-panel.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-azimuth-panel.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-whiplash.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-whiplash-panel.png"
    "${CMAKE_CURRENT_BINARY_DIR}/editor-mod-figures.png")
