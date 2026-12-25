# d2_wifi_stash_record_test  what a guest's commands may change in its shared stash, and the check of a stash that came back (WifiStash.h).
if(D2_WIFI_PLAY)
    set(_w_dir "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix")
    add_executable(d2_wifi_stash_record_test EXCLUDE_FROM_ALL
        "${_w_dir}/Tests/WifiStashRecordTest.cpp"
        "${_w_dir}/WifiStash.cpp"
        "${_w_dir}/WifiNote.cpp"
        "${_w_dir}/WifiFrameFile.cpp"
        "${_w_dir}/WifiBundle.cpp"
        "${_w_dir}/StashFile.cpp"
        "${_w_dir}/PhoneSetupFiles.cpp"
        "${_w_dir}/ModLibrary.cpp"
        $<TARGET_OBJECTS:d2_win32posix_kernel>)
    d2_win32posix_setup(d2_wifi_stash_record_test)
    target_compile_options(d2_wifi_stash_record_test PRIVATE -ffunction-sections -fdata-sections)
    target_link_libraries(d2_wifi_stash_record_test PRIVATE -Wl,--gc-sections Threads::Threads ${CMAKE_DL_LIBS})
    d2_add_test(d2_wifi_stash_record_test d2_wifi_stash_record_test)
endif()

# d2_shared_stash_test  the shared stash on the real server of d2_save_load_test, with the game's tables; without them it says it skipped.
if(TARGET d2_save_load_objs)
    add_executable(d2_shared_stash_test EXCLUDE_FROM_ALL
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Tests/SharedStashTest.cpp"
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/ItemTables.cpp"
        "${CMAKE_SOURCE_DIR}/3rdparty/modernstubs/crashy_posix.cpp"
        $<TARGET_OBJECTS:d2_save_load_objs>
        $<TARGET_OBJECTS:d2_win32posix_kernel>
        $<TARGET_OBJECTS:d2_save_load_headless>)
    d2_modern_game_setup(d2_shared_stash_test)
    target_compile_options(d2_shared_stash_test PRIVATE -UD2_WIFI_PLAY)
    target_link_libraries(d2_shared_stash_test PRIVATE Threads::Threads ${CMAKE_DL_LIBS} m)
    d2_add_test(d2_shared_stash_test d2_shared_stash_test DATA SKIP_REGULAR_EXPRESSION "SKIP:")
endif()

# d2_wifi_stash_game_test  the shared stashes of a host and its guests in whole games, each file against what its owner did (WifiServerBed.h).
# Linked as d2_wifi_server_test (p6.cmake).
if(TARGET d2_wifi_server_test)
    add_executable(d2_wifi_stash_game_test EXCLUDE_FROM_ALL
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Tests/WifiStashGameTest.cpp"
        "${CMAKE_SOURCE_DIR}/Source/D2Game/Game/Server.cpp"
        ${_p6_objects} $<TARGET_OBJECTS:d2_wifi_server_wires> $<TARGET_OBJECTS:d2_stack_test_main_obj>
        $<TARGET_OBJECTS:d2_uni_objs> $<TARGET_OBJECTS:d2_win32posix_kernel>
        ${_posix_rest_objs} $<TARGET_OBJECTS:d2_modern_link_deps> ${_media_objs} ${_ogl_objs})
    d2_modern_game_setup(d2_wifi_stash_game_test)
    target_compile_definitions(d2_wifi_stash_game_test PRIVATE D2_WIFI_KILL_POINTS=1)
    target_link_libraries(d2_wifi_stash_game_test PRIVATE SDL3::SDL3 OpenGL::GL OpenGL::GLU Threads::Threads ${CMAKE_DL_LIBS} m d2_mbedtls
        -Wl,--wrap=_ZN6D2Game6PLAYER11SharedStash8TakePairEP9SGAMEDATAP10D2UnitStrcPNS1_4PairEPN9StashWire4TextE
        -Wl,--wrap=_ZN10Win32Posix4Wifi4Host6CommitESt6vectorINS0_5TakenESaIS3_EE
        -Wl,--wrap=_ZN10Win32Posix5Check9CheckSaveEPKhmRKNS0_10ItemTablesENS0_3WayEPNS0_9SaveFactsEPNS0_5FaultE)
    set_target_properties(d2_wifi_stash_game_test PROPERTIES BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN" ENABLE_EXPORTS ON)
    add_dependencies(d2_tests d2_wifi_stash_game_test)
    foreach(_part both eight not_taken closed named hostile hostile2 trade trade_host_dies death dishonest locked classic not_shown not_shown_changed body body_host body_dead body_dead_host bodies bodies_host
            too_large too_large_join too_large_trade too_large_accept too_large_ground too_large_stash too_large_bought too_large_fits too_large_goes)
        add_test(NAME d2_wifi_stash_game_test_${_part} COMMAND unshare -rn "$<TARGET_FILE:d2_wifi_stash_game_test>" ${_part}
            "${REDIVIVUS_TEST_DATA_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/wifi_stash_game_test")
        set_tests_properties(d2_wifi_stash_game_test_${_part} PROPERTIES LABELS data SKIP_REGULAR_EXPRESSION "SKIP:" TIMEOUT 300)
    endforeach()
endif()
