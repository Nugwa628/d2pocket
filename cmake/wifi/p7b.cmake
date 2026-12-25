# The setup page and the saves of Wi-Fi games.
#   d2_phone_setup_wifi_test  the page beside a second process that hosts, plays as a guest or keeps "Join again" open; kept saves,
#                             pairs put aside, notes. Real files, made characters, only this machine
if(D2_WIFI_PLAY AND TARGET d2_phone_setup_test)
    set(_p7b_dir "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix")
    set(_p7b_saves
        "${_p7b_dir}/WifiSaves.cpp"
        "${_p7b_dir}/WifiStash.cpp"
        "${_p7b_dir}/WifiFrameFile.cpp"
        "${_p7b_dir}/WifiNote.cpp"
        "${_p7b_dir}/WifiBundle.cpp"
        "${_p7b_dir}/SaveCheck.cpp"
        "${_p7b_dir}/ItemCheck.cpp"
        "${_p7b_dir}/ItemTables.cpp")

    add_executable(d2_phone_setup_wifi_test EXCLUDE_FROM_ALL
        "${_p7b_dir}/Tests/PhoneSetupWifiTest.cpp"
        "${_p7b_dir}/PhoneSetupServer.cpp"
        "${_p7b_dir}/PhoneSetupServerMods.cpp"
        "${_p7b_dir}/PhoneSetupFiles.cpp"
        "${_p7b_dir}/PhoneSetupPage.cpp"
        "${_p7b_dir}/PhoneSetupSaves.cpp"
        "${_p7b_dir}/PhoneSetupWords.cpp"
        "${_p7b_dir}/ModLibrary.cpp"
        "${_p7b_dir}/StashFile.cpp"
        ${_p7b_saves}
        $<TARGET_OBJECTS:d2_win32posix_kernel>)
    d2_win32posix_setup(d2_phone_setup_wifi_test)
    foreach(_part hosting guest again busy kept frame spelling aside copies copiesrefused copiesofmod copiesask copieskilled copiessmall copiesmany notes other unread broken words starts page)
        d2_add_test(d2_phone_setup_wifi_test_${_part} d2_phone_setup_wifi_test ARGS ${_part})
    endforeach()

    # They have the server, which asks the saving part.
    foreach(_t d2_phone_setup_test d2_phone_setup_folder_test)
        target_sources(${_t} PRIVATE ${_p7b_saves} "${_p7b_dir}/WifiDevice.cpp" "${_p7b_dir}/Tests/PhoneSetupNoTables.cpp")
    endforeach()
    foreach(_t d2_phone_setup_wifi_test d2_phone_setup_test d2_phone_setup_folder_test)
        target_compile_options(${_t} PRIVATE -ffunction-sections -fdata-sections)
        target_link_libraries(${_t} PRIVATE -Wl,--gc-sections Threads::Threads ${CMAKE_DL_LIBS})
    endforeach()
endif()
