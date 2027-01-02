cmake_minimum_required(VERSION 3.13)

project(BroTracker)

set(CMAKE_CXX_STANDARD 17)

option(
    BROTRACKER_BUILD_ARKOS_UI
    "Build BroTracker Terminal for ArkOS/Linux"
    OFF
)

option(BROTRACKER_BUILD_WINDOWS_TERMINAL "Build BroTracker Terminal for Windows" OFF)
option(BROTRACKER_WINDOWS_EMPTY_TITLE "Use an empty Windows Terminal window title" OFF)

if(BROTRACKER_BUILD_ARKOS_UI AND BROTRACKER_BUILD_WINDOWS_TERMINAL)
    message(FATAL_ERROR "Select one platform build for BroTrackerTerminal")
endif()
if(BROTRACKER_BUILD_WINDOWS_TERMINAL AND NOT WIN32)
    message(FATAL_ERROR "BroTracker Windows Terminal requires Windows")
endif()

# Shared temporary host protocol and controls; platform transport linked separately.
find_package(Threads REQUIRED)
add_library(BroTrackerBringUp STATIC src/ui/bringup_serial.cpp src/ui/bringup_controls.cpp src/ui/host_config.cpp src/ui/host_logging.cpp src/ui/sample_waveform.cpp src/ui/waveform_disk_cache.cpp src/ui/btt_candidate.cpp tools/btt/foundation.cpp)
target_sources(BroTrackerBringUp PRIVATE src/ui/btt_working_tune.cpp)
target_sources(BroTrackerBringUp PRIVATE src/ui/btt_bulk_transport.cpp)
target_sources(BroTrackerBringUp PRIVATE src/ui/mod_download.cpp)
target_sources(BroTrackerBringUp PRIVATE src/ui/btt_load_workflow.cpp)
target_sources(BroTrackerBringUp PRIVATE src/ui/binary_storage_host.cpp)
target_sources(BroTrackerBringUp PRIVATE src/ui/btt_save_workflow.cpp)

# Isolated, device-suitable native codec/pump. No production serial linkage.
add_library(BroTrackerBulk STATIC src/bulk/bulk.cpp src/bulk/binary_usb.cpp src/bulk/binary_btt.cpp)
target_include_directories(BroTrackerBulk PUBLIC src)
target_link_libraries(BroTrackerBringUp PUBLIC Threads::Threads BroTrackerBulk)
target_include_directories(BroTrackerBringUp PUBLIC src libraries/scheduler/src)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(BROTRACKER_SERIAL_TRANSPORT ui/arkos/serial_transport.cpp)
else()
    set(BROTRACKER_SERIAL_TRANSPORT src/ui/serial_unavailable.cpp)
endif()

# Platform-independent tracker core, shared by the UI executable and tests.
add_library(BroTrackerCore STATIC
    src/core/logger.cpp
    src/core/tune_loader.cpp
    src/core/note_formatter.cpp
    src/core/note_names.cpp
)

target_include_directories(BroTrackerCore PUBLIC src libraries/scheduler/src)

add_executable(BroTracker
    src/main.cpp
    src/runtime/runtime.cpp
    libraries/scheduler/src/scheduler.cpp
    libraries/scheduler/src/musical_timing.cpp
    libraries/scheduler/src/musical_tick_cursor.cpp
    libraries/scheduler/src/pattern_position.cpp
    src/runtime/storage.cpp
)

target_link_libraries(BroTracker PRIVATE BroTrackerCore)
target_include_directories(BroTracker PRIVATE src libraries/scheduler/src)

add_executable(BroTrackerUIPreview
    tools/ui_preview/main.cpp
    src/ui/font.cpp
    src/ui/text_renderer.cpp
    src/ui/pattern_screen.cpp
    src/renderer/framebuffer.cpp
)

target_link_libraries(BroTrackerUIPreview PRIVATE BroTrackerCore BroTrackerHostSvg BroTrackerBringUp)
target_include_directories(BroTrackerUIPreview PRIVATE src)

if(BROTRACKER_BUILD_ARKOS_UI OR BROTRACKER_BUILD_WINDOWS_TERMINAL)
    find_package(SDL2 CONFIG QUIET)

    if(TARGET SDL2::SDL2)
        set(BROTRACKER_SDL2_TARGET SDL2::SDL2)
        if(TARGET SDL2::SDL2main)
            set(BROTRACKER_SDL2_MAIN_TARGET SDL2::SDL2main)
        endif()
    elseif(TARGET SDL2::SDL2-static)
        set(BROTRACKER_SDL2_TARGET SDL2::SDL2-static)
        if(TARGET SDL2::SDL2main)
            set(BROTRACKER_SDL2_MAIN_TARGET SDL2::SDL2main)
        endif()
    else()
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
        set(BROTRACKER_SDL2_TARGET PkgConfig::SDL2)
    endif()

endif()

option(BROTRACKER_BUILD_FONT_PREVIEW "Build offline native-bitmap preview generator" OFF)
# Host artwork shared by terminal, static previews, and framebuffer tests.
add_library(BroTrackerHostSvg STATIC src/ui/svg_image.cpp)
target_include_directories(BroTrackerHostSvg PUBLIC src PRIVATE third_party/nanosvg)
if(BROTRACKER_BUILD_FONT_PREVIEW)
    add_executable(BroTrackerFontPreview tools/font_preview/main.cpp
        src/ui/font.cpp src/ui/text_renderer.cpp src/ui/pattern_screen.cpp src/renderer/framebuffer.cpp)
    target_link_libraries(BroTrackerFontPreview PRIVATE BroTrackerCore BroTrackerHostSvg)
    target_include_directories(BroTrackerFontPreview PRIVATE src ${CMAKE_CURRENT_SOURCE_DIR})
endif()

if(BROTRACKER_BUILD_ARKOS_UI)
    add_executable(BroTrackerTerminal
        ui/arkos/main.cpp
        ${BROTRACKER_SERIAL_TRANSPORT}
        ui/sdl/sdl_display_backend.cpp
        src/ui/font.cpp
        src/ui/text_renderer.cpp
        src/ui/pattern_screen.cpp
        src/renderer/framebuffer.cpp
    )

    target_link_libraries(BroTrackerTerminal PRIVATE
        BroTrackerCore BroTrackerBtxProtocol BroTrackerHostSvg
        ${BROTRACKER_SDL2_MAIN_TARGET}
        ${BROTRACKER_SDL2_TARGET}
    )

    target_include_directories(BroTrackerTerminal PRIVATE
        src
        ${CMAKE_CURRENT_SOURCE_DIR}
    )
endif()

if(BROTRACKER_BUILD_WINDOWS_TERMINAL)
    find_package(Threads REQUIRED)
    add_executable(BroTrackerTerminal WIN32
        ui/windows/main.cpp ui/windows/serial_transport.cpp ui/windows/audio_bridge.cpp ui/windows/window_placement.cpp
        ui/sdl/sdl_display_backend.cpp
        src/ui/font.cpp src/ui/text_renderer.cpp src/ui/pattern_screen.cpp
        src/renderer/framebuffer.cpp)
    target_compile_definitions(BroTrackerTerminal PRIVATE
        BROTRACKER_WINDOWS_EMPTY_TITLE=$<BOOL:${BROTRACKER_WINDOWS_EMPTY_TITLE}>)
    target_include_directories(BroTrackerTerminal PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(BroTrackerTerminal PRIVATE BroTrackerCore BroTrackerBtxProtocol BroTrackerHostSvg
        ${BROTRACKER_SDL2_MAIN_TARGET} ${BROTRACKER_SDL2_TARGET}
        setupapi advapi32 ole32 uuid avrt Threads::Threads)
endif()

enable_testing()
add_library(BroTrackerModImport STATIC tools/mod_import/mod.cpp)
target_include_directories(BroTrackerModImport PUBLIC tools/mod_import)
add_executable(BroTrackerModImportTests tests/test_mod_import.cpp)
target_link_libraries(BroTrackerModImportTests PRIVATE BroTrackerModImport)
add_test(NAME BroTrackerModImportTests COMMAND BroTrackerModImportTests)
target_sources(BroTrackerModImport PRIVATE tools/mod_import/convert.cpp tools/mod_import/workflow.cpp tools/mod_import/staging_client.cpp)
target_include_directories(BroTrackerModImport PRIVATE src libraries/scheduler/src)
target_link_libraries(BroTrackerModImport PUBLIC BroTrackerBringUp)
add_executable(BroTrackerModConvert tools/mod_import/main.cpp)
target_link_libraries(BroTrackerModConvert PRIVATE BroTrackerModImport)
if(WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(BroTrackerModDownload tools/mod_import/download_main.cpp)
    target_link_libraries(BroTrackerModDownload PRIVATE BroTrackerBringUp)
    if(WIN32)
        target_sources(BroTrackerModDownload PRIVATE ui/windows/serial_transport.cpp)
        target_link_libraries(BroTrackerModDownload PRIVATE setupapi)
    else()
        target_sources(BroTrackerModDownload PRIVATE ${BROTRACKER_SERIAL_TRANSPORT})
    endif()
endif()
add_executable(BroTrackerModConversionTests tests/test_mod_conversion.cpp)
target_link_libraries(BroTrackerModConversionTests PRIVATE BroTrackerModImport)
add_test(NAME BroTrackerModConversionTests COMMAND BroTrackerModConversionTests)
add_test(NAME BroTrackerModWorkflowTests
    COMMAND ${CMAKE_COMMAND}
        "-DCHECKS=$<TARGET_FILE:BroTrackerModConversionTests>"
        "-DCONVERTER=$<TARGET_FILE:BroTrackerModConvert>"
        "-DWORK_ROOT=${CMAKE_CURRENT_BINARY_DIR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_mod_workflow.cmake")
if(BROTRACKER_BUILD_WINDOWS_TERMINAL)
    add_executable(BroTrackerWindowsWindowPlacementTests tests/test_main.cpp tests/test_windows_window_placement.cpp ui/windows/window_placement.cpp)
    target_include_directories(BroTrackerWindowsWindowPlacementTests PRIVATE src tests ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(BroTrackerWindowsWindowPlacementTests PRIVATE BroTrackerBringUp ${BROTRACKER_SDL2_TARGET})
    add_test(NAME BroTrackerWindowsWindowPlacementTests COMMAND BroTrackerWindowsWindowPlacementTests)
endif()
add_executable(BroTrackerBulkTests tests/test_bulk.cpp)
target_include_directories(BroTrackerBulkTests PRIVATE tests)
target_link_libraries(BroTrackerBulkTests PRIVATE BroTrackerBulk)
add_test(NAME BroTrackerBulkTests COMMAND BroTrackerBulkTests)

add_executable(BroTrackerBinaryUsbTests tests/test_main.cpp tests/test_binary_usb.cpp)
target_link_libraries(BroTrackerBinaryUsbTests PRIVATE BroTrackerBulk)
add_test(NAME BroTrackerBinaryUsbTests COMMAND BroTrackerBinaryUsbTests)

add_executable(BroTrackerBinaryBttTests tests/test_main.cpp tests/test_binary_btt.cpp tools/btt/foundation.cpp
    libraries/scheduler/src/musical_timing.cpp
    libraries/scheduler/src/musical_tick_cursor.cpp
    libraries/scheduler/src/pattern_position.cpp)
target_include_directories(BroTrackerBinaryBttTests PRIVATE tools/btt)
target_link_libraries(BroTrackerBinaryBttTests PRIVATE BroTrackerBinaryPattern BroTrackerModImport)
add_test(NAME BroTrackerBinaryBttTests COMMAND BroTrackerBinaryBttTests)

add_library(BroTrackerBinaryPattern STATIC src/bringup/binary_pattern.cpp src/bringup/binary_session.cpp src/bringup/binary_storage.cpp src/bringup/binary_instrument.cpp src/bringup/binary_transport.cpp)
target_link_libraries(BroTrackerBinaryUsbTests PRIVATE BroTrackerBinaryPattern)
target_link_libraries(BroTrackerBinaryPattern PUBLIC BroTrackerBulk BroTrackerCore)
target_link_libraries(BroTrackerBringUp PRIVATE BroTrackerBinaryPattern)

if(TARGET BroTrackerTerminal)
    # Keep the older test fixture transport out of the shipped terminal.
    get_target_property(BROTRACKER_BTX_HOST_SOURCES BroTrackerBringUp SOURCES)
    get_target_property(BROTRACKER_BTX_CODEC_SOURCES BroTrackerBulk SOURCES)
    get_target_property(BROTRACKER_BTX_APPLICATION_SOURCES BroTrackerBinaryPattern SOURCES)
    add_library(BroTrackerBtxProtocol STATIC ${BROTRACKER_BTX_HOST_SOURCES}
        ${BROTRACKER_BTX_CODEC_SOURCES} ${BROTRACKER_BTX_APPLICATION_SOURCES})
    target_include_directories(BroTrackerBtxProtocol PUBLIC src libraries/scheduler/src)
    target_compile_definitions(BroTrackerBtxProtocol PUBLIC BROTRACKER_BTX_BINARY_ONLY)
    target_link_libraries(BroTrackerBtxProtocol PUBLIC Threads::Threads)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND NOT MSVC)
        target_compile_options(BroTrackerBtxProtocol PRIVATE -ffunction-sections -fdata-sections)
        target_link_options(BroTrackerTerminal PRIVATE -Wl,--gc-sections)
    endif()
endif()
get_target_property(BROTRACKER_BINARY_PATTERN_SOURCES BroTrackerBinaryPattern SOURCES)
add_executable(BroTrackerBinaryPatternTests tests/test_main.cpp tests/test_binary_pattern.cpp
    tests/test_fixed_pattern_storage.cpp
    ${BROTRACKER_BINARY_PATTERN_SOURCES} tools/btt/foundation.cpp
    tools/btt/stopped_load.cpp tools/btt/sd_session.cpp tools/btt/export.cpp
    tools/btt/fs_save.cpp tools/btt/resource_admission.cpp tools/btt/sd_source_service.cpp
    libraries/sd_access/src/sd_access.cpp
    libraries/scheduler/src/musical_timing.cpp
    libraries/scheduler/src/musical_tick_cursor.cpp
    libraries/scheduler/src/pattern_position.cpp)
target_include_directories(BroTrackerBinaryPatternTests PRIVATE . tests/stubs/btt_device tests/stubs/sd
    tools/btt libraries/sd_access/src libraries/scheduler/src)
target_compile_definitions(BroTrackerBinaryPatternTests PRIVATE BROTRACKER_FIXED_PATTERN_PLAYBACK
    BROTRACKER_PATTERN_VARIABLE_RATE BTT_RAM_SESSION BTT_BACKING_DIRECTORY="/BroTracker")
target_link_libraries(BroTrackerBinaryPatternTests PRIVATE BroTrackerBulk BroTrackerCore)
add_test(NAME BroTrackerBinaryPatternTests COMMAND BroTrackerBinaryPatternTests)
add_executable(BroTrackerFixedPatternPlaybackTests
    tests/test_main.cpp tests/test_fixed_pattern_playback.cpp
    libraries/scheduler/src/musical_timing.cpp
    libraries/scheduler/src/musical_tick_cursor.cpp)
target_compile_definitions(BroTrackerFixedPatternPlaybackTests PRIVATE BROTRACKER_FIXED_PATTERN_PLAYBACK)
target_link_libraries(BroTrackerFixedPatternPlaybackTests PRIVATE BroTrackerCore)
add_test(NAME BroTrackerFixedPatternPlaybackTests COMMAND BroTrackerFixedPatternPlaybackTests)
set(BROTRACKER_BTT_TEST_ARTIFACT_ROOT "${CMAKE_CURRENT_BINARY_DIR}/artifacts" CACHE PATH
    "Output root for BTT fixture/measurement tests (defaults inside this binary directory)")
add_executable(BroTrackerBttWorkingTuneTests tests/test_btt_working_tune.cpp)
target_include_directories(BroTrackerBttWorkingTuneTests PRIVATE tests)
target_link_libraries(BroTrackerBttWorkingTuneTests PRIVATE BroTrackerBringUp)
add_test(NAME BroTrackerBttWorkingTuneTests COMMAND BroTrackerBttWorkingTuneTests
    ${BROTRACKER_BTT_TEST_ARTIFACT_ROOT}/btx-working-tune)
add_executable(BroTrackerBttDeviceFixtureTests tests/test_main.cpp tests/test_btt_device_fixture.cpp tools/btt/foundation.cpp)
target_include_directories(BroTrackerBttDeviceFixtureTests PRIVATE tests tools/btt src)
add_test(NAME BroTrackerBttDeviceFixtureTests COMMAND BroTrackerBttDeviceFixtureTests)
add_executable(BroTrackerBttResourceTests tests/test_btt_resource_admission.cpp tools/btt/resource_admission.cpp tools/btt/foundation.cpp)
target_include_directories(BroTrackerBttResourceTests PRIVATE tests tools/btt src)
add_test(NAME BroTrackerBttResourceTests COMMAND BroTrackerBttResourceTests
    ${BROTRACKER_BTT_TEST_ARTIFACT_ROOT}/btt-resource-admission)
add_executable(BroTrackerBttBackingTests tests/test_btt_backing.cpp tools/btt/foundation.cpp)
target_include_directories(BroTrackerBttBackingTests PRIVATE tests tools/btt src)
add_test(NAME BroTrackerBttBackingTests COMMAND BroTrackerBttBackingTests
    ${BROTRACKER_BTT_TEST_ARTIFACT_ROOT}/btt-backing-prototype)
add_executable(BroTrackerBttFoundationTests tests/test_btt_foundation.cpp tests/test_btt_migration.cpp tools/btt/foundation.cpp)
target_include_directories(BroTrackerBttFoundationTests PRIVATE tests tools/btt)
add_test(NAME BroTrackerBttFoundationTests COMMAND BroTrackerBttFoundationTests
    ${BROTRACKER_BTT_TEST_ARTIFACT_ROOT}/btt-foundation)
add_executable(BroTrackerBttPatternLayoutTests tests/test_btt_pattern_layout.cpp)
target_include_directories(BroTrackerBttPatternLayoutTests PRIVATE tests src libraries/scheduler/src)
add_test(NAME BroTrackerBttPatternLayoutTests COMMAND BroTrackerBttPatternLayoutTests
    ${BROTRACKER_BTT_TEST_ARTIFACT_ROOT}/btt-pattern-layout)
# Exercise exactly the compile-time player/control selection used by the opt-in
# firmware, without Arduino/SD or building/uploading a board image.
add_executable(BroTrackerVariableRateBringUpTests
    tests/test_main.cpp
    tests/test_variable_rate_bringup_control.cpp
    tests/test_variable_rate_bringup_protocol.cpp
    tests/test_variable_rate_bringup_gains.cpp
    libraries/scheduler/src/musical_timing.cpp
    libraries/scheduler/src/musical_tick_cursor.cpp
    libraries/scheduler/src/pattern_position.cpp)
target_compile_definitions(BroTrackerVariableRateBringUpTests PRIVATE BROTRACKER_PATTERN_VARIABLE_RATE)
target_include_directories(BroTrackerVariableRateBringUpTests PRIVATE src tests libraries/scheduler/src)
add_test(NAME BroTrackerVariableRateBringUpTests COMMAND BroTrackerVariableRateBringUpTests)

add_executable(BroTrackerHostClockInputTests tests/test_host_clock_input.cpp tests/test_wall_clock.cpp
    libraries/scheduler/src/scheduler.cpp)
target_include_directories(BroTrackerHostClockInputTests PRIVATE src libraries/scheduler/src libraries/teensy_diagnostics/src)
add_test(NAME BroTrackerHostClockInputTests COMMAND BroTrackerHostClockInputTests)
add_executable(BroTrackerBringUpControlsTests tests/test_bringup_controls.cpp)
target_link_libraries(BroTrackerBringUpControlsTests PRIVATE BroTrackerBringUp)
add_test(NAME BroTrackerBringUpControlsTests COMMAND BroTrackerBringUpControlsTests)
if(BROTRACKER_BUILD_WINDOWS_TERMINAL)
    add_executable(BroTrackerWindowsAudioTests tests/test_windows_audio_buffer.cpp)
    target_include_directories(BroTrackerWindowsAudioTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME BroTrackerWindowsAudioTests COMMAND BroTrackerWindowsAudioTests)
    add_executable(BroTrackerWindowsInputTests tests/test_windows_input.cpp)
    target_include_directories(BroTrackerWindowsInputTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(BroTrackerWindowsInputTests PRIVATE BroTrackerBringUp ${BROTRACKER_SDL2_TARGET})
    add_test(NAME BroTrackerWindowsInputTests COMMAND BroTrackerWindowsInputTests)
endif()

if(BROTRACKER_SDL2_TARGET)
    add_executable(BroTrackerDevInputTraceTests tests/test_main.cpp tests/test_dev_input_trace.cpp src/ui/serial_unavailable.cpp)
    target_include_directories(BroTrackerDevInputTraceTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} tests)
    target_link_libraries(BroTrackerDevInputTraceTests PRIVATE BroTrackerBringUp ${BROTRACKER_SDL2_TARGET})
    target_compile_definitions(BroTrackerDevInputTraceTests PRIVATE SDL_MAIN_HANDLED)
    add_test(NAME BroTrackerDevInputTraceTests COMMAND BroTrackerDevInputTraceTests)
    add_executable(BroTrackerArkOSInputTests tests/test_main.cpp tests/test_arkos_input.cpp)
    target_include_directories(BroTrackerArkOSInputTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} tests)
    target_link_libraries(BroTrackerArkOSInputTests PRIVATE BroTrackerBringUp ${BROTRACKER_SDL2_TARGET})
    target_compile_definitions(BroTrackerArkOSInputTests PRIVATE SDL_MAIN_HANDLED)
    add_test(NAME BroTrackerArkOSInputTests COMMAND BroTrackerArkOSInputTests)
endif()

add_executable(BroTrackerTests
    tests/test_main.cpp
    tests/test_note_formatter.cpp
    tests/test_tune_loader.cpp
    tests/test_scheduler.cpp
    tests/test_pattern_lengths.cpp
    tests/test_row_events.cpp
    tests/test_channel_state.cpp
    tests/test_wav_buffer_loader.cpp
    tests/test_sample_waveform.cpp
    tests/test_ram_sample_voice.cpp
    tests/test_live_tempo.cpp
    tests/test_sine_synth.cpp
    tests/test_channel_mute.cpp
    tests/test_midi_foundation.cpp
    tests/test_midi_note_delay.cpp
    tests/test_midi_usb_core.cpp
    tests/test_midi_status_exchange.cpp
    tests/test_streamed_sample_voice.cpp
    tests/test_variable_rate_sample_voice.cpp
    tests/test_variable_rate_voice_block_renderer.cpp
    tests/test_note_playback_step.cpp
    tests/test_ram_voice_block_renderer.cpp
    tests/test_pcm16_mixer.cpp
    tests/test_pcm16_gain_mixer.cpp
    tests/test_native_rate_sample_commands.cpp
    tests/test_variable_rate_sample_commands.cpp
    tests/test_native_rate_pattern_player.cpp
    tests/test_variable_rate_pattern_player.cpp
    tests/test_pattern_bringup_control.cpp
    tests/test_master_volume.cpp
    tests/test_pattern_gains.cpp
    tests/test_host_channel_gains.cpp
    tests/test_diagnostic_channel_gains.cpp
    tests/test_pattern_telemetry.cpp
    tests/test_pattern_snapshot.cpp
    tests/test_pattern_publication.cpp
    tests/test_host_pattern_publication.cpp
    tests/test_host_pattern_preview.cpp
    tests/test_sparse_preview.cpp
    tests/test_local_pattern_editor.cpp
    tests/test_pattern_view.cpp
    tests/test_instrument_availability.cpp
    tests/test_pattern_beat_colors.cpp
    tests/test_host_logging.cpp
    tests/test_serial_open.cpp
    tests/test_host_config.cpp
    src/ui/font.cpp
    src/ui/text_renderer.cpp
    src/ui/pattern_screen.cpp
    src/renderer/framebuffer.cpp
    libraries/scheduler/src/scheduler.cpp
    libraries/scheduler/src/musical_timing.cpp
    libraries/scheduler/src/musical_tick_cursor.cpp
    libraries/scheduler/src/pattern_position.cpp
)

target_link_libraries(BroTrackerTests PRIVATE BroTrackerCore BroTrackerBringUp BroTrackerHostSvg)
target_include_directories(BroTrackerTests PRIVATE src tests libraries/scheduler/src)

add_test(
    NAME BroTrackerTests
    COMMAND BroTrackerTests
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
)

# Exercise the real nonblocking Linux transport using a pseudo-terminal.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(BroTrackerBringUpSerialTests
        tests/test_bringup_serial.cpp
        ${BROTRACKER_SERIAL_TRANSPORT}
    )
    target_include_directories(BroTrackerBringUpSerialTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(BroTrackerBringUpSerialTests PRIVATE BroTrackerBringUp)
    add_test(NAME BroTrackerBringUpSerialTests COMMAND BroTrackerBringUpSerialTests)
    set_tests_properties(BroTrackerBringUpSerialTests PROPERTIES TIMEOUT 20)
endif()

# Standalone bring-up experiment; no ALSA dependency in the UI/default build.
option(BROTRACKER_BUILD_ALSA_BRIDGE "Build the temporary Linux ALSA live bridge" OFF)
if(BROTRACKER_BUILD_ALSA_BRIDGE)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "The ALSA bridge requires Linux")
    endif()
    find_package(ALSA REQUIRED)
    find_package(Threads REQUIRED)
    add_executable(BroTrackerAlsaBridge tools/alsa_bridge/main.cpp)
    target_include_directories(BroTrackerAlsaBridge PRIVATE ${ALSA_INCLUDE_DIRS})
    target_link_libraries(BroTrackerAlsaBridge PRIVATE ${ALSA_LIBRARIES} Threads::Threads)
    target_compile_options(BroTrackerAlsaBridge PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME BroTrackerAlsaBridgeChecks
        COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tools/alsa_bridge/check.sh
            $<TARGET_FILE:BroTrackerAlsaBridge>)
    set_tests_properties(BroTrackerAlsaBridgeChecks PROPERTIES TIMEOUT 30)
    add_executable(BroTrackerListeningTests tools/alsa_bridge/listening_test.cpp)
    target_link_libraries(BroTrackerListeningTests PRIVATE Threads::Threads)
    add_test(NAME BroTrackerListeningTests COMMAND BroTrackerListeningTests ${CMAKE_CURRENT_BINARY_DIR}/listening-tests)
    set_tests_properties(BroTrackerListeningTests PROPERTIES TIMEOUT 45)
    add_executable(BroTrackerRecordingTests tools/alsa_bridge/recording_test.cpp)
    target_link_libraries(BroTrackerRecordingTests PRIVATE Threads::Threads)
    add_test(NAME BroTrackerRecordingTests COMMAND BroTrackerRecordingTests)
    add_executable(BroTrackerAlsaDiscoveryTests tools/alsa_bridge/discovery_test.cpp)
    add_test(NAME BroTrackerAlsaDiscoveryTests COMMAND BroTrackerAlsaDiscoveryTests)
    add_executable(BroTrackerClickDiagnosticsTests tools/alsa_bridge/click_diagnostics_test.cpp)
    add_executable(BroTrackerReadIntegrityTests tools/alsa_bridge/read_integrity_test.cpp)
    add_executable(BroTrackerCaptureHoldbackTests tools/alsa_bridge/capture_holdback_test.cpp)
    add_test(NAME BroTrackerCaptureHoldbackTests COMMAND BroTrackerCaptureHoldbackTests)
    target_link_libraries(BroTrackerReadIntegrityTests PRIVATE Threads::Threads)
    add_test(NAME BroTrackerReadIntegrityTests COMMAND BroTrackerReadIntegrityTests ${CMAKE_CURRENT_BINARY_DIR})
    target_link_libraries(BroTrackerClickDiagnosticsTests PRIVATE Threads::Threads)
    add_test(NAME BroTrackerClickDiagnosticsTests
        COMMAND BroTrackerClickDiagnosticsTests ${CMAKE_CURRENT_BINARY_DIR})
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    add_test(NAME BroTrackerReadIntegrityAnalysisTests COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tools/alsa_bridge/test_read_integrity.py)
    set_tests_properties(BroTrackerReadIntegrityAnalysisTests PROPERTIES ENVIRONMENT "BROTRACKER_TEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/synthetic-read-integrity-tests" TIMEOUT 30)
    add_test(NAME BroTrackerClickAnalysisTests
        COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tools/alsa_bridge/test_analyze_clicks.py)
    set_tests_properties(BroTrackerClickAnalysisTests PROPERTIES
        ENVIRONMENT "BROTRACKER_TEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/synthetic-click-tests")
    add_test(NAME BroTrackerOfflineRunnerTests
        COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tools/alsa_bridge/test_offline_runner.py)
    set_tests_properties(BroTrackerOfflineRunnerTests PROPERTIES
        TIMEOUT 30 ENVIRONMENT "BROTRACKER_TEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/synthetic-offline-tests")
    add_test(NAME BroTrackerUsbmonTests
        COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tools/alsa_bridge/test_usbmon.py)
    set_tests_properties(BroTrackerUsbmonTests PROPERTIES
        TIMEOUT 30 ENVIRONMENT "BROTRACKER_TEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/synthetic-usbmon-tests")
    add_executable(BroTrackerOfflineModeTests tools/alsa_bridge/offline_mode_test.cpp)
    target_include_directories(BroTrackerOfflineModeTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/libraries/scheduler/src)
    add_test(NAME BroTrackerOfflineModeTests COMMAND BroTrackerOfflineModeTests ${CMAKE_CURRENT_BINARY_DIR}/synthetic-offline-mode)
    if(BROTRACKER_BUILD_ARKOS_UI)
        add_executable(BroTrackerDiagnosticStatusTests tools/alsa_bridge/diagnostic_status_test.cpp
            ui/sdl/sdl_display_backend.cpp src/ui/font.cpp src/ui/text_renderer.cpp src/renderer/framebuffer.cpp)
        target_include_directories(BroTrackerDiagnosticStatusTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} src)
        target_link_libraries(BroTrackerDiagnosticStatusTests PRIVATE ${BROTRACKER_SDL2_TARGET} pthread)
        target_compile_options(BroTrackerDiagnosticStatusTests PRIVATE -UNDEBUG)
        add_test(NAME BroTrackerDiagnosticStatusTests COMMAND BroTrackerDiagnosticStatusTests ${CMAKE_CURRENT_BINARY_DIR}/synthetic-status.txt)
        set_tests_properties(BroTrackerDiagnosticStatusTests PROPERTIES WORKING_DIRECTORY ${CMAKE_SOURCE_DIR} TIMEOUT 10)
        add_test(NAME BroTrackerOfflineBTXChecks
            COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tools/alsa_bridge/check_offline_btx.py
                $<TARGET_FILE:BroTrackerTerminal> ${CMAKE_CURRENT_BINARY_DIR}/synthetic-offline-btx)
        set_tests_properties(BroTrackerOfflineBTXChecks PROPERTIES TIMEOUT 30)
    endif()
endif()

# Isolated fake SD headers: compile the actual SdReader guard and firmware adapter,
# without exposing the fake Arduino/SD API to other production/host targets.
add_executable(BroTrackerSdWavTests tests/test_main.cpp tests/test_sd_wav_buffer_loader.cpp
    tests/test_pattern_storage.cpp
    tests/test_sd_sample_streaming.cpp
    libraries/scheduler/src/musical_timing.cpp
    libraries/scheduler/src/musical_tick_cursor.cpp
    libraries/scheduler/src/pattern_position.cpp
    libraries/sd_access/src/sd_access.cpp)
target_include_directories(BroTrackerSdWavTests PRIVATE tests/stubs/sd src tests
    libraries/sd_access/src libraries/scheduler/src ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME BroTrackerSdWavTests COMMAND BroTrackerSdWavTests)
target_link_libraries(BroTrackerSdWavTests PRIVATE BroTrackerBringUp BroTrackerBinaryPattern)

# Developer-only BTT bridge against the real producer and singleton path pool.
add_executable(BroTrackerBttSdSourceTests tests/test_btt_sd_source.cpp
    tools/btt/sd_source_service.cpp tools/btt/resource_admission.cpp tools/btt/foundation.cpp
    libraries/sd_access/src/sd_access.cpp)
target_include_directories(BroTrackerBttSdSourceTests PRIVATE tests/stubs/sd src tests tools/btt
    libraries/sd_access/src libraries/scheduler/src ${CMAKE_CURRENT_SOURCE_DIR})
add_test(NAME BroTrackerBttSdSourceTests COMMAND BroTrackerBttSdSourceTests
    ${BROTRACKER_BTT_TEST_ARTIFACT_ROOT}/btt-source-adapter/adapter-allocations.csv)

add_executable(BroTrackerBttDeviceFlowTests tests/test_btt_device_flow.cpp
    tools/btt/foundation.cpp tools/btt/resource_admission.cpp tools/btt/sd_source_service.cpp
    libraries/sd_access/src/sd_access.cpp)
target_include_directories(BroTrackerBttDeviceFlowTests PRIVATE tests/stubs/btt_device tests/stubs/sd
    src tests tools/btt libraries/sd_access/src libraries/scheduler/src ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(BroTrackerBttDeviceFlowTests PRIVATE BROTRACKER_BTT_DEVICE_DIAGNOSTIC
    BROTRACKER_BTT_DIAGNOSTIC_HOST_TEST BTT_DIAG_GIT_HEAD="host-simulation" BTT_DIAG_SOURCE_SHA="host-simulation"
    BTT_BACKING_DIRECTORY="/BroTracker/.btt-prototype/iofix-host")
foreach(scenario success collision write_failure quarantine rewrite_failure backing_quarantine)
    add_test(NAME BroTrackerBttDeviceFlow_${scenario} COMMAND BroTrackerBttDeviceFlowTests ${scenario})
endforeach()

add_executable(BroTrackerBttFsBackendTests tests/test_main.cpp tests/test_btt_fs_backend.cpp
    libraries/sd_access/src/sd_access.cpp)
target_include_directories(BroTrackerBttFsBackendTests PRIVATE tests/stubs/btt_device tests/stubs/sd
    tests tools/btt src libraries/sd_access/src)
add_test(NAME BroTrackerBttFsBackendTests COMMAND BroTrackerBttFsBackendTests)

add_executable(BroTrackerBttFsSaveTests tests/test_main.cpp tests/test_btt_fs_save.cpp
    tools/btt/fs_save.cpp tools/btt/foundation.cpp libraries/sd_access/src/sd_access.cpp)
target_include_directories(BroTrackerBttFsSaveTests PRIVATE tests/stubs/btt_device tests/stubs/sd
    tests tools/btt src libraries/sd_access/src)
add_test(NAME BroTrackerBttFsSaveTests COMMAND BroTrackerBttFsSaveTests)
  add_executable(BroTrackerNamedSaveRecordTests tests/test_main.cpp tests/test_named_save_record.cpp tools/btt/named_save_record.cpp)
  target_include_directories(BroTrackerNamedSaveRecordTests PRIVATE tests tools/btt src libraries/scheduler/src)
  add_test(NAME BroTrackerNamedSaveRecordTests COMMAND BroTrackerNamedSaveRecordTests)
  add_executable(BroTrackerNamedSaveRecordStorageTests tests/test_main.cpp tests/test_named_save_record_storage.cpp
      tools/btt/named_save_record_storage.cpp tools/btt/named_save_record.cpp libraries/sd_access/src/sd_access.cpp)
  target_include_directories(BroTrackerNamedSaveRecordStorageTests PRIVATE tests/stubs/btt_device tests/stubs/sd
      tests tools/btt src libraries/sd_access/src libraries/scheduler/src)
  add_test(NAME BroTrackerNamedSaveRecordStorageTests COMMAND BroTrackerNamedSaveRecordStorageTests)

add_executable(BroTrackerStartupStorageTests tests/test_main.cpp tests/test_startup_storage.cpp
    libraries/scheduler/src/musical_tick_cursor.cpp libraries/scheduler/src/musical_timing.cpp
    libraries/scheduler/src/pattern_position.cpp
    src/ui/serial_unavailable.cpp)
target_link_libraries(BroTrackerStartupStorageTests PRIVATE BroTrackerBringUp BroTrackerCore)
target_include_directories(BroTrackerStartupStorageTests PRIVATE tests)
if(BROTRACKER_SDL2_TARGET)
    target_link_libraries(BroTrackerStartupStorageTests PRIVATE ${BROTRACKER_SDL2_TARGET})
    target_include_directories(BroTrackerStartupStorageTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(BroTrackerStartupStorageTests PRIVATE SDL_MAIN_HANDLED BROTRACKER_TEST_HOST_INPUT_ROUTING)
endif()
add_test(NAME BroTrackerStartupStorageTests COMMAND BroTrackerStartupStorageTests)

# Actual production graph/lifecycle with isolated fake PJRC objects and bus.
add_executable(BroTrackerProductionAudioTests tests/test_main.cpp tests/test_production_audio_output.cpp
    firmware/teensy/BroTracker/production_audio_output.cpp)
target_compile_definitions(BroTrackerProductionAudioTests PRIVATE BROTRACKER_PATTERN_VARIABLE_RATE)
target_include_directories(BroTrackerProductionAudioTests PRIVATE tests/stubs/production_audio tests ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(BroTrackerProductionAudioTests PRIVATE AUDIO_INTERFACE)
add_test(NAME BroTrackerProductionAudioTests COMMAND BroTrackerProductionAudioTests)

add_executable(BroTrackerDeviceFactsTests tests/test_main.cpp tests/test_device_facts.cpp
    tests/test_production_audio_output.cpp firmware/teensy/BroTracker/production_audio_output.cpp)
target_include_directories(BroTrackerDeviceFactsTests PRIVATE tests/stubs/production_audio tests src libraries/scheduler/src ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(BroTrackerDeviceFactsTests PRIVATE AUDIO_INTERFACE)
add_test(NAME BroTrackerDeviceFactsTests COMMAND BroTrackerDeviceFactsTests)

add_executable(BroTrackerMidiDelaySetupTests tests/test_main.cpp tests/test_midi_delay_setup.cpp
    tests/test_production_audio_output.cpp firmware/teensy/BroTracker/production_audio_output.cpp)
target_include_directories(BroTrackerMidiDelaySetupTests PRIVATE tests/stubs/production_audio tests src ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(BroTrackerMidiDelaySetupTests PRIVATE AUDIO_INTERFACE)
target_link_libraries(BroTrackerMidiDelaySetupTests PRIVATE BroTrackerBringUp)
add_test(NAME BroTrackerMidiDelaySetupTests COMMAND BroTrackerMidiDelaySetupTests)

# Focused default/opt-in production mix and output-graph checks; no hardware.
foreach(mode Default SynthLeft)
    add_executable(BroTrackerDiagnosticStereo${mode}Tests tests/test_main.cpp
        tests/test_diagnostic_synth_routing.cpp firmware/teensy/BroTracker/production_audio_output.cpp
        libraries/scheduler/src/musical_timing.cpp libraries/scheduler/src/musical_tick_cursor.cpp
        libraries/scheduler/src/pattern_position.cpp)
    target_include_directories(BroTrackerDiagnosticStereo${mode}Tests PRIVATE
        tests/stubs/production_audio tests src libraries/scheduler/src ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(BroTrackerDiagnosticStereo${mode}Tests PRIVATE AUDIO_INTERFACE BROTRACKER_PATTERN_VARIABLE_RATE)
    if(mode STREQUAL "SynthLeft")
        target_compile_definitions(BroTrackerDiagnosticStereo${mode}Tests PRIVATE BROTRACKER_DIAGNOSTIC_SYNTH_LEFT)
    endif()
    add_test(NAME BroTrackerDiagnosticStereo${mode}Tests COMMAND BroTrackerDiagnosticStereo${mode}Tests)
endforeach()


# Shared Sample Browser layout + real firmware metadata adapter, on isolated fake SD.
if(BROTRACKER_BUILD_ARKOS_UI OR BROTRACKER_BUILD_WINDOWS_TERMINAL OR BROTRACKER_BUILD_FONT_PREVIEW)
    add_executable(BroTrackerSampleBrowserTests tests/test_main.cpp tests/test_sample_browser.cpp tests/test_text_entry.cpp
        src/ui/pattern_screen.cpp src/ui/font.cpp src/ui/text_renderer.cpp src/renderer/framebuffer.cpp
        libraries/sd_access/src/sd_access.cpp)
    target_link_libraries(BroTrackerSampleBrowserTests PRIVATE BroTrackerCore BroTrackerHostSvg BroTrackerBringUp)
    target_include_directories(BroTrackerSampleBrowserTests PRIVATE tests/stubs/sd tests src
        libraries/sd_access/src libraries/scheduler/src ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(BroTrackerSampleBrowserTests PRIVATE BROTRACKER_BROWSER_SCREENSHOTS="${CMAKE_CURRENT_SOURCE_DIR}/_backyard/sample-browser-screenshots")
    add_test(NAME BroTrackerSampleBrowserTests COMMAND BroTrackerSampleBrowserTests)
    set_tests_properties(BroTrackerSampleBrowserTests PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
endif()

# Foreground Teensy TX byte ring and slow-reader/backpressure invariants.
add_executable(BroTrackerBttStoppedLoadTests tests/test_main.cpp tests/test_btt_stopped_load.cpp
    tools/btt/stopped_load.cpp tools/btt/sd_session.cpp tools/btt/export.cpp tools/btt/fs_save.cpp tools/btt/foundation.cpp tools/btt/resource_admission.cpp tools/btt/sd_source_service.cpp
    libraries/sd_access/src/sd_access.cpp libraries/scheduler/src/musical_timing.cpp
    libraries/scheduler/src/musical_tick_cursor.cpp libraries/scheduler/src/pattern_position.cpp)
target_include_directories(BroTrackerBttStoppedLoadTests PRIVATE tests/stubs/btt_device tests/stubs/sd
    src tests tools/btt libraries/sd_access/src libraries/scheduler/src ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(BroTrackerBttStoppedLoadTests PRIVATE BROTRACKER_PATTERN_VARIABLE_RATE
    BTT_BACKING_DIRECTORY="/BroTracker/.btt-load")
target_sources(BroTrackerBttStoppedLoadTests PRIVATE src/ui/serial_unavailable.cpp)
target_link_libraries(BroTrackerBttStoppedLoadTests PRIVATE BroTrackerBringUp BroTrackerCore BroTrackerBinaryPattern)
if(BROTRACKER_SDL2_TARGET)
    target_link_libraries(BroTrackerBttStoppedLoadTests PRIVATE ${BROTRACKER_SDL2_TARGET})
    target_compile_definitions(BroTrackerBttStoppedLoadTests PRIVATE SDL_MAIN_HANDLED BROTRACKER_TEST_HOST_INPUT_ROUTING)
endif()
add_test(NAME BroTrackerBttStoppedLoadTests COMMAND BroTrackerBttStoppedLoadTests)

# Focused production work-pair profile; keep the historical private-directory
# suite intact instead of reinterpreting its sweep expectations as root cleanup.
get_target_property(btt_work_sources BroTrackerBttStoppedLoadTests SOURCES)
list(REMOVE_ITEM btt_work_sources tests/test_main.cpp)
get_target_property(btt_work_includes BroTrackerBttStoppedLoadTests INCLUDE_DIRECTORIES)
add_executable(BroTrackerBttWorkFilesTests tests/test_btt_work_files_main.cpp ${btt_work_sources})
target_include_directories(BroTrackerBttWorkFilesTests PRIVATE ${btt_work_includes})
target_compile_definitions(BroTrackerBttWorkFilesTests PRIVATE BROTRACKER_PATTERN_VARIABLE_RATE
    BTT_BACKING_DIRECTORY="/BroTracker" BTT_WORKING_FILES)
target_link_libraries(BroTrackerBttWorkFilesTests PRIVATE BroTrackerBringUp BroTrackerCore BroTrackerBulk)
if(BROTRACKER_SDL2_TARGET)
    target_link_libraries(BroTrackerBttWorkFilesTests PRIVATE ${BROTRACKER_SDL2_TARGET})
    target_compile_definitions(BroTrackerBttWorkFilesTests PRIVATE SDL_MAIN_HANDLED BROTRACKER_TEST_HOST_INPUT_ROUTING)
endif()
add_test(NAME BroTrackerBttWorkFilesTests COMMAND BroTrackerBttWorkFilesTests)

# Approved RAM-authority/direct-session production profile.
add_executable(BroTrackerBttSessionRamTests tests/test_btt_session_main.cpp ${btt_work_sources})
target_include_directories(BroTrackerBttSessionRamTests PRIVATE ${btt_work_includes})
target_compile_definitions(BroTrackerBttSessionRamTests PRIVATE BROTRACKER_PATTERN_VARIABLE_RATE
    BTT_BACKING_DIRECTORY="/BroTracker" BTT_RAM_SESSION)
target_link_libraries(BroTrackerBttSessionRamTests PRIVATE BroTrackerBringUp BroTrackerCore BroTrackerBinaryPattern)
if(BROTRACKER_SDL2_TARGET)
    target_link_libraries(BroTrackerBttSessionRamTests PRIVATE ${BROTRACKER_SDL2_TARGET})
    target_compile_definitions(BroTrackerBttSessionRamTests PRIVATE SDL_MAIN_HANDLED BROTRACKER_TEST_HOST_INPUT_ROUTING)
endif()
add_test(NAME BroTrackerBttSessionRamTests COMMAND BroTrackerBttSessionRamTests)

if(TARGET BroTrackerBtxProtocol)
    add_executable(BroTrackerBtxProductionTests tests/test_btt_session_main.cpp
        tests/test_binary_pattern.cpp ${btt_work_sources})
    target_include_directories(BroTrackerBtxProductionTests PRIVATE ${btt_work_includes})
    target_compile_definitions(BroTrackerBtxProductionTests PRIVATE BROTRACKER_PATTERN_VARIABLE_RATE
        BTT_BACKING_DIRECTORY="/BroTracker" BTT_RAM_SESSION)
    target_link_libraries(BroTrackerBtxProductionTests PRIVATE BroTrackerBtxProtocol BroTrackerCore)
    add_test(NAME BroTrackerBtxProductionTests COMMAND BroTrackerBtxProductionTests)
endif()

add_executable(BroTrackerBttSerialPolicyTests tests/test_main.cpp tests/test_btt_serial_policy.cpp
    src/ui/serial_unavailable.cpp libraries/scheduler/src/musical_timing.cpp
    libraries/scheduler/src/musical_tick_cursor.cpp libraries/scheduler/src/pattern_position.cpp)
target_link_libraries(BroTrackerBttSerialPolicyTests PRIVATE BroTrackerBringUp BroTrackerCore)
target_compile_definitions(BroTrackerBttSerialPolicyTests PRIVATE BROTRACKER_PATTERN_VARIABLE_RATE)
add_test(NAME BroTrackerBttSerialPolicyTests COMMAND BroTrackerBttSerialPolicyTests)

add_executable(BroTrackerSerialTxQueueTests tests/test_main.cpp tests/test_serial_tx_queue.cpp)
target_include_directories(BroTrackerSerialTxQueueTests PRIVATE tests src)
add_test(NAME BroTrackerSerialTxQueueTests COMMAND BroTrackerSerialTxQueueTests)

# Explicit developer-only generated-data CDC client; no storage or UI routing.
option(BROTRACKER_BUILD_BULK_USB_DIAGNOSTIC "Build isolated CDC bulk diagnostic" OFF)
if(BROTRACKER_BUILD_BULK_USB_DIAGNOSTIC)
    if(WIN32)
        set(BULK_DIAG_SERIAL ui/windows/serial_transport.cpp)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set(BULK_DIAG_SERIAL ui/arkos/serial_transport.cpp)
    else()
        message(FATAL_ERROR "CDC diagnostic requires Windows or Linux")
    endif()
    add_executable(BroTrackerBulkUsbDiagnostic tools/bulk_usb/client.cpp ${BULK_DIAG_SERIAL}
        src/ui/host_logging.cpp src/ui/host_config.cpp)
    target_include_directories(BroTrackerBulkUsbDiagnostic PRIVATE src libraries/scheduler/src ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(BroTrackerBulkUsbDiagnostic PRIVATE BroTrackerBulk Threads::Threads)
    if(WIN32)
        target_link_libraries(BroTrackerBulkUsbDiagnostic PRIVATE setupapi advapi32)
    endif()
    add_executable(BroTrackerBulkUsbAdapterTests tests/test_main.cpp tests/test_bulk_usb.cpp)
    target_include_directories(BroTrackerBulkUsbAdapterTests PRIVATE tests src libraries/scheduler/src ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(BroTrackerBulkUsbAdapterTests PRIVATE BroTrackerBulk)
    add_test(NAME BroTrackerBulkUsbAdapterTests COMMAND BroTrackerBulkUsbAdapterTests)
    # Only the affected legacy publication fixture, not the full core sweep.
    add_executable(BroTrackerBulkUsbLegacyTests tests/test_main.cpp tests/test_host_pattern_publication.cpp
        src/ui/font.cpp src/ui/text_renderer.cpp src/ui/pattern_screen.cpp src/renderer/framebuffer.cpp
        src/ui/serial_unavailable.cpp)
    target_include_directories(BroTrackerBulkUsbLegacyTests PRIVATE tests)
    target_link_libraries(BroTrackerBulkUsbLegacyTests PRIVATE BroTrackerBringUp BroTrackerCore BroTrackerHostSvg)
    add_test(NAME BroTrackerBulkUsbLegacyTests COMMAND BroTrackerBulkUsbLegacyTests)
    set_tests_properties(BroTrackerBulkUsbLegacyTests PROPERTIES WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_executable(BroTrackerBulkUsbPtyTests tests/bulk_usb_pty.cpp)
        target_include_directories(BroTrackerBulkUsbPtyTests PRIVATE src ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(BroTrackerBulkUsbPtyTests PRIVATE BroTrackerBulk Threads::Threads)
        add_test(NAME BroTrackerBulkUsbPtyTests COMMAND BroTrackerBulkUsbPtyTests
            $<TARGET_FILE:BroTrackerBulkUsbDiagnostic> ${CMAKE_CURRENT_BINARY_DIR}/pty-generated.csv)
        set_tests_properties(BroTrackerBulkUsbPtyTests PROPERTIES TIMEOUT 190)
    endif()

endif()

# Actual production link owner with bounded fake CDC; no SD/device globals.
add_executable(BroTrackerProductionBulkLinkTests tests/test_main.cpp tests/test_production_bulk_link.cpp)
target_include_directories(BroTrackerProductionBulkLinkTests PRIVATE tests libraries/scheduler/src)
target_link_libraries(BroTrackerProductionBulkLinkTests PRIVATE BroTrackerBulk)
add_test(NAME BroTrackerProductionBulkLinkTests COMMAND BroTrackerProductionBulkLinkTests)

# Offline native Tune migration.
add_executable(BroTrackerBttMigrate tools/btt/migrate.cpp tools/btt/foundation.cpp)
if(MINGW)
    target_link_options(BroTrackerBttMigrate PRIVATE -municode)
endif()

add_test(NAME BroTrackerBttMigrationCli
    COMMAND ${CMAKE_COMMAND} "-DMIGRATOR=$<TARGET_FILE:BroTrackerBttMigrate>"
    "-DFIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/audit-current-session.btt"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_btt_migration_cli.cmake")

# Developer-only complete BTT receiver validation, no delivery/editor routing.
add_executable(BroTrackerBulkBttValidate tools/bulk_usb/validate_btt.cpp tools/btt/foundation.cpp)
target_include_directories(BroTrackerBulkBttValidate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

option(BROTRACKER_BUILD_WINDOWS_MIDI_CONNECT "Build standalone Windows MIDI Connect" OFF)
if(BROTRACKER_BUILD_WINDOWS_MIDI_CONNECT)
    if(NOT WIN32)
        message(FATAL_ERROR "Windows MIDI Connect requires Windows")
    endif()
    add_executable(BroTrackerMidiConnect tools/windows/midi-connect/main.cpp)
    target_link_libraries(BroTrackerMidiConnect PRIVATE winmm cfgmgr32)
    add_executable(test_windows_midi_connect tests/test_windows_midi_connect.cpp)
    foreach(target BroTrackerMidiConnect test_windows_midi_connect)
        target_sources(${target} PRIVATE src/ui/host_config.cpp)
        target_include_directories(${target} PRIVATE tools/windows/midi-connect src)
    endforeach()
    target_link_libraries(test_windows_midi_connect PRIVATE winmm cfgmgr32)
    if(MINGW)
        target_link_options(BroTrackerMidiConnect PRIVATE -static)
        target_link_options(test_windows_midi_connect PRIVATE -static)
    endif()
    add_test(NAME windows_midi_connect COMMAND test_windows_midi_connect)
endif()
