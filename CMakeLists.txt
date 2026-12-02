cmake_minimum_required(VERSION 3.21)
project(brightless VERSION 0.5.7 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt6 6.4 REQUIRED COMPONENTS LinguistTools Network Quick QuickControls2 Widgets)
qt_standard_project_setup(REQUIRES 6.4)

if(WIN32)
    enable_language(RC)
    configure_file(resources/brightless.rc.in brightless.rc @ONLY)
    set(PLATFORM_SOURCES
        src/platform/windows/ddcbackend.cpp
        src/platform/windows/autostart.cpp
        src/platform/windows/battery.cpp
        src/platform/windows/sdrbrightnesscontroller.cpp
        src/platform/windows/sdrbrightness.cpp
        src/platform/windows/nightlight.cpp
        src/windowsnightlight.cpp
        ${CMAKE_CURRENT_BINARY_DIR}/brightless.rc
    )
    set(PLATFORM_LIBRARIES dxva2 user32 Magnification dxgi)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    if(CMAKE_OSX_ARCHITECTURES)
        set(macos_arch "${CMAKE_OSX_ARCHITECTURES}")
    else()
        set(macos_arch "${CMAKE_SYSTEM_PROCESSOR}")
    endif()
    if(NOT macos_arch STREQUAL "arm64")
        message(FATAL_ERROR "Brightless supports only Apple Silicon (arm64) on macOS")
    endif()
    enable_language(OBJCXX)
    set(CMAKE_OBJCXX_STANDARD ${CMAKE_CXX_STANDARD})
    set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
    set(CMAKE_OBJCXX_EXTENSIONS OFF)
    find_library(APPKIT_FRAMEWORK AppKit REQUIRED)
    find_library(IOKIT_FRAMEWORK IOKit REQUIRED)
    find_library(COREFOUNDATION_FRAMEWORK CoreFoundation REQUIRED)
    find_library(COREGRAPHICS_FRAMEWORK CoreGraphics REQUIRED)
    set(macos_lifecycle src/platform/macos/lifecycle.mm)
    set_source_files_properties(${macos_lifecycle} PROPERTIES COMPILE_OPTIONS -fobjc-arc)
    set(PLATFORM_SOURCES
        src/platform/macos/ddcbackend.cpp
        src/platform/macos/ddcservice.cpp
        src/platform/macos/autostart.cpp
        src/platform/macos/battery.cpp
        src/platform/macos/sdrbrightnesscontroller.cpp
        ${macos_lifecycle}
    )
    set(PLATFORM_LIBRARIES ${APPKIT_FRAMEWORK} ${IOKIT_FRAMEWORK} ${COREFOUNDATION_FRAMEWORK} ${COREGRAPHICS_FRAMEWORK})
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Qt6 REQUIRED COMPONENTS DBus)
    find_package(KF6Config REQUIRED)
    find_package(KF6GlobalAccel REQUIRED)
    find_package(KF6StatusNotifierItem REQUIRED)
    find_package(KF6Screen 6.0 REQUIRED)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(DDCUTIL REQUIRED IMPORTED_TARGET ddcutil>=1.2)
    set(PLATFORM_SOURCES
        src/platform/linux/ddcbackend.cpp
        src/platform/linux/autostart.cpp
        src/platform/linux/battery.cpp
        src/sdrbrightnesscontroller.cpp
    )
    set(PLATFORM_LIBRARIES Qt6::DBus KF6::ConfigCore KF6::GlobalAccel KF6::StatusNotifierItem KF6::Screen PkgConfig::DDCUTIL)
else()
    message(FATAL_ERROR "Brightless supports Linux, Windows and Apple Silicon macOS")
endif()

qt_add_executable(brightless
    src/main.cpp
    src/brightlesscontroller.cpp src/brightlesscontroller.h
    src/settings.cpp
    src/desktopintegration.cpp src/desktopintegration.h
    src/singleinstance.cpp src/singleinstance.h
    src/sdrbrightnesscontroller.h
    src/nightlightcontroller.cpp src/nightlightcontroller.h
    src/model.h src/theme.h
    ${PLATFORM_SOURCES}
)
set_target_properties(brightless PROPERTIES WIN32_EXECUTABLE TRUE)
if(APPLE)
    set_target_properties(brightless PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME Brightless
        MACOSX_BUNDLE_GUI_IDENTIFIER com.brightless.Brightless
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
        MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION})
endif()

set(QML_FILES
    src/qt/qml/Main.qml
    src/qt/qml/SettingsWindow.qml
    src/qt/qml/TimingPage.qml
    src/qt/qml/NightLightSettings.qml
    src/qt/qml/LocationMap.qml
    src/qt/qml/ControlCard.qml
    src/qt/qml/MonitorSlider.qml
    src/qt/qml/MonitorCard.qml
    src/qt/qml/SdrBrightnessCard.qml
    src/qt/qml/Osd.qml
    src/qt/qml/GlobalShortcuts.qml
)
foreach(file IN LISTS QML_FILES)
    get_filename_component(name "${file}" NAME)
    set_source_files_properties("${file}" PROPERTIES QT_RESOURCE_ALIAS "${name}")
endforeach()
set_source_files_properties(resources/app-icon.png PROPERTIES QT_RESOURCE_ALIAS icon.png)
set_source_files_properties(src/qt/qml/world-map.png PROPERTIES QT_RESOURCE_ALIAS world-map.png)
qt_add_qml_module(brightless
    URI com.brightless VERSION 1.0 RESOURCE_PREFIX /qt/qml
    QML_FILES ${QML_FILES}
    RESOURCES resources/app-icon.png src/qt/qml/world-map.png
)

qt_add_translations(brightless TS_FILES
    translations/brightless_en.ts translations/brightless_de.ts
    translations/brightless_fr.ts translations/brightless_it.ts
    translations/brightless_tr.ts translations/brightless_es.ts
    translations/brightless_pl.ts translations/brightless_pt.ts
    translations/brightless_zh.ts translations/brightless_ko.ts
    translations/brightless_ja.ts translations/brightless_ru.ts
)
target_include_directories(brightless PRIVATE src)
target_compile_definitions(brightless PRIVATE BRIGHTLESS_VERSION="${PROJECT_VERSION}")
if(WIN32)
    target_compile_definitions(brightless PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00 BRIGHTLESS_WINDOWS_NIGHT_LIGHT BRIGHTLESS_WINDOWS_SDR_BRIGHTNESS)
endif()
target_link_libraries(brightless PRIVATE
    Qt6::Network Qt6::Quick Qt6::QuickControls2 Qt6::Widgets ${PLATFORM_LIBRARIES})

# Keep release optimization without making unsupported toolchains fail configuration.
if(MSVC)
    target_compile_options(brightless PRIVATE $<$<CONFIG:Release>:/O2> /utf-8)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(brightless PRIVATE $<$<CONFIG:Release>:-O3>)
endif()
include(CheckIPOSupported)
check_ipo_supported(RESULT ipo_supported OUTPUT ipo_error)
if(ipo_supported)
    set_target_properties(brightless PROPERTIES
        INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE
        INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO TRUE)
else()
    message(STATUS "LTO unavailable: ${ipo_error}")
endif()

include(GNUInstallDirs)
install(TARGETS brightless BUNDLE DESTINATION . RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(WIN32 OR APPLE)
    qt_generate_deploy_qml_app_script(TARGET brightless OUTPUT_SCRIPT deploy_script)
    install(SCRIPT ${deploy_script})
else()
    install(FILES resources/com.brightless.Brightless.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES resources/com.brightless.Brightless.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
    install(FILES resources/app-icon.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps
        RENAME com.brightless.Brightless.png)
endif()
install(FILES LICENSE README.md BUILD.md DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/brightless)
if(APPLE)
    install(FILES src/platform/macos/LICENSE.m1ddc DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/brightless)
endif()
set(CPACK_PACKAGE_VENDOR "Brightless")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_GENERATOR "ZIP")
include(CPack)

include(CTest)
if(BUILD_TESTING)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME translations COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/translations_test.py
        ${CMAKE_CURRENT_SOURCE_DIR}/src/qt/qml ${CMAKE_CURRENT_SOURCE_DIR}/translations)
    if(TARGET Qt6::qmltestrunner)
        # Use the same focus and input behavior for synthetic tests on every host.
        set(ui_test_environment
            "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Fusion;QT_FORCE_STDERR_LOGGING=1")
        if(APPLE)
            # The offscreen plugin requests "Sans Serif", which CoreText resolves through font aliases.
            list(APPEND ui_test_environment "QT_LOGGING_RULES=qt.qpa.fonts.warning=false")
        elseif(WIN32)
            list(APPEND ui_test_environment "QT_QPA_FONTDIR=$ENV{WINDIR}/Fonts")
        endif()
        add_test(NAME timing-ui COMMAND Qt6::qmltestrunner
            -input ${CMAKE_CURRENT_SOURCE_DIR}/tests/tst_timing_page.qml)
        set_tests_properties(timing-ui PROPERTIES TIMEOUT 30 ENVIRONMENT "${ui_test_environment}")
        foreach(ui_test IN ITEMS monitor_slider monitor_card settings_window global_shortcuts night_light_settings location_map sdr_brightness_card)
            string(REPLACE "_" "-" test_name "${ui_test}")
            add_test(NAME ${test_name}-ui COMMAND Qt6::qmltestrunner
                -input ${CMAKE_CURRENT_SOURCE_DIR}/tests/tst_${ui_test}.qml)
            set_tests_properties(${test_name}-ui PROPERTIES TIMEOUT 30 ENVIRONMENT "${ui_test_environment}")
        endforeach()
    endif()
    qt_add_executable(brightless_theme_test tests/theme_test.cpp)
    target_include_directories(brightless_theme_test PRIVATE src)
    target_link_libraries(brightless_theme_test PRIVATE Qt6::Quick Qt6::QuickControls2 Qt6::Widgets)
    add_test(NAME theme COMMAND brightless_theme_test)
    set(theme_qpa offscreen)
    if(APPLE)
        set(theme_qpa cocoa)
    endif()
    set_tests_properties(theme PROPERTIES TIMEOUT 30
        ENVIRONMENT "QT_QPA_PLATFORM=${theme_qpa};QT_QUICK_BACKEND=software;QT_FORCE_STDERR_LOGGING=1")
    if(WIN32)
        set_property(TEST theme APPEND PROPERTY ENVIRONMENT "QT_QPA_FONTDIR=$ENV{WINDIR}/Fonts")
    endif()

    qt_add_executable(brightless_night_light_schedule_test tests/night_light_schedule_test.cpp)
    target_include_directories(brightless_night_light_schedule_test PRIVATE src)
    target_link_libraries(brightless_night_light_schedule_test PRIVATE Qt6::Core)
    add_test(NAME night-light-schedule COMMAND brightless_night_light_schedule_test)

    # Fake Magnification transport also exercises the Windows controller path on Linux.
    qt_add_executable(brightless_windows_night_light_test tests/windows_night_light_test.cpp
        src/nightlightcontroller.cpp src/nightlightcontroller.h src/windowsnightlight.cpp)
    target_include_directories(brightless_windows_night_light_test PRIVATE src)
    target_link_libraries(brightless_windows_night_light_test PRIVATE Qt6::Qml Qt6::Network)
    target_compile_definitions(brightless_windows_night_light_test PRIVATE BRIGHTLESS_WINDOWS_NIGHT_LIGHT BRIGHTLESS_TESTING)
    add_test(NAME windows-night-light COMMAND brightless_windows_night_light_test)
    set_tests_properties(night-light-schedule windows-night-light PROPERTIES TIMEOUT 30)

    # Fake DisplayConfig transport exercises the Windows SDR controller path on any host.
    qt_add_executable(brightless_windows_sdr_brightness_test tests/windows_sdr_brightness_test.cpp
        src/platform/windows/sdrbrightnesscontroller.cpp src/sdrbrightnesscontroller.h)
    target_include_directories(brightless_windows_sdr_brightness_test PRIVATE src)
    target_link_libraries(brightless_windows_sdr_brightness_test PRIVATE Qt6::Qml Qt6::Network)
    target_compile_definitions(brightless_windows_sdr_brightness_test PRIVATE BRIGHTLESS_WINDOWS_SDR_BRIGHTNESS BRIGHTLESS_TESTING)
    add_test(NAME windows-sdr-brightness COMMAND brightless_windows_sdr_brightness_test)
    set_tests_properties(windows-sdr-brightness PROPERTIES TIMEOUT 30)

    # Exercise the actual transport with native API calls intercepted, using SDK types on Windows.
    qt_add_executable(brightless_windows_sdr_transport_test tests/windows_sdr_transport_test.cpp
        src/platform/windows/sdrbrightness.cpp)
    target_include_directories(brightless_windows_sdr_transport_test PRIVATE src tests)
    target_link_libraries(brightless_windows_sdr_transport_test PRIVATE Qt6::Core)
    target_compile_definitions(brightless_windows_sdr_transport_test PRIVATE BRIGHTLESS_SDR_TRANSPORT_TEST)
    if(WIN32)
        target_compile_definitions(brightless_windows_sdr_transport_test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
    endif()
    add_test(NAME windows-sdr-transport COMMAND brightless_windows_sdr_transport_test)
    set_tests_properties(windows-sdr-transport PROPERTIES TIMEOUT 30)
    add_executable(brightless_macos_ddc_test tests/macos_ddc_test.cpp src/platform/macos/ddcbackend.cpp)
    target_include_directories(brightless_macos_ddc_test PRIVATE src)
    target_link_libraries(brightless_macos_ddc_test PRIVATE Qt6::Core)
    add_test(NAME macos-ddc COMMAND brightless_macos_ddc_test)
    set_tests_properties(macos-ddc PROPERTIES TIMEOUT 30)

    add_executable(brightless_model_test tests/model_test.cpp)
    target_include_directories(brightless_model_test PRIVATE src)
    add_test(NAME model COMMAND brightless_model_test)

    # Fake DDC transport; use file-based autostart to avoid the Windows Run registry in tests.
    set(test_autostart src/platform/linux/autostart.cpp)
    if(APPLE)
        set(test_autostart src/platform/macos/autostart.cpp)
    endif()
    add_executable(brightless_controller_test tests/controller_test.cpp
        src/brightlesscontroller.cpp src/brightlesscontroller.h src/settings.cpp
        src/desktopintegration.cpp src/desktopintegration.h ${test_autostart})
    target_include_directories(brightless_controller_test PRIVATE src)
    target_link_libraries(brightless_controller_test PRIVATE Qt6::Qml Qt6::Widgets)
    target_compile_definitions(brightless_controller_test PRIVATE BRIGHTLESS_TESTING)
    add_test(NAME controller COMMAND brightless_controller_test)
    add_test(NAME monitor-discovery COMMAND brightless_controller_test --monitor-discovery)
    set_tests_properties(controller monitor-discovery PROPERTIES TIMEOUT 30)
    if(WIN32)
        target_link_libraries(brightless_controller_test PRIVATE user32)
        target_compile_definitions(brightless_controller_test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0601)
        add_test(NAME windows-shortcuts COMMAND brightless_controller_test --shortcuts)
        set_tests_properties(windows-shortcuts PROPERTIES TIMEOUT 30)
    elseif(APPLE)
        target_sources(brightless_controller_test PRIVATE ${macos_lifecycle} tests/macos_events.mm)
        target_link_libraries(brightless_controller_test PRIVATE ${APPKIT_FRAMEWORK})
        add_test(NAME macos-menu-bar COMMAND brightless_controller_test --menu-bar)
        add_test(NAME macos-display-wake COMMAND brightless_controller_test --display-wake)
        set_tests_properties(macos-menu-bar macos-display-wake PROPERTIES TIMEOUT 30 ENVIRONMENT "QT_QPA_PLATFORM=cocoa")
    else()
        target_link_libraries(brightless_controller_test PRIVATE Qt6::DBus KF6::GlobalAccel KF6::StatusNotifierItem)
    endif()

    add_executable(brightless_instance_test tests/single_instance_test.cpp
        src/singleinstance.cpp src/singleinstance.h)
    target_include_directories(brightless_instance_test PRIVATE src)
    target_link_libraries(brightless_instance_test PRIVATE Qt6::Network)
    target_compile_definitions(brightless_instance_test PRIVATE BRIGHTLESS_TESTING)
    if(WIN32)
        target_link_libraries(brightless_instance_test PRIVATE user32)
        add_executable(brightless_battery_test tests/windows_battery_test.cpp src/platform/windows/battery.cpp)
        target_include_directories(brightless_battery_test PRIVATE src)
        target_link_libraries(brightless_battery_test PRIVATE Qt6::Core)
        target_compile_definitions(brightless_battery_test PRIVATE BRIGHTLESS_TESTING)
        add_test(NAME battery COMMAND brightless_battery_test)
        set_tests_properties(battery PROPERTIES TIMEOUT 30)
    elseif(APPLE)
        add_executable(brightless_battery_test tests/macos_battery_test.cpp src/platform/macos/battery.cpp)
        target_include_directories(brightless_battery_test PRIVATE src)
        target_link_libraries(brightless_battery_test PRIVATE ${IOKIT_FRAMEWORK} ${COREFOUNDATION_FRAMEWORK})
        target_compile_definitions(brightless_battery_test PRIVATE BRIGHTLESS_TESTING)
        add_test(NAME battery COMMAND brightless_battery_test)
        set_tests_properties(battery PROPERTIES TIMEOUT 30)
    endif()
    add_test(NAME single-instance COMMAND brightless_instance_test)
    add_test(NAME single-instance-parallel COMMAND brightless_instance_test --parallel)
    set_tests_properties(single-instance single-instance-parallel PROPERTIES TIMEOUT 30)

    if(APPLE)
        add_test(NAME app-smoke COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/app_smoke_test.py $<TARGET_FILE:brightless>)
        set_tests_properties(app-smoke PROPERTIES TIMEOUT 45)
    elseif(NOT WIN32)
        find_program(DBUS_RUN_SESSION dbus-run-session)
        if(DBUS_RUN_SESSION)
            add_test(NAME shortcut-validation COMMAND ${DBUS_RUN_SESSION} -- $<TARGET_FILE:brightless_controller_test> --shortcuts)
            set_tests_properties(shortcut-validation PROPERTIES TIMEOUT 30
                ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1")
            qt_add_executable(brightless_battery_test tests/battery_test.cpp src/platform/linux/battery.cpp)
            target_include_directories(brightless_battery_test PRIVATE src)
            target_link_libraries(brightless_battery_test PRIVATE Qt6::DBus)
            add_test(NAME battery COMMAND ${DBUS_RUN_SESSION} -- $<TARGET_FILE:brightless_battery_test>)
            set_tests_properties(battery PROPERTIES TIMEOUT 30)
            qt_add_executable(brightless_night_light_test tests/night_light_test.cpp
                src/nightlightcontroller.cpp src/nightlightcontroller.h)
            target_include_directories(brightless_night_light_test PRIVATE src)
            target_link_libraries(brightless_night_light_test PRIVATE Qt6::Qml Qt6::Network Qt6::DBus KF6::ConfigCore)
            add_test(NAME night-light COMMAND ${DBUS_RUN_SESSION} -- $<TARGET_FILE:brightless_night_light_test>)
            set_tests_properties(night-light PROPERTIES TIMEOUT 30)
            add_test(NAME app-smoke COMMAND ${DBUS_RUN_SESSION} -- ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/app_smoke_test.py $<TARGET_FILE:brightless>)
            set_tests_properties(app-smoke PROPERTIES TIMEOUT 45)
        endif()
        add_executable(brightless_sdr_brightness_test tests/sdr_brightness_test.cpp
            src/sdrbrightnesscontroller.cpp src/sdrbrightnesscontroller.h)
        target_include_directories(brightless_sdr_brightness_test PRIVATE src)
        target_link_libraries(brightless_sdr_brightness_test PRIVATE Qt6::Qml KF6::Screen)
        add_test(NAME sdr-brightness COMMAND brightless_sdr_brightness_test)
        set_tests_properties(sdr-brightness PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77)
    endif()
endif()
