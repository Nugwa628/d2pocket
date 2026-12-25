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
