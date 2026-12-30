cmake_minimum_required(VERSION 3.25)
project(AstraShot VERSION 2.2.0 LANGUAGES C CXX)
set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
include(GNUInstallDirs)
find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets DBus Concurrent PrintSupport Multimedia Svg)
if(MSVC)
    add_compile_options(/std:c++latest /utf-8)
else()
    include(CheckCXXCompilerFlag)
    check_cxx_compiler_flag("-std=c++26" SHOT_CXX26)
    if(SHOT_CXX26)
        add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-std=c++26>")
    else()
        add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-std=c++2c>")
    endif()
endif()
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 16 AND Qt6_VERSION VERSION_LESS 6.11)
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-include${CMAKE_CURRENT_SOURCE_DIR}/src/core/qt_numeric_compat.h>")
endif()

add_library(shot_core STATIC
    # Core
    src/core/profile.h
    src/core/profile.cpp
    src/core/shortcut_registry.h
    src/core/shortcut_registry.cpp
    src/core/saveoptions.h
    src/core/saveoptions.cpp
    src/core/quickfile.h
    src/core/avifsave.h
    src/core/hotkeys.h
    src/core/toolprocess.h
    # UI
    src/ui/ui.h
    src/ui/ui.cpp
    src/ui/icons.h
    src/ui/icons.cpp
    src/ui/theme.h
    src/ui/theme.cpp
    src/ui/qrui.h
    src/ui/qrui.cpp
    # Settings
    src/settings/key_capture_edit.h
    src/settings/settings_center.h
    src/settings/settings_center.cpp
    # Capture
    src/capture/capture.h
    src/capture/capture.cpp
    src/capture/screengrab.h
    src/capture/screengrab.cpp
    src/capture/desktopcapture.h
    src/capture/cursorlayer.h
    src/capture/cursorlayer.cpp
    src/capture/snap.h
    src/capture/snap.cpp
    src/capture/platform_snap.h
    src/capture/win_element_snap.cpp
    # Canvas
    src/canvas/canvas.h
    src/canvas/canvas.cpp
    src/canvas/selection.cpp
    src/canvas/annotations.cpp
    src/canvas/imaging.h
    src/canvas/imaging.cpp
    src/canvas/privacy.h
    src/canvas/privacy.cpp
    src/canvas/privacyeditor.h
    src/canvas/privacyeditor.cpp
    src/canvas/background.h
    src/canvas/background.cpp
    src/canvas/cutouteditor.cpp
    src/canvas/watermark.cpp
    src/canvas/framehistory.cpp
    # Pin
    src/pin/pin_window.h
    src/pin/pin_window.cpp
    src/pin/pingroups.cpp
    src/pin/pinview.cpp
    src/pin/pintext.h
    src/pin/pintext.cpp
    src/pin/pinedit.cpp
    src/pin/pinmedia.cpp
    src/pin/pinsession.cpp
    src/pin/dynamicpin.h
    src/pin/dynamicpin.cpp
    src/pin/windowpin.h
    src/pin/windowpin.cpp
    src/pin/filepin.cpp
    src/pin/collage.h
    src/pin/collage.cpp
    src/pin/inline_rename.h
    # OCR / Translate / Office
    src/ocr/recognition.h
    src/ocr/recognition.cpp
    src/ocr/recognize.cpp
    src/ocr/office.cpp
    src/ocr/translate.h
    src/ocr/translate.cpp
    src/ocr/translation_daemon.h
    src/ocr/translation_daemon.cpp
    src/ocr/inplace_text_overlay.h
    src/ocr/inplace_text_overlay.cpp
    # Scroll stitch
    src/scroll/scrollpage.h
    src/scroll/scrollpage.cpp
    src/scroll/scrolljoin.h
    src/scroll/scrolljoin.cpp
    # Record & Replay
    src/record/recorder.h
    src/record/recorder.cpp
    src/record/video.h
    src/record/video.cpp
    src/record/screencast.h
    src/record/screencast.cpp
    src/record/pipe_reader.cpp
    src/record/videoreplay.h
    src/record/videoreplay.cpp
    # App
    src/app/studio.h
    src/app/studio.cpp
    src/app/history_gallery.h
    src/app/history_gallery.cpp
)

target_include_directories(shot_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/core"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ui"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/capture"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/canvas"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pin"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/ocr"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/scroll"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/record"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/settings"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/app"
)

if(WIN32)
    target_sources(shot_core PRIVATE
        src/core/hotkeys_win.cpp
        src/capture/browser_snap.h
        src/capture/browser_snap.cpp
        src/scroll/autoscroll_win.cpp
        src/scroll/autoscroll_win.h
        src/record/audio_win.cpp
        src/record/audio_win.h
        src/pin/explorerfiles.h
        src/pin/explorerfiles.cpp
    )
    target_link_libraries(shot_core PRIVATE user32 shell32 gdi32 dwmapi d3d11 runtimeobject ole32 oleaut32 oleacc uuid uiautomationcore)
else()
    target_sources(shot_core PRIVATE src/core/hotkeys.cpp)
endif()

qt_add_resources(shot_core astra_shot_icon
    PREFIX "/"
    BASE "src/ui"
    FILES
        src/ui/astrashot.png
        src/ui/chevron-down.svg
        src/ui/chevron-up.svg
        src/ui/tick.svg
)

target_link_libraries(shot_core PUBLIC Qt6::Widgets Qt6::DBus Qt6::Svg Qt6::Network PRIVATE Qt6::Concurrent Qt6::PrintSupport Qt6::Multimedia)
include(qr.cmake)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(CAST_GST REQUIRED IMPORTED_TARGET gstreamer-app-1.0 gstreamer-video-1.0)
    target_link_libraries(shot_core PRIVATE PkgConfig::CAST_GST)
endif()

add_executable(AstraShot src/app/main.cpp)
target_compile_definitions(AstraShot PRIVATE ASTRASHOT_VERSION="${PROJECT_VERSION}")
set_target_properties(AstraShot PROPERTIES qt_no_entrypoint TRUE)
target_link_libraries(AstraShot PRIVATE shot_core)
if(WIN32)
    set_target_properties(AstraShot PROPERTIES WIN32_EXECUTABLE TRUE)
    set(app AstraShot)
    set(ICON "${CMAKE_CURRENT_SOURCE_DIR}/packaging/AstraShot.ico")
    configure_file(packaging/version.rc.in AstraShot.rc @ONLY)
    if(MINGW)
        add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/AstraShot.res.o"
            COMMAND "${CMAKE_RC_COMPILER}" -O coff -i AstraShot.rc -o AstraShot.res.o
            DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/AstraShot.rc" "${ICON}"
            WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" VERBATIM)
        target_sources(AstraShot PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/AstraShot.res.o")
    else()
        set_target_properties(AstraShot PROPERTIES qt_no_entrypoint FALSE)
        target_sources(AstraShot PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/AstraShot.rc")
    endif()
endif()
if(UNIX AND NOT APPLE)
    set_target_properties(AstraShot PROPERTIES OUTPUT_NAME astrashot)
    install(TARGETS AstraShot RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES astrashot.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES astrashot.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
    install(FILES README.md LICENSE packaging/licenses/ZXing-LICENSE.txt DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/astrashot)
endif()

option(BUILD_TESTING "Build offline AstraShot tests" OFF)
if(BUILD_TESTING)
    enable_testing()
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_executable(qr_tests tests/qr_tests.cpp)
    set_target_properties(qr_tests PROPERTIES qt_no_entrypoint TRUE)
    target_link_libraries(qr_tests PRIVATE shot_core Qt6::Test)
    add_test(NAME qr_reader COMMAND qr_tests)
    add_executable(qr_ui_tests tests/qr_ui_tests.cpp)
    set_target_properties(qr_ui_tests PROPERTIES qt_no_entrypoint TRUE)
    target_link_libraries(qr_ui_tests PRIVATE shot_core Qt6::Test)
    add_test(NAME qr_actions COMMAND qr_ui_tests -platform offscreen)
    if(WIN32)
        set_tests_properties(qr_actions PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QPA_FONTDIR=C:/Windows/Fonts")
    endif()
    add_executable(v2_refactor_tests tests/v2_refactor_tests.cpp)
    set_target_properties(v2_refactor_tests PROPERTIES qt_no_entrypoint TRUE)
    target_link_libraries(v2_refactor_tests PRIVATE shot_core Qt6::Test)
    add_test(NAME v2_refactor COMMAND v2_refactor_tests -platform offscreen)
    if(WIN32)
        add_executable(browser_snap_tests tests/browser_snap_tests.cpp)
        set_target_properties(browser_snap_tests PROPERTIES qt_no_entrypoint TRUE)
        target_link_libraries(browser_snap_tests PRIVATE shot_core Qt6::Test oleacc oleaut32 ole32 uuid)
        add_test(NAME browser_elements COMMAND browser_snap_tests)
        add_executable(autoscroll_tests tests/autoscroll_tests.cpp)
        set_target_properties(autoscroll_tests PROPERTIES qt_no_entrypoint TRUE)
        target_link_libraries(autoscroll_tests PRIVATE shot_core Qt6::Test)
        add_test(NAME autoscroll COMMAND autoscroll_tests)
    endif()
    add_executable(shot_tests tests/tests.cpp)
    set_target_properties(shot_tests PROPERTIES qt_no_entrypoint TRUE)
    target_link_libraries(shot_tests PRIVATE shot_core Qt6::Test)
    add_test(NAME offline COMMAND shot_tests -platform offscreen)
    add_executable(snap_tests tests/snap_tests.cpp)
    set_target_properties(snap_tests PROPERTIES qt_no_entrypoint TRUE)
    target_link_libraries(snap_tests PRIVATE shot_core Qt6::Test)
    add_test(NAME snapping COMMAND snap_tests -platform offscreen)
    set_tests_properties(snapping PROPERTIES ENVIRONMENT "QT_SCALE_FACTOR=1.5")
    if(WIN32)
        set_tests_properties(v2_refactor PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QPA_FONTDIR=C:/Windows/Fonts")
        set_tests_properties(snapping PROPERTIES ENVIRONMENT "QT_SCALE_FACTOR=1.5;QT_QPA_FONTDIR=C:/Windows/Fonts")
    endif()
    add_executable(pin_tests tests/pin_tests.cpp)
    set_target_properties(pin_tests PROPERTIES qt_no_entrypoint TRUE)
    target_link_libraries(pin_tests PRIVATE shot_core Qt6::Test)
    add_test(NAME pins COMMAND pin_tests -platform offscreen)
    add_executable(filepin_tests tests/filepin_tests.cpp)
    set_target_properties(filepin_tests PROPERTIES qt_no_entrypoint TRUE)
    target_link_libraries(filepin_tests PRIVATE shot_core Qt6::Test)
    add_test(NAME filepin COMMAND filepin_tests -platform offscreen)
    add_executable(recognition_tests tests/recognition_tests.cpp)
    set_target_properties(recognition_tests PROPERTIES qt_no_entrypoint TRUE)
    target_link_libraries(recognition_tests PRIVATE shot_core Qt6::Test)
    add_test(NAME recognition COMMAND recognition_tests -platform offscreen)
    foreach(test IN ITEMS dynamicpin privacy background videoreplay collage saveoptions)
        add_executable(${test}_tests tests/${test}_tests.cpp)
        set_target_properties(${test}_tests PROPERTIES qt_no_entrypoint TRUE)
        target_link_libraries(${test}_tests PRIVATE shot_core Qt6::Test)
        add_test(NAME ${test} COMMAND ${test}_tests)
    endforeach()
    target_link_libraries(videoreplay_tests PRIVATE Qt6::Multimedia)
    set_tests_properties(privacy background videoreplay collage saveoptions PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    if(WIN32)
        set_tests_properties(privacy background videoreplay collage saveoptions PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QPA_FONTDIR=C:/Windows/Fonts")
        set_tests_properties(pins filepin recognition PROPERTIES ENVIRONMENT "QT_QPA_FONTDIR=C:/Windows/Fonts")
    endif()
    if(WIN32)
        add_executable(cursorlayer_tests tests/cursorlayer_tests.cpp)
        set_target_properties(cursorlayer_tests PROPERTIES qt_no_entrypoint TRUE)
        target_link_libraries(cursorlayer_tests PRIVATE shot_core Qt6::Test user32 gdi32)
        add_test(NAME cursorlayer COMMAND cursorlayer_tests)
        add_executable(windowpin_tests tests/windowpin_tests.cpp)
        set_target_properties(windowpin_tests PROPERTIES qt_no_entrypoint TRUE)
        target_link_libraries(windowpin_tests PRIVATE shot_core Qt6::Test user32 gdi32)
        add_test(NAME windowpin COMMAND windowpin_tests)
        # This test verifies real HWNDs on an isolated, non-input desktop. Its
        # own desktop-name guard returns 77 before starting Qt anywhere else.
        set_tests_properties(windowpin PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "QT_QPA_PLATFORM=windows")
    endif()
    set_tests_properties(offline PROPERTIES ENVIRONMENT "QT_SCALE_FACTOR=1.5")
    if(WIN32)
        set_tests_properties(offline PROPERTIES ENVIRONMENT "QT_SCALE_FACTOR=1.5;QT_QPA_FONTDIR=C:/Windows/Fonts")
    endif()
endif()
include(recording_audio.cmake)
