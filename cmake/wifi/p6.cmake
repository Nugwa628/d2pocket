target_sources(d2_safe_write_test PRIVATE "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Tests/SafeWriteNoWifi.cpp")

# d2_old_saves_test  characters of the two oldest formats, whole and cut off at every byte, in d2_save_load_test.
if(TARGET d2_save_load_test)
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND)
        add_test(NAME d2_old_saves_test COMMAND Python3::Interpreter -B "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Tests/old_saves.py"
            "$<TARGET_FILE:d2_save_load_test>" "${REDIVIVUS_TEST_DATA_DIR}")
        set_tests_properties(d2_old_saves_test PROPERTIES LABELS data SKIP_REGULAR_EXPRESSION "SKIP:" TIMEOUT 300)
    endif()
endif()

# d2_wifi_server_test  the host's real server, gate and saves with up to eight players, every item counted (WifiServerBed.h). Linked
# as d2_stack_test; Server.cpp again, for the moments at which the host can die (WifiKill.h).
if(D2_WIFI_PLAY AND TARGET d2_modern)
    set(_p6_objects $<FILTER:$<TARGET_OBJECTS:d2_modern_objs>,EXCLUDE,/D2Game/Game/Server\\.cpp\\.>)
    add_library(d2_wifi_server_wires OBJECT EXCLUDE_FROM_ALL "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Tests/WifiServerWires.cpp")
    d2_win32posix_setup(d2_wifi_server_wires)
    add_executable(d2_wifi_server_test EXCLUDE_FROM_ALL
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Tests/WifiServerTest.cpp"
        "${CMAKE_SOURCE_DIR}/Source/D2Game/Game/Server.cpp"
        ${_p6_objects} $<TARGET_OBJECTS:d2_wifi_server_wires> $<TARGET_OBJECTS:d2_stack_test_main_obj>
        $<TARGET_OBJECTS:d2_uni_objs> $<TARGET_OBJECTS:d2_win32posix_kernel>
        ${_posix_rest_objs} $<TARGET_OBJECTS:d2_modern_link_deps> ${_media_objs} ${_ogl_objs})
    d2_modern_game_setup(d2_wifi_server_test)
    target_compile_definitions(d2_wifi_server_test PRIVATE D2_WIFI_KILL_POINTS=1)
    target_link_libraries(d2_wifi_server_test PRIVATE SDL3::SDL3 OpenGL::GL OpenGL::GLU Threads::Threads ${CMAKE_DL_LIBS} m d2_mbedtls
        -Wl,--wrap=_ZN10Win32Posix4Wifi4Host11TakeArrivalEv
        -Wl,--wrap=_ZN10Win32Posix4Wifi4Host6CommitESt6vectorINS0_5TakenESaIS3_EE)
    set_target_properties(d2_wifi_server_test PROPERTIES BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN" ENABLE_EXPORTS ON)
    add_dependencies(d2_tests d2_wifi_server_test)
    foreach(_part quit killed frozen removed fault end host_killed home no_personal refused refused_host eight host_dies stands again cut early early_all full full_open overlap stray_page deaf away
            too_large leave_dies stands_end flooded flooded_2 refused_frame trades trades_2
            states states_2 states_3 states_4 states_5 states_6 states_hardcore states_classic every_item)
        add_test(NAME d2_wifi_server_test_${_part} COMMAND unshare -rn "$<TARGET_FILE:d2_wifi_server_test>" ${_part}
            "${REDIVIVUS_TEST_DATA_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/wifi_server_test")
        set_tests_properties(d2_wifi_server_test_${_part} PROPERTIES LABELS data SKIP_REGULAR_EXPRESSION "SKIP:" TIMEOUT 300)
    endforeach()
endif()
