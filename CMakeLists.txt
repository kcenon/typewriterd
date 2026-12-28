cmake_minimum_required(VERSION 3.25)

project(typewriterd VERSION 0.4.0 LANGUAGES CXX)

if(APPLE)
    enable_language(OBJCXX)
    set(CMAKE_OBJCXX_STANDARD 20)
    set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
    set(CMAKE_OBJCXX_EXTENSIONS OFF)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(TYPEWRITERD_ENABLE_SANITIZERS "Enable ASan and UBSan" OFF)

add_library(typewriter_build_options INTERFACE)
if(MSVC)
    target_compile_options(typewriter_build_options INTERFACE
        /W4
        /wd4324
        /permissive-
        /utf-8
        /EHsc
    )
    target_compile_definitions(typewriter_build_options INTERFACE
        UNICODE
        _UNICODE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
    )
    if(TYPEWRITERD_ENABLE_SANITIZERS)
        target_compile_options(typewriter_build_options INTERFACE
            /fsanitize=address
        )
    endif()
else()
    target_compile_options(typewriter_build_options INTERFACE
        -Wall
        -Wextra
        -Wpedantic
    )
    if(TYPEWRITERD_ENABLE_SANITIZERS)
        target_compile_options(typewriter_build_options INTERFACE
            -fsanitize=address,undefined
            -fno-omit-frame-pointer
        )
        target_link_options(typewriter_build_options INTERFACE
            -fsanitize=address,undefined
        )
    endif()
endif()

add_library(typewriter_core STATIC
    src/core/json.cpp
    src/core/path_utils.cpp
    src/core/l10n_table.cpp
    src/core/config.cpp
    src/core/hotkey.cpp
    src/core/key_router.cpp
    src/core/session_stats.cpp
    src/audio/sound_bank.cpp
    src/audio/typewriter_synth.cpp
    src/audio/wav_loader.cpp
    src/audio/pack_importer.cpp
    src/audio/polyphonic_mixer.cpp
    src/ipc/control_protocol.cpp
    src/daemon/daemon_runtime.cpp
)

target_include_directories(typewriter_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(typewriter_core PUBLIC
    typewriter_build_options
)

if(WIN32)
    target_link_libraries(typewriter_core PUBLIC
        advapi32
        ole32
        shell32
    )
endif()

if(APPLE)
    add_library(typewriter_platform_macos STATIC
        src/platform/macos/macos_audio_backend.mm
        src/platform/macos/macos_audio_decoder.mm
        src/platform/macos/macos_input_backend.mm
        src/platform/macos/macos_power_monitor.mm
        src/platform/macos/macos_status_bar.mm
        src/platform/macos/macos_context_monitor.mm
        src/platform/macos/macos_config_watcher.mm
        src/platform/macos/macos_l10n.mm
        src/platform/macos/macos_preferences_window.mm
        src/platform/macos/macos_keycode_map.cpp
    )

    set_source_files_properties(
        src/platform/macos/macos_audio_backend.mm
        src/platform/macos/macos_audio_decoder.mm
        src/platform/macos/macos_input_backend.mm
        src/platform/macos/macos_power_monitor.mm
        src/platform/macos/macos_status_bar.mm
        src/platform/macos/macos_context_monitor.mm
        src/platform/macos/macos_config_watcher.mm
        src/platform/macos/macos_l10n.mm
        src/platform/macos/macos_preferences_window.mm
        PROPERTIES COMPILE_FLAGS "-fobjc-arc"
    )

    target_include_directories(typewriter_platform_macos PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
    )

    target_link_libraries(typewriter_platform_macos PUBLIC
        typewriter_core
        "-framework CoreGraphics"
        "-framework ApplicationServices"
        "-framework IOKit"
        "-framework AudioToolbox"
        "-framework CoreAudio"
        "-framework Carbon"
        "-framework Foundation"
        "-framework AppKit"
        "-framework ServiceManagement"
    )

    set(TYPEWRITERD_PLATFORM_TARGET typewriter_platform_macos)

    add_executable(typewriterd
        src/daemon/main.mm
    )

    set_source_files_properties(src/daemon/main.mm PROPERTIES
        COMPILE_FLAGS "-fobjc-arc"
    )

    set(TYPEWRITERD_BUNDLE_DIR "${CMAKE_CURRENT_BINARY_DIR}/TypewriterDaemon.app")
    set(TYPEWRITERD_PLIST_STAGED "${CMAKE_CURRENT_BINARY_DIR}/Info.plist")

    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/Info.plist.in"
        "${TYPEWRITERD_PLIST_STAGED}"
        @ONLY
    )
    set(TYPEWRITERD_PKGINFO_STAGED "${CMAKE_CURRENT_BINARY_DIR}/PkgInfo")
    file(WRITE "${TYPEWRITERD_PKGINFO_STAGED}" "APPL????")

    set_target_properties(typewriterd PROPERTIES
        OUTPUT_NAME "typewriterd"
        RUNTIME_OUTPUT_DIRECTORY "${TYPEWRITERD_BUNDLE_DIR}/Contents/MacOS"
    )

    add_dependencies(typewriterd typewriterctl)

    add_custom_command(TARGET typewriterd POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${TYPEWRITERD_BUNDLE_DIR}/Contents/MacOS"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${TYPEWRITERD_BUNDLE_DIR}/Contents/Resources"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${TYPEWRITERD_PLIST_STAGED}"
            "${TYPEWRITERD_BUNDLE_DIR}/Contents/Info.plist"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${TYPEWRITERD_PKGINFO_STAGED}"
            "${TYPEWRITERD_BUNDLE_DIR}/Contents/PkgInfo"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/AppIcon.icns"
            "${TYPEWRITERD_BUNDLE_DIR}/Contents/Resources/AppIcon.icns"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:typewriterctl>"
            "${TYPEWRITERD_BUNDLE_DIR}/Contents/MacOS/typewriterctl"
        COMMENT "Assembling TypewriterDaemon.app bundle metadata"
    )
elseif(WIN32)
    add_library(typewriter_platform_windows STATIC
        src/platform/windows/win_l10n.cpp
        src/platform/windows/win_keycode_map.cpp
        src/platform/windows/win_input_backend.cpp
        src/platform/windows/win_audio_backend.cpp
        src/platform/windows/win_audio_decoder.cpp
        src/platform/windows/win_context_monitor.cpp
        src/platform/windows/win_config_watcher.cpp
        src/platform/windows/win_power_monitor.cpp
        src/platform/windows/win_login_item.cpp
        src/platform/windows/win_updater.cpp
        src/platform/windows/win_tray.cpp
        src/platform/windows/win_preferences_window.cpp
    )

    target_include_directories(typewriter_platform_windows PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
    )

    target_link_libraries(typewriter_platform_windows PUBLIC
        typewriter_core
        ole32
        uuid
        avrt
        mmdevapi
        mfplat
        mfreadwrite
        mfuuid
        propsys
        powrprof
        wtsapi32
        winhttp
        comctl32
        gdi32
        shell32
        user32
        advapi32
        bcrypt
    )

    set(TYPEWRITERD_PLATFORM_TARGET typewriter_platform_windows)

    add_executable(typewriterd WIN32
        src/daemon/main_win.cpp
        packaging/windows/typewriterd.rc
        packaging/windows/app.manifest
    )

    if(MSVC)
        target_link_options(typewriterd PRIVATE "/ENTRY:mainCRTStartup")
    endif()

    add_executable(typewriterd_setup WIN32
        packaging/windows/installer_main.cpp
        packaging/windows/setup.rc
        packaging/windows/app.manifest
    )

    target_compile_definitions(typewriterd_setup PRIVATE
        TYPEWRITERD_VERSION="${PROJECT_VERSION}"
    )

    target_link_libraries(typewriterd_setup PRIVATE
        typewriter_build_options
        bcrypt
        comctl32
        ole32
        uuid
        shell32
        user32
        advapi32
    )

    if(MSVC)
        target_link_options(typewriterd_setup PRIVATE "/ENTRY:mainCRTStartup")
    endif()
else()
    message(FATAL_ERROR "Unsupported platform: typewriterd currently supports macOS and Windows.")
endif()

target_compile_definitions(typewriterd PRIVATE
    TYPEWRITERD_VERSION="${PROJECT_VERSION}"
)

target_link_libraries(typewriterd PRIVATE
    ${TYPEWRITERD_PLATFORM_TARGET}
)

add_executable(typewriterctl
    src/cli/main.cpp
)

target_compile_definitions(typewriterctl PRIVATE
    TYPEWRITERD_VERSION="${PROJECT_VERSION}"
)

target_link_libraries(typewriterctl PRIVATE
    ${TYPEWRITERD_PLATFORM_TARGET}
)

enable_testing()

set(TYPEWRITER_TEST_SOURCES
    tests/test_main.cpp
    tests/test_spsc_ring_buffer.cpp
    tests/test_key_router.cpp
    tests/test_polyphonic_mixer.cpp
    tests/test_synth_and_wav.cpp
    tests/test_pack_importer.cpp
    tests/test_hotkey.cpp
    tests/test_session_stats.cpp
    tests/test_config.cpp
    tests/test_ipc_protocol.cpp
)

if(APPLE)
    list(APPEND TYPEWRITER_TEST_SOURCES
        tests/test_macos_keycode_map.cpp
    )
elseif(WIN32)
    list(APPEND TYPEWRITER_TEST_SOURCES
        tests/test_win_keycode_map.cpp
        tests/test_win_platform.cpp
    )
endif()

add_executable(typewriter_tests
    ${TYPEWRITER_TEST_SOURCES}
)

target_compile_definitions(typewriter_tests PRIVATE
    TYPEWRITERD_TEST_BUILD_DIR="${CMAKE_CURRENT_BINARY_DIR}"
)

target_link_libraries(typewriter_tests PRIVATE
    ${TYPEWRITERD_PLATFORM_TARGET}
)

add_test(NAME typewriter_core_tests COMMAND typewriter_tests)
