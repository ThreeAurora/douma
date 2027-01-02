cmake_minimum_required(VERSION 3.16)
project(Douma LANGUAGES CXX)

add_library(douma_core STATIC
    src/core/alias_rule.cpp
    src/core/aux_table.cpp
    src/core/code_table.cpp
    src/core/engine.cpp
    src/core/code_table_import.cpp
    src/core/personal_table.cpp
    src/core/code_table_cache.cpp
    src/core/packed_table.cpp
    src/core/profile.cpp
    src/core/profile_library.cpp
    src/core/scheme.cpp
    src/core/session.cpp
    src/core/shuangpin.cpp)
add_library(douma::core ALIAS douma_core)
target_include_directories(douma_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_features(douma_core PUBLIC cxx_std_20)
set_target_properties(douma_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(douma_core PUBLIC /utf-8)
endif()

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    include(CTest)
endif()
option(DOUMA_WINDOWS_ADAPTER "Build the Windows input adapter" ${WIN32})
if(DOUMA_WINDOWS_ADAPTER OR (BUILD_TESTING AND CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR))
    add_library(douma_windows_host STATIC
        platforms/windows/host/keyboard_state.cpp
        platforms/windows/host/hook_logic.cpp
        platforms/windows/host/table_selection.cpp)
    add_library(douma::windows_host ALIAS douma_windows_host)
    target_include_directories(douma_windows_host PUBLIC platforms/windows)
    target_link_libraries(douma_windows_host PUBLIC douma::core)

    add_library(douma_windows STATIC platforms/windows/input_adapter.cpp)
    add_library(douma::windows ALIAS douma_windows)
    target_include_directories(douma_windows PUBLIC platforms/windows)
    target_link_libraries(douma_windows PUBLIC douma::core)
    add_executable(replay_windows EXCLUDE_FROM_ALL tools/replay_windows.cpp)
    target_link_libraries(replay_windows PRIVATE douma::windows)
    if(WIN32 AND DOUMA_WINDOWS_ADAPTER)
        set(DOUMA_ICON_RC platforms/windows/app_icon.rc)
        set_source_files_properties(${DOUMA_ICON_RC} PROPERTIES
            INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/platforms/windows"
            OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/platforms/windows/app.ico")
        add_executable(DoumaPinyin WIN32 platforms/windows/native_pinyin.cpp ${DOUMA_ICON_RC})
        target_link_libraries(DoumaPinyin PRIVATE douma::core user32 imm32 shell32 gdi32)
        if(MINGW AND NOT DOUMA_ZIG_TOOLCHAIN)
            target_link_options(DoumaPinyin PRIVATE -static -static-libgcc -static-libstdc++)
        endif()
        add_executable(DoumaPreview WIN32 platforms/windows/preview.cpp platforms/windows/preview_tsf.cpp ${DOUMA_ICON_RC})
        target_link_libraries(DoumaPreview PRIVATE douma::windows imm32 comdlg32 gdi32 user32 ole32 oleaut32 uuid)
        if(MINGW AND NOT DOUMA_ZIG_TOOLCHAIN)
            target_link_options(DoumaPreview PRIVATE -static -static-libgcc -static-libstdc++)
        endif()
        add_executable(TsfProbe EXCLUDE_FROM_ALL tools/tsf_probe.cpp)
        target_link_libraries(TsfProbe PRIVATE imm32 ole32 oleaut32 user32 gdi32)

        add_library(douma_service_hook SHARED platforms/windows/host/service_hook.cpp)
        set_target_properties(douma_service_hook PROPERTIES PREFIX "")
        target_include_directories(douma_service_hook PRIVATE platforms/windows/host)
        target_link_libraries(douma_service_hook PRIVATE douma::windows_host kernel32)
        # Zig's Windows GNU driver rejects -static together with -shared ("-femit-implib is
        # allowed only when building a Windows DLL"); its MinGW C/C++ runtime is already
        # linked statically for the DLL by default, so only native MinGW needs these flags.
        if(MINGW AND NOT DOUMA_ZIG_TOOLCHAIN)
            target_link_options(douma_service_hook PRIVATE -static -static-libgcc -static-libstdc++)
        endif()

        add_executable(DoumaHost
            platforms/windows/host/host_main.cpp
            platforms/windows/host/host_runtime.cpp)
        target_include_directories(DoumaHost PRIVATE platforms/windows/host)
        target_link_libraries(DoumaHost PRIVATE douma::windows_host user32 kernel32 imm32)
        if(MINGW)
            target_link_options(DoumaHost PRIVATE -static -static-libgcc -static-libstdc++ -municode)
        endif()

        # Single-file GUI tray executable (Douma.exe) embedding DLL + SimpleHe tables + UAC manifest.
        set(DOUMA_EMBED_DATA_DIR "${CMAKE_BINARY_DIR}/data" CACHE PATH
            "Directory containing code_table.txt and aux1.tsv to embed in Douma.exe")
        if(EXISTS "${DOUMA_EMBED_DATA_DIR}/code_table.txt" AND EXISTS "${DOUMA_EMBED_DATA_DIR}/aux1.tsv")
            set(DOUMA_TRAY_RES "${CMAKE_BINARY_DIR}/douma_tray.res")
            set(DOUMA_TRAY_RES_OBJ "${CMAKE_BINARY_DIR}/douma_tray_res.obj")
            if(MINGW AND NOT DOUMA_ZIG_TOOLCHAIN)
                # windres chooses COFF for .obj, which the MinGW linker accepts directly.
                set(DOUMA_TRAY_RES "${DOUMA_TRAY_RES_OBJ}")
            else()
                find_program(LLVM_CVTRES llvm-cvtres)
            endif()
            add_custom_command(
                OUTPUT "${DOUMA_TRAY_RES}"
                COMMAND "${CMAKE_RC_COMPILER}"
                    -I "${CMAKE_CURRENT_SOURCE_DIR}/platforms/windows/host"
                    -I "${CMAKE_CURRENT_SOURCE_DIR}/platforms/windows"
                    -I "${CMAKE_BINARY_DIR}"
                    -I "${DOUMA_EMBED_DATA_DIR}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/platforms/windows/host/douma_tray.rc"
                    "${DOUMA_TRAY_RES}"
                DEPENDS
                    douma_service_hook
                    "${CMAKE_CURRENT_SOURCE_DIR}/platforms/windows/host/douma_tray.rc"
                    "${CMAKE_CURRENT_SOURCE_DIR}/platforms/windows/host/douma.manifest"
                    "${CMAKE_CURRENT_SOURCE_DIR}/platforms/windows/app_icon.rc"
                    "${CMAKE_CURRENT_SOURCE_DIR}/platforms/windows/app_icon.h"
                    "${CMAKE_CURRENT_SOURCE_DIR}/platforms/windows/app.ico"
                    "${DOUMA_EMBED_DATA_DIR}/code_table.txt"
                    "${DOUMA_EMBED_DATA_DIR}/aux1.tsv"
                COMMENT "Compiling embedded resources for single-file Douma.exe")
            if(LLVM_CVTRES AND NOT DOUMA_TRAY_RES STREQUAL DOUMA_TRAY_RES_OBJ)
                add_custom_command(
                    OUTPUT "${DOUMA_TRAY_RES_OBJ}"
                    COMMAND "${LLVM_CVTRES}" /MACHINE:X64 "/OUT:${DOUMA_TRAY_RES_OBJ}" "${DOUMA_TRAY_RES}"
                    DEPENDS "${DOUMA_TRAY_RES}"
                    COMMENT "Converting douma_tray.res to COFF object")
                set_source_files_properties("${DOUMA_TRAY_RES_OBJ}" PROPERTIES
                    EXTERNAL_OBJECT TRUE GENERATED TRUE)
                set(DOUMA_TRAY_RES_INPUT "${DOUMA_TRAY_RES_OBJ}")
            else()
                set(DOUMA_TRAY_RES_INPUT "${DOUMA_TRAY_RES}")
            endif()
            add_executable(Douma WIN32
                platforms/windows/host/tray_main.cpp
                platforms/windows/host/auto_start.cpp
                platforms/windows/host/profile_dialog.cpp
                platforms/windows/host/host_runtime.cpp
                "${DOUMA_TRAY_RES_INPUT}")
            target_include_directories(Douma PRIVATE platforms/windows/host)
            target_link_libraries(Douma PRIVATE douma::windows_host user32 kernel32 shell32 advapi32 imm32 comctl32 gdi32 dwmapi ole32 oleaut32)
            if(NOT MSVC)
                target_link_options(Douma PRIVATE -static -static-libgcc -static-libstdc++ -municode -Wl,--subsystem,windows)
            endif()
        endif()
    endif()
endif()

option(DOUMA_ANDROID_ADAPTER "Build the Android host adapter" ${ANDROID})
if(DOUMA_ANDROID_ADAPTER OR (BUILD_TESTING AND CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR))
    add_library(douma_android_adapter STATIC platforms/android/android_adapter.cpp)
    add_library(douma::android ALIAS douma_android_adapter)
    target_include_directories(douma_android_adapter PUBLIC platforms/android)
    target_link_libraries(douma_android_adapter PUBLIC douma::core)
    if(ANDROID)
        add_library(douma_android SHARED platforms/android/douma_jni.cpp)
        target_link_libraries(douma_android PRIVATE douma::android log)
        target_link_options(douma_android PRIVATE -Wl,-z,max-page-size=16384)
    endif()
endif()

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    add_executable(edits_bench EXCLUDE_FROM_ALL benchmarks/edits.cpp)
    target_link_libraries(edits_bench PRIVATE douma::core)
    add_executable(lookup_bench EXCLUDE_FROM_ALL benchmarks/lookup.cpp)
    target_link_libraries(lookup_bench PRIVATE douma::core)
    add_executable(compose_bench EXCLUDE_FROM_ALL benchmarks/compose.cpp)
    target_link_libraries(compose_bench PRIVATE douma::core)
    add_executable(compose_diff EXCLUDE_FROM_ALL benchmarks/compose_diff.cpp)
    target_link_libraries(compose_diff PRIVATE douma::core)
    if(BUILD_TESTING)
        foreach(test IN ITEMS core_tests engine_tests session_tests profile_library_tests)
            add_executable(${test} tests/${test}.cpp)
            target_link_libraries(${test} PRIVATE douma::core)
            add_test(NAME ${test} COMMAND ${test})
        endforeach()
        add_executable(windows_adapter_tests tests/windows_adapter_tests.cpp)
        target_link_libraries(windows_adapter_tests PRIVATE douma::windows douma::windows_host)
        add_test(NAME windows_adapter_tests COMMAND windows_adapter_tests)
        add_executable(windows_host_tests tests/windows_host_tests.cpp)
        target_link_libraries(windows_host_tests PRIVATE douma::windows_host)
        add_test(NAME windows_host_tests COMMAND windows_host_tests)
        add_executable(android_adapter_tests tests/android_adapter_tests.cpp)
        target_link_libraries(android_adapter_tests PRIVATE douma::android)
        add_test(NAME android_adapter_tests COMMAND android_adapter_tests)
    endif()
endif()
