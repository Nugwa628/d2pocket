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
