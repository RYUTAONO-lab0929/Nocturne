cmake_minimum_required(VERSION 3.25)

# Must come before project(): project() creates an empty CMAKE_OSX_DEPLOYMENT_TARGET
# cache entry, after which a plain set(... CACHE ...) is ignored and the binaries get
# the SDK's version as their minimum (macOS 26 with Xcode 26). An explicit -D wins;
# an environment MACOSX_DEPLOYMENT_TARGET is ignored (pass -D instead).
if(NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version" FORCE)
endif()

project(Nocturne VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(APPLE AND NOT CMAKE_OSX_ARCHITECTURES)
    set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "" FORCE)
endif()

option(NOCTURNE_BUILD_PLUGIN "Build the JUCE plugin targets" ON)
option(NOCTURNE_BUILD_TESTS "Build unit tests" ON)
option(NOCTURNE_SANITIZERS "Build tests with ASan/UBSan" OFF)

# ---------------------------------------------------------------- DSP core
# Header-only, JUCE-free engine. Reusable by tests, CLI and future ports.
add_library(nocturne_dsp INTERFACE)
target_include_directories(nocturne_dsp INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(nocturne_dsp INTERFACE cxx_std_20)
# Floating-point contraction pinned (#192): a * b + c within one expression may
# become one fused multiply-add, never across statements. "on" is Apple clang's
# default for C++, so this changes no result here; it stops a compiler whose
# default is "fast" (GCC) from fusing after inlining, which can differ between the
# plug-in (LTO) and the tests, and would break the soak equivalence test's
# bit-exact compare. Every target that links nocturne_dsp (plug-in, tests, tools)
# gets it; ctest build.fp_contract_pinned checks the compile commands. Order: a
# target's own target_compile_options (even -ffp-contract=fast) come before the
# options it gets from nocturne_dsp's INTERFACE, so this "on" comes later and wins;
# a per-source COMPILE_OPTIONS comes after it and would win, which that test catches.
# Keep the pin on the INTERFACE (do not move it into each target).
# MSVC does not contract by default (/fp:precise without /fp:contract) and gets no flag.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(nocturne_dsp INTERFACE -ffp-contract=on)
endif()

add_executable(nocturne_render tools/rendering/nocturne_render.cpp)
target_link_libraries(nocturne_render PRIVATE nocturne_dsp)

add_executable(nocturne_bench tools/benchmarking/nocturne_bench.cpp)
target_link_libraries(nocturne_bench PRIVATE nocturne_dsp)

# Long-run stress soak (NOC-QA-003): renders simulated minutes through the whole
# audio path with a seeded workload; docs/perf/SOAK.md. Short runs are in ctest below.
add_executable(nocturne_soak tools/stress/nocturne_soak.cpp)
target_link_libraries(nocturne_soak PRIVATE nocturne_dsp)
if(NOCTURNE_SANITIZERS)
    target_compile_options(nocturne_soak PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(nocturne_soak PRIVATE -fsanitize=address,undefined)
endif()

add_executable(lpf_compare tools/analysis/lpf_compare.cpp)
target_link_libraries(lpf_compare PRIVATE nocturne_dsp)
add_executable(osc_alias tools/analysis/osc_alias.cpp)
target_link_libraries(osc_alias PRIVATE nocturne_dsp)
add_executable(mixer_thd tools/analysis/mixer_thd.cpp)
target_link_libraries(mixer_thd PRIVATE nocturne_dsp)
add_executable(osc_morph tools/analysis/osc_morph.cpp)
target_link_libraries(osc_morph PRIVATE nocturne_dsp)

# ---------------------------------------------------------------- Plugin
if(NOCTURNE_BUILD_PLUGIN)
    add_subdirectory(external/JUCE EXCLUDE_FROM_ALL)

    juce_add_plugin(Nocturne
        COMPANY_NAME "Nocturne Audio"
        BUNDLE_ID "dev.nocturne.synth"
        PLUGIN_MANUFACTURER_CODE Nctn
        PLUGIN_CODE Nct6
        FORMATS VST3 AU Standalone
        PRODUCT_NAME "Nocturne"
        IS_SYNTH TRUE
        NEEDS_MIDI_INPUT TRUE
        NEEDS_MIDI_OUTPUT FALSE
        IS_MIDI_EFFECT FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS FALSE
        VST3_CATEGORIES Instrument Synth
        AU_MAIN_TYPE kAudioUnitType_MusicDevice
        COPY_PLUGIN_AFTER_BUILD FALSE)

    # NOC-PRESET-001 (#60): the factory presets ship in every bundle's
    # Contents/Resources/Presets/<Bank>/, the factory root PresetManager reads (#55).
    # Bundle resources: copied when the bundle is built, before the signing below, and
    # re-copied when a preset changes. tests/integration/test_factory_bundle.cpp checks
    # each built bundle holds exactly these files. A preset deleted or renamed in the source
    # stays in an incrementally built bundle (CMake never removes bundle resources), and that
    # test then reports it as extra: delete the bundle or build clean (CI always does).
    file(GLOB_RECURSE NOCTURNE_FACTORY_PRESETS CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/presets/*.nocturnepreset")
    if(APPLE)
        foreach(preset IN LISTS NOCTURNE_FACTORY_PRESETS)
            file(RELATIVE_PATH rel "${CMAKE_CURRENT_SOURCE_DIR}/assets/presets" "${preset}")
            get_filename_component(bank "${rel}" DIRECTORY)
            set_source_files_properties("${preset}" PROPERTIES
                MACOSX_PACKAGE_LOCATION "Resources/Presets/${bank}" HEADER_FILE_ONLY TRUE)
        endforeach()
        foreach(fmt VST3 AU Standalone)
            target_sources(Nocturne_${fmt} PRIVATE ${NOCTURNE_FACTORY_PRESETS})
            # A changed preset relinks the bundle, so the POST_BUILD signing below runs
            # again and seals the new resource (else `codesign --verify` fails).
            set_property(TARGET Nocturne_${fmt} APPEND PROPERTY LINK_DEPENDS ${NOCTURNE_FACTORY_PRESETS})
        endforeach()
    endif()

    # NOC-INFRA-005: ad-hoc sign every bundle after it is built, so it passes
    # `codesign --verify --deep --strict` (JUCE leaves the AU and Standalone with only
    # the linker's signature). Local signature only: no Developer ID, no notarization.
    if(APPLE)
        foreach(fmt VST3 AU Standalone)
            add_custom_command(TARGET Nocturne_${fmt} POST_BUILD
                COMMAND codesign --force --deep --sign - "$<TARGET_BUNDLE_DIR:Nocturne_${fmt}>"
                COMMAND codesign --verify --deep --strict "$<TARGET_BUNDLE_DIR:Nocturne_${fmt}>"
                COMMENT "Ad-hoc signing Nocturne ${fmt} bundle"
                VERBATIM)
        endforeach()
    endif()

    # NOC-GUI-001: bundled SIL OFL typefaces (licences next to each font in assets/fonts/).
    juce_add_binary_data(NocturneFonts
        HEADER_NAME NocturneFonts.h
        NAMESPACE NocturneFonts
        SOURCES
            assets/fonts/TenorSans/TenorSans-Regular.ttf
            assets/fonts/PinyonScript/PinyonScript-Regular.ttf)

    set(NOCTURNE_GUI_SOURCES
        src/gui/NocturneLookAndFeel.cpp
        src/gui/AccessibilityEvents.cpp
        src/gui/GoldKnob.cpp
        src/gui/SevenSegmentDisplay.cpp
        src/gui/Led.cpp
        src/gui/ParameterReadout.cpp
        src/gui/PanelRenderer.cpp
        src/gui/LedSelector.cpp
        src/gui/TapTempoButton.cpp
        src/gui/StepEditor.cpp
        src/gui/NocturnePanel.cpp
        src/gui/PresetBar.cpp
        src/gui/PresetBrowser.cpp
        src/gui/NocturneEditor.cpp)

    target_sources(Nocturne PRIVATE
        src/plugin/PluginProcessor.cpp
        src/plugin/Parameters.cpp
        src/plugin/ParameterText.cpp
        src/plugin/ParameterUndo.cpp
        src/plugin/PresetManager.cpp
        ${NOCTURNE_GUI_SOURCES})

    target_compile_definitions(Nocturne PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0)

    target_link_libraries(Nocturne
        PRIVATE
            nocturne_dsp
            NocturneFonts
            juce::juce_audio_utils
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags)
endif()

# ---------------------------------------------------------------- Tests
if(NOCTURNE_BUILD_TESTS)
    enable_testing()
    add_subdirectory(external/Catch2 EXCLUDE_FROM_ALL)
    add_executable(nocturne_unit_tests tests/unit/test_dsp_core.cpp tests/unit/test_hardware_mapping.cpp tests/unit/test_state_format.cpp tests/unit/test_host_clock.cpp tests/unit/test_tap_tempo.cpp tests/unit/test_lfo_sync.cpp tests/unit/test_lfo_noise.cpp tests/unit/test_effects_chain.cpp tests/unit/test_digital_delay.cpp tests/unit/test_bbd_delay.cpp tests/unit/test_chorus.cpp tests/unit/test_phaser.cpp tests/unit/test_flanger.cpp tests/unit/test_ring_mod.cpp tests/unit/test_reverb.cpp tests/unit/test_spring_reverb.cpp tests/unit/test_lpf_models.cpp tests/unit/test_newton_lowpass.cpp tests/unit/test_headroom.cpp tests/unit/test_vca.cpp tests/unit/test_output_stage.cpp tests/unit/test_osc_alias.cpp tests/unit/test_mixer_stage.cpp tests/unit/test_quality_modes.cpp tests/unit/test_osc_morph.cpp tests/unit/test_filter_order.cpp tests/unit/test_envelope_curves.cpp tests/unit/test_distortion.cpp tests/unit/test_aftertouch.cpp tests/unit/test_glide.cpp tests/unit/test_pan_spread.cpp tests/unit/test_unison.cpp tests/unit/test_key_modes.cpp tests/unit/test_steal_fade.cpp tests/unit/test_master_volume.cpp tests/unit/test_response_curves.cpp tests/unit/test_chord_memory.cpp tests/unit/test_nonfinite_guard.cpp tests/unit/test_midi_param_map.cpp tests/unit/test_arpeggiator.cpp tests/unit/test_sequencer.cpp tests/unit/test_sequence_format.cpp tests/unit/test_midi_learn.cpp tests/unit/test_preset_library.cpp tests/unit/test_mpe.cpp tests/unit/test_fp_contract.cpp tests/unit/test_performance_controllers.cpp)
    target_link_libraries(nocturne_unit_tests PRIVATE nocturne_dsp Catch2::Catch2WithMain)
    if(NOCTURNE_SANITIZERS)
        target_compile_options(nocturne_unit_tests PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(nocturne_unit_tests PRIVATE -fsanitize=address,undefined)
    endif()
    include(${CMAKE_CURRENT_SOURCE_DIR}/external/Catch2/extras/Catch.cmake)
    catch_discover_tests(nocturne_unit_tests)

    # The fp-contract pin above (#192): every compile command of this project's own
    # sources must end up with -ffp-contract=on (no later override, no fast math);
    # the second test feeds the check compile commands that break it, so it can fail.
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        add_test(NAME build.fp_contract_pinned
            COMMAND ${CMAKE_COMMAND} -DCOMPILE_COMMANDS=${CMAKE_BINARY_DIR}/compile_commands.json
                    -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR} -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/cmake/check_fp_contract.cmake)
        add_test(NAME build.fp_contract_check_detects_unpinned
            COMMAND ${CMAKE_COMMAND} -DCOMPILE_COMMANDS=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/fp_contract_unpinned.json
                    -DSOURCE_DIR=/fixture -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/cmake/check_fp_contract.cmake)
        # Exactly the three broken entries, and not the good one, are reported.
        set_tests_properties(build.fp_contract_check_detects_unpinned PROPERTIES
            PASS_REGULAR_EXPRESSION "3 of 4 compile commands not pinned"
            FAIL_REGULAR_EXPRESSION "good\\.cpp")
    endif()

    # Audio regression tests (NOC-QA-002): seeded, feature-based, non-circular
    # (tests/regression/README.md). Engine-only, so every preset runs them.
    add_executable(nocturne_regression_tests tests/regression/test_audio_regression.cpp)
    target_link_libraries(nocturne_regression_tests PRIVATE nocturne_dsp Catch2::Catch2WithMain)
    if(NOCTURNE_SANITIZERS)
        target_compile_options(nocturne_regression_tests PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -O1)  # -O1: the DFT-heavy feature extraction runs ~30 s unoptimised
        target_link_options(nocturne_regression_tests PRIVATE -fsanitize=address,undefined)
    endif()
    catch_discover_tests(nocturne_regression_tests TEST_PREFIX "regression: ")

    # Factory presets (NOC-PRESET-001, #60): every file in assets/presets parses strictly,
    # is in range, and renders a phrase through the whole audio path without NaN,
    # clipping or silence. Engine-only, so every preset runs it; one ctest per bank.
    add_executable(nocturne_preset_tests tests/unit/test_factory_presets.cpp)
    target_link_libraries(nocturne_preset_tests PRIVATE nocturne_dsp Catch2::Catch2WithMain)
    target_compile_definitions(nocturne_preset_tests PRIVATE NOCTURNE_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    if(NOCTURNE_SANITIZERS)
        target_compile_options(nocturne_preset_tests PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer -O1)  # -O1: 100 presets x 8.2 s of audio (phrase 4 s + groups 1.4/1.8/1.0 s) run minutes unoptimised
        target_link_options(nocturne_preset_tests PRIVATE -fsanitize=address,undefined)
    endif()
    catch_discover_tests(nocturne_preset_tests TEST_PREFIX "presets: "
        PROPERTIES ENVIRONMENT "UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1")

    # The committed preset files must be exactly what tools/presets/make_factory_presets.py
    # writes (byte for byte), so a hand edit cannot drift from the generator. Needs Python 3
    # (standard library only). On CI ($CI set, as GitHub Actions does) a missing Python 3 is
    # a configure error, so a runner image change cannot turn the check off; elsewhere both
    # tests are still registered and report "Skipped" (exit 77), so the gap stays visible.
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(NOT Python3_Interpreter_FOUND AND "$ENV{CI}")
        message(FATAL_ERROR "Python 3 not found: presets.generator_check and "
            "presets.generator_check_detects_drift cannot run, and CI ($CI is set) requires them")
    endif()
    if(Python3_Interpreter_FOUND)
        add_test(NAME presets.generator_check
            COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/presets/make_factory_presets.py --check)
        # ... and that check can fail: a value edit, CRLF, a missing or a stray file in a temporary copy.
        add_test(NAME presets.generator_check_detects_drift
            COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/presets/make_factory_presets.py --self-test)
    else()
        message(WARNING "Python 3 not found: presets.generator_check and "
            "presets.generator_check_detects_drift are registered as skipped")
        foreach(name presets.generator_check presets.generator_check_detects_drift)
            add_test(NAME ${name} COMMAND sh -c
                "echo 'Python 3 not found at configure time' >&2; exit 77")
            set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77)
        endforeach()
    endif()

    # CPU guard (NOC-PERF-001): enforced only in optimised builds without
    # sanitizers; elsewhere it exits 77 and ctest reports it as skipped.
    add_executable(nocturne_cpu_guard tests/performance/test_cpu_guard.cpp)
    target_link_libraries(nocturne_cpu_guard PRIVATE nocturne_dsp)
    if(NOT NOCTURNE_SANITIZERS)
        target_compile_definitions(nocturne_cpu_guard PRIVATE
            $<$<CONFIG:Release,RelWithDebInfo,MinSizeRel>:NOCTURNE_PERF_GUARD_ENFORCE>)
    endif()
    add_test(NAME perf.cpu_guard_48k_128_6voices COMMAND nocturne_cpu_guard)
    set_tests_properties(perf.cpu_guard_48k_128_6voices PROPERTIES
        SKIP_RETURN_CODE 77 RUN_SERIAL TRUE LABELS performance TIMEOUT 120)

    # Stress soak (NOC-QA-003, docs/perf/SOAK.md): short seeded runs of the whole
    # audio path, every check hard (CPU time is only printed). Sanitizer builds run
    # them too. The *_detects_* tests inject a fault in the rig (never in src/dsp)
    # and pass only if the named check trips, so the checks are known to fail.
    # Probes every 3 s, so each short soak runs at least two full probes (All Sound Off included).
    foreach(seed 1 2)
        add_test(NAME stress.soak_short_seed${seed}
            COMMAND nocturne_soak --seconds 10 --probe-every 3 --seed ${seed} --quiet)
    endforeach()
    set(NOCTURNE_SOAK_FAULTS
        "nan nonfinite" "stuck stuck_voice stuck" "dc growing_dc silence" "blowup runaway bound"
        "subnormal subnormal subnormal" "alloff all_sound_off alloff" "dropout dead_engine dropout" "cold cold_headroom headroom" "warm warm_headroom headroom")
    set(NOCTURNE_SOAK_TESTS stress.soak_short_seed1 stress.soak_short_seed2)
    foreach(fault IN LISTS NOCTURNE_SOAK_FAULTS)
        # "<inject> [<test name>] <check that must trip>"
        separate_arguments(parts UNIX_COMMAND "${fault}")
        list(GET parts 0 inject)
        list(GET parts -1 check)
        list(GET parts -2 name)
        add_test(NAME stress.soak_detects_${name}
            COMMAND nocturne_soak --seconds 8 --inject ${inject} --expect ${check} --quiet)
        list(APPEND NOCTURNE_SOAK_TESTS stress.soak_detects_${name})
    endforeach()
    # A constant 0.3 offset from the start trips the 10 s DC window (at t = 10 s, during
    # the first probe's silence wait, before that wait's own 20 s limit).
    add_test(NAME stress.soak_detects_dc_offset
        COMMAND nocturne_soak --seconds 12 --inject offset --inject-at 0 --expect dc --quiet)
    list(APPEND NOCTURNE_SOAK_TESTS stress.soak_detects_dc_offset)
    set_tests_properties(${NOCTURNE_SOAK_TESTS} PROPERTIES LABELS stress TIMEOUT 300
        ENVIRONMENT "UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1")

    # Plug-in integration tests (need JUCE): the real processor's state handling.
    if(NOCTURNE_BUILD_PLUGIN)
        juce_add_console_app(nocturne_plugin_tests PRODUCT_NAME "nocturne_plugin_tests")
        target_sources(nocturne_plugin_tests PRIVATE
            tests/integration/test_plugin_state.cpp
            tests/integration/test_plugin_latency.cpp
            tests/integration/test_plugin_clock.cpp
            tests/integration/test_plugin_fx.cpp
            tests/integration/test_plugin_output.cpp
            tests/integration/test_gui_editor.cpp
            tests/integration/test_plugin_chord.cpp
            tests/integration/test_gui_knob.cpp
            tests/integration/test_soak_equivalence.cpp
            tests/integration/test_gui_display.cpp
            tests/integration/test_plugin_midi_params.cpp
            tests/integration/test_plugin_mpe.cpp
            tests/integration/test_plugin_midi_settings.cpp
            tests/integration/test_plugin_arp.cpp
            tests/integration/test_plugin_seq.cpp
            tests/integration/test_gui_panel.cpp
            tests/integration/test_gui_layout.cpp
            tests/integration/test_gui_steps.cpp
            tests/integration/test_gui_a11y_events.cpp
            tests/integration/test_gui_learn_undo_scale.cpp
            tests/integration/test_gui_presets.cpp
            src/plugin/PluginProcessor.cpp
            src/plugin/Parameters.cpp
            src/plugin/ParameterText.cpp
            src/plugin/ParameterUndo.cpp
            src/plugin/PresetManager.cpp
            ${NOCTURNE_GUI_SOURCES})
        target_compile_definitions(nocturne_plugin_tests PRIVATE
            JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
            # Test-only: lets the tests pump the message loop (runDispatchLoopUntil) to deliver
            # cross-thread automation. The plug-in builds without it, so no src/ code may rely on it.
            JUCE_MODAL_LOOPS_PERMITTED=1
            NOCTURNE_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
            NOCTURNE_TEST_OUTPUT_DIR="${CMAKE_CURRENT_BINARY_DIR}/gui-snapshots"
            # Preset folders under the build tree: no test can reach the real user folder (#55).
            NOCTURNE_PRESET_ROOT_OVERRIDE="${CMAKE_CURRENT_BINARY_DIR}/test-presets")
        if(APPLE) # bundles (and the AU) exist on macOS only
            # The factory presets in each built bundle (#60): test_factory_bundle.cpp gets the
            # bundles, '|'-separated; they are built first, so it always sees current ones.
            target_sources(nocturne_plugin_tests PRIVATE tests/integration/test_factory_bundle.cpp)
            target_compile_definitions(nocturne_plugin_tests PRIVATE
                NOCTURNE_BUNDLE_DIRS="$<TARGET_BUNDLE_DIR:Nocturne_VST3>|$<TARGET_BUNDLE_DIR:Nocturne_AU>|$<TARGET_BUNDLE_DIR:Nocturne_Standalone>")
            add_dependencies(nocturne_plugin_tests Nocturne_VST3 Nocturne_AU Nocturne_Standalone)
        endif()
        target_link_libraries(nocturne_plugin_tests PRIVATE
            nocturne_dsp NocturneFonts juce::juce_audio_utils Catch2::Catch2WithMain
            juce::juce_recommended_config_flags)
        catch_discover_tests(nocturne_plugin_tests)
        # The soak equivalence test over 24 seeds and the #250 variants: hidden
        # from the default run (about 15 s), run with the stress label.
        add_test(NAME stress.soak_equivalence_sweep COMMAND nocturne_plugin_tests "[soak-sweep]")
        set_tests_properties(stress.soak_equivalence_sweep PROPERTIES LABELS stress TIMEOUT 300)
    endif()
endif()
