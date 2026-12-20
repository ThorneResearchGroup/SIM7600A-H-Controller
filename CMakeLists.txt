cmake_minimum_required(VERSION 3.16)
project(sim7600-messenger VERSION 2.0.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(SIM7600_COVERAGE "Instrument non-UI code for gcov" OFF)
option(SIM7600_SANITIZERS "Build tests with ASan and UBSan" OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(GTK4 REQUIRED IMPORTED_TARGET gtk4)
pkg_check_modules(SQLITE3 REQUIRED IMPORTED_TARGET sqlite3)
pkg_check_modules(ALSA REQUIRED IMPORTED_TARGET alsa)
pkg_check_modules(PULSE REQUIRED IMPORTED_TARGET libpulse libpulse-simple)
pkg_check_modules(GSTREAMER REQUIRED IMPORTED_TARGET gstreamer-1.0 gstreamer-app-1.0)
pkg_check_modules(CMOCKA REQUIRED IMPORTED_TARGET cmocka)
pkg_check_modules(OSMOGSM REQUIRED IMPORTED_TARGET libosmogsm)
pkg_check_modules(LIBGPS REQUIRED IMPORTED_TARGET libgps)
pkg_check_modules(LIBCURL REQUIRED IMPORTED_TARGET libcurl)
pkg_check_modules(GIO REQUIRED IMPORTED_TARGET gio-2.0)
pkg_check_modules(MMGLIB REQUIRED IMPORTED_TARGET mm-glib)
pkg_check_modules(GNUTLS REQUIRED IMPORTED_TARGET gnutls)

add_library(sim7600_warnings INTERFACE)
target_compile_options(sim7600_warnings INTERFACE
    -Wall -Wextra -Wpedantic -Werror -Wshadow -Wformat=2 -Wvla
    $<$<C_COMPILER_ID:Clang>:-Wno-format-nonliteral>)

set(SIM_CORE_SOURCES
    src/core/alloc.c
    src/core/str.c
    src/core/text.c
    src/core/config.c
    src/core/log.c
    src/core/store.c
    src/core/wav.c
    src/core/gsm7.c
    src/core/pdu.c
    src/core/mms.c
    src/core/sms.c
    src/core/at.c
    src/core/ports.c
    src/core/usb_cycle.c
    src/core/mm.c
    src/core/cli.c
    src/core/modem_field.c
    src/core/modem_caps.c
    src/core/modem_pin.c
    src/core/modem_call.c
    src/core/modem_phonebook.c
    src/core/modem_notify.c
    src/core/modem_pcm.c
    src/core/modem_audio.c
    src/core/modem_data.c
    src/core/modem_gps.c
    src/core/modem_ussd.c
    src/core/modem_http.c
    src/core/modem_cmgs.c
    src/core/modem_ftp.c
    src/core/modem_mail.c
    src/core/modem_socket.c
    src/core/modem_status.c
    src/core/modem_radio.c
    src/core/modem_carrier.c
    src/core/session_script.c
    src/core/session_drive.c
    src/core/session_http.c
    src/core/session_call.c
    src/core/session_mms.c
    src/core/session_sms.c
    src/core/session_at.c
    src/core/session_connect.c
    src/core/chime.c
    src/core/feature_hooks.c
    src/core/messengerd.c
    src/core/dbus_service.c
    src/core/dbus_client.c
    src/core/remote_gate/remote_gate.c
    src/core/call_owner/call_owner.c
)

function(sim7600_instrument target)
    if(SIM7600_COVERAGE)
        target_compile_options(${target} PRIVATE -fprofile-arcs -ftest-coverage -fno-omit-frame-pointer)
        target_link_options(${target} PUBLIC -fprofile-arcs -ftest-coverage)
    endif()
    if(SIM7600_SANITIZERS)
        target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(${target} PUBLIC -fsanitize=address,undefined)
    endif()
endfunction()

add_library(sim7600_core STATIC ${SIM_CORE_SOURCES})
target_include_directories(sim7600_core PUBLIC include)
target_compile_definitions(sim7600_core PUBLIC "SIM7600_USB_CYCLE_HELPER=\"/usr/local/libexec/sim7600-usb-cycle\"")
target_link_libraries(sim7600_core PUBLIC sim7600_warnings PkgConfig::SQLITE3 PkgConfig::OSMOGSM PkgConfig::LIBGPS PkgConfig::LIBCURL PkgConfig::GIO PkgConfig::MMGLIB m)
sim7600_instrument(sim7600_core)

add_library(sim7600_platform STATIC
    src/platform/posix_clock.c
    src/platform/posix_serial.c
    src/platform/posix_files.c
    src/platform/posix_spawn.c
    src/platform/posix_audio_devices.c
    src/platform/posix_capture.c
    src/platform/posix_headset.c
    src/platform/posix_pcm.c
    src/platform/posix_wav.c
    src/platform/posix_gnss.c
    src/platform/posix_init.c)
target_link_libraries(sim7600_platform PUBLIC sim7600_core PkgConfig::ALSA PkgConfig::PULSE PkgConfig::GSTREAMER)
sim7600_instrument(sim7600_platform)

enable_testing()

add_executable(test_foundation
    tests/test_foundation.c
    tests/foundation_fake.c
    tests/test_strings.c
    tests/test_text.c
    tests/test_config_and_log.c
    tests/test_pdu_and_sms.c
    tests/test_foundation_plan_gaps.c
    tests/test_store.c
    tests/test_foundation_branch_cover.c
    tests/test_foundation_store_edges.c
    tests/test_same_number.c
    tests/test_voicemail_wav.c
    tests/test_chime_and_audio_default.c
    tests/test_mms_picture.c
    tests/test_mms_send.c)
target_link_libraries(test_foundation PRIVATE sim7600_core PkgConfig::CMOCKA)
add_test(NAME test_foundation COMMAND test_foundation)

add_executable(test_at tests/test_at.c)
target_link_libraries(test_at PRIVATE sim7600_core PkgConfig::CMOCKA)
add_test(NAME test_at COMMAND test_at)

add_executable(test_ports tests/test_ports.c)
target_link_libraries(test_ports PRIVATE sim7600_core PkgConfig::CMOCKA)
add_test(NAME test_ports COMMAND test_ports)

add_executable(test_mm tests/test_mm.c)
target_link_libraries(test_mm PRIVATE sim7600_core PkgConfig::CMOCKA)
add_test(NAME test_mm COMMAND test_mm)

add_executable(test_cli tests/test_cli.c)
target_link_libraries(test_cli PRIVATE sim7600_core PkgConfig::CMOCKA)
add_test(NAME test_cli COMMAND test_cli)

add_executable(test_modem tests/test_modem.c)
target_link_libraries(test_modem PRIVATE sim7600_core PkgConfig::CMOCKA)
add_test(NAME test_modem COMMAND test_modem)

add_executable(test_session
    tests/test_session.c
    tests/session_fake.c
    tests/test_session_sms.c
    tests/test_session_plan_gaps.c
    tests/test_session_nmea.c
    tests/test_session_inhibit.c
    tests/test_session_mms.c
    tests/test_session_call.c
    tests/test_session_fizz.c)
target_link_libraries(test_session PRIVATE sim7600_core PkgConfig::CMOCKA)
add_test(NAME test_session COMMAND test_session)

add_executable(test_platform tests/test_platform.c)
target_link_libraries(test_platform PRIVATE sim7600_platform PkgConfig::CMOCKA)
target_include_directories(test_platform PRIVATE src/platform)
target_link_options(test_platform PRIVATE
    -Wl,--wrap=snd_pcm_open
    -Wl,--wrap=snd_pcm_set_params
    -Wl,--wrap=snd_pcm_writei
    -Wl,--wrap=snd_pcm_readi
    -Wl,--wrap=snd_pcm_close
    -Wl,--wrap=pa_context_connect
    -Wl,--wrap=gst_element_set_state)
add_test(NAME test_platform COMMAND test_platform)

file(GLOB SIM_UI_EXTRA CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/extra/*.c")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/messengerd_main.c"
    "#include \"sim7600/session.h\"\nint main(int argc, char **argv){return messengerd_main(argc, argv);}\n")

add_executable(sim7600-messengerd "${CMAKE_CURRENT_BINARY_DIR}/messengerd_main.c" src/core/remote_listen/remote_listen.c)
target_link_libraries(sim7600-messengerd PRIVATE -Wl,--whole-archive sim7600_platform -Wl,--no-whole-archive PkgConfig::GNUTLS)
sim7600_instrument(sim7600-messengerd)

add_executable(sim7600-messenger
    src/ui/main.c
    ${SIM_UI_EXTRA}
    src/ui/app_widgets.c
    src/ui/app_request.c
    src/ui/app_chat.c
    src/ui/app_photo.c
    src/ui/app_call.c
    src/ui/app_contacts.c
    src/ui/app_forward.c
    src/ui/app_data.c
    src/ui/app_gps.c
    src/ui/app_ussd.c
    src/ui/app_socket.c
    src/ui/app_http.c
    src/ui/app_ftp.c
    src/ui/app_mail.c
    src/ui/app_settings.c
    src/ui/app_shell.c
    src/ui/connect_choice/connect_choice.c
    src/ui/main_gate/main_gate.c
    src/ui/tray/tray.c)
target_link_libraries(sim7600-messenger PRIVATE sim7600_platform PkgConfig::GTK4)
target_compile_options(sim7600-messenger PRIVATE -Wno-cast-function-type)
sim7600_instrument(sim7600-messenger)

function(sim7600_sanitize target)
    if(SIM7600_SANITIZERS)
        target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(${target} PRIVATE -fsanitize=address,undefined)
    endif()
endfunction()

set(SIM_CLIENT_CORE
    src/core/alloc.c
    src/core/str.c
    src/core/text.c
    src/core/config.c
    src/core/dbus_client.c
    src/core/remote_gate/remote_gate.c
    src/core/pdu.c
    src/core/gsm7.c
    src/core/modem_field.c
    src/core/modem_radio.c
    src/core/modem_ftp.c
    src/core/modem_http.c
    src/core/modem_socket.c
    src/core/modem_notify.c
    src/core/cli.c
    src/core/chime.c)

add_executable(sim7600-messenger-client
    src/ui/client_main/client_main.c
    src/ui/client_audio/client_audio.c
    ${SIM_CLIENT_CORE}
    ${SIM_UI_EXTRA}
    src/ui/app_widgets.c
    src/ui/app_request.c
    src/ui/app_chat.c
    src/ui/app_photo.c
    src/ui/app_call.c
    src/ui/app_contacts.c
    src/ui/app_forward.c
    src/ui/app_data.c
    src/ui/app_gps.c
    src/ui/app_ussd.c
    src/ui/app_socket.c
    src/ui/app_http.c
    src/ui/app_ftp.c
    src/ui/app_mail.c
    src/ui/app_settings.c
    src/ui/app_shell.c
    src/ui/connect_choice/connect_choice.c
    src/ui/main_gate/main_gate.c
    src/ui/tray/tray.c)
target_include_directories(sim7600-messenger-client PRIVATE include src/ui src/core)
target_compile_options(sim7600-messenger-client PRIVATE
    -Wno-cast-function-type -ffunction-sections -fdata-sections)
target_link_options(sim7600-messenger-client PRIVATE -Wl,--gc-sections -Wl,--as-needed)
target_link_libraries(sim7600-messenger-client PRIVATE sim7600_warnings PkgConfig::GTK4 PkgConfig::GSTREAMER m)
sim7600_sanitize(sim7600-messenger-client)

add_executable(test_client_link
    tests/test_client_link.c
    src/ui/client_audio/client_audio.c
    src/core/gsm7.c
    src/core/text.c
    src/core/str.c
    src/core/chime.c)
target_include_directories(test_client_link PRIVATE include)
target_compile_options(test_client_link PRIVATE -ffunction-sections -fdata-sections)
target_link_options(test_client_link PRIVATE -Wl,--gc-sections -Wl,--as-needed)
target_link_libraries(test_client_link PRIVATE sim7600_warnings PkgConfig::GSTREAMER m)
sim7600_sanitize(test_client_link)
add_test(NAME test_client_link COMMAND test_client_link)

add_executable(test_photo_row tests/test_photo_row.c src/ui/app_photo.c src/ui/app_request.c)
target_include_directories(test_photo_row PRIVATE src/ui)
target_link_libraries(test_photo_row PRIVATE -Wl,--whole-archive sim7600_platform -Wl,--no-whole-archive PkgConfig::GTK4)
target_compile_options(test_photo_row PRIVATE -Wno-cast-function-type)
sim7600_instrument(test_photo_row)
add_test(NAME test_photo_row COMMAND test_photo_row)

add_executable(test_single_window
    tests/test_single_window.c
    ${SIM_UI_EXTRA}
    src/ui/app_widgets.c
    src/ui/app_request.c
    src/ui/app_chat.c
    src/ui/app_photo.c
    src/ui/app_call.c
    src/ui/app_contacts.c
    src/ui/app_forward.c
    src/ui/app_data.c
    src/ui/app_gps.c
    src/ui/app_ussd.c
    src/ui/app_socket.c
    src/ui/app_http.c
    src/ui/app_ftp.c
    src/ui/app_mail.c
    src/ui/app_settings.c
    src/ui/app_shell.c
    src/ui/connect_choice/connect_choice.c
    src/ui/tray/tray.c)
target_include_directories(test_single_window PRIVATE src/ui)
target_link_libraries(test_single_window PRIVATE sim7600_platform PkgConfig::GTK4)
target_compile_options(test_single_window PRIVATE -Wno-cast-function-type)
sim7600_instrument(test_single_window)
add_test(NAME test_single_window COMMAND test_single_window)

add_executable(test_tray tests/test_tray.c src/ui/tray/tray.c)
target_link_libraries(test_tray PRIVATE sim7600_warnings PkgConfig::GIO)
sim7600_instrument(test_tray)
add_test(NAME test_tray COMMAND test_tray)

add_executable(test_dbus tests/test_dbus.c tests/session_fake.c)
target_include_directories(test_dbus PRIVATE src/core)
target_link_libraries(test_dbus PRIVATE -Wl,--whole-archive sim7600_platform -Wl,--no-whole-archive PkgConfig::CMOCKA)
sim7600_instrument(test_dbus)
add_test(NAME test_dbus COMMAND test_dbus)

add_executable(test_main_gate tests/test_main_gate.c src/ui/main_gate/main_gate.c)
target_include_directories(test_main_gate PRIVATE src/ui)
target_link_libraries(test_main_gate PRIVATE sim7600_warnings PkgConfig::CMOCKA)
sim7600_instrument(test_main_gate)
add_test(NAME test_main_gate COMMAND test_main_gate)

add_executable(test_dbus_remote tests/test_dbus_remote.c tests/session_fake.c src/core/remote_listen/remote_listen.c)
target_include_directories(test_dbus_remote PRIVATE src/core)
target_link_libraries(test_dbus_remote PRIVATE -Wl,--whole-archive sim7600_platform -Wl,--no-whole-archive PkgConfig::CMOCKA PkgConfig::GNUTLS)
target_link_options(test_dbus_remote PRIVATE -Wl,--wrap=alerts_play)
sim7600_instrument(test_dbus_remote)
add_test(NAME test_dbus_remote COMMAND test_dbus_remote)

add_executable(sim7600-usb-cycle src/usb_cycle_main.c)
target_link_libraries(sim7600-usb-cycle PRIVATE sim7600_platform)
sim7600_instrument(sim7600-usb-cycle)

include(GNUInstallDirs)
install(TARGETS sim7600-messenger sim7600-messengerd RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(TARGETS sim7600-usb-cycle RUNTIME DESTINATION ${CMAKE_INSTALL_LIBEXECDIR})
install(FILES data/sim7600-usb-cycle.sudoers
    DESTINATION /etc/sudoers.d
    RENAME sim7600-usb-cycle
    PERMISSIONS OWNER_READ GROUP_READ)
install(FILES data/sim7600-messengerd.service DESTINATION lib/systemd/system)
install(FILES data/sim7600-messenger.sysusers DESTINATION lib/sysusers.d RENAME sim7600-messenger.conf)
install(FILES data/org.thorne.sim7600.Messenger.conf DESTINATION share/dbus-1/system.d)
install(FILES data/sim7600-messenger.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/data/voicemail-greeting.wav")
    install(FILES data/voicemail-greeting.wav DESTINATION ${CMAKE_INSTALL_DATADIR}/sim7600-messenger)
endif()
install(FILES data/icons/hicolor/scalable/apps/sim7600-messenger.svg
    DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
