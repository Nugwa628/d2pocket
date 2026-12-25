# The gate (P5) and the real saving part (P7) together: two phones as two processes, in a network of their own.
if(D2_WIFI_PLAY AND D2_LINUX_MODERN AND NOT CMAKE_HOST_WIN32)
    set(_joint_dir "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix")
    find_program(_d2_unshare unshare)
    if(NOT _d2_unshare)
        message(FATAL_ERROR "d2_wifi_joint_test needs unshare (util-linux): it runs in a network of its own")
    endif()
    add_executable(d2_wifi_joint_test EXCLUDE_FROM_ALL "${_joint_dir}/Tests/WifiJointTest.cpp"
        "${_joint_dir}/WifiHost.cpp"
        "${_joint_dir}/WifiGuest.cpp"
        "${_joint_dir}/WifiLine.cpp"
        "${_joint_dir}/WifiPace.cpp"
        "${_joint_dir}/WifiPin.cpp"
        "${_joint_dir}/WifiTls.cpp"
        "${_joint_dir}/WifiStream.cpp"
        "${_joint_dir}/WifiWire.cpp"
        "${_joint_dir}/WifiBundle.cpp"
        "${_joint_dir}/WifiSaves.cpp"
        "${_joint_dir}/WifiStash.cpp"
        "${_joint_dir}/StashFile.cpp"
        "${_joint_dir}/WifiFrameFile.cpp"
        "${_joint_dir}/WifiNote.cpp"
        "${_joint_dir}/SaveCheck.cpp"
        "${_joint_dir}/ItemCheck.cpp"
        "${_joint_dir}/ItemTables.cpp"
        "${_joint_dir}/PhoneSetupFiles.cpp"
        "${_joint_dir}/PhoneSetupSaves.cpp"
        "${_joint_dir}/PhoneSetupWords.cpp"
        "${_joint_dir}/ModLibrary.cpp"
        $<TARGET_OBJECTS:d2_wifi_stream_game>
        $<TARGET_OBJECTS:d2_win32posix_kernel>)
    d2_win32posix_setup(d2_wifi_joint_test)
    target_compile_options(d2_wifi_joint_test PRIVATE -ffunction-sections -fdata-sections)
    target_link_options(d2_wifi_joint_test PRIVATE "-Wl,--wrap=_ZN10Win32Posix4Wifi9HostSaves6JoinedEiRKNS0_5OwnerERKNS0_6BundleERKNS0_6SecretE")
    target_compile_definitions(d2_wifi_joint_test PRIVATE D2_WIFI_GATE_SAVES=1)
    target_link_libraries(d2_wifi_joint_test PRIVATE d2_mbedtls d2_mbedtls_headers -Wl,--gc-sections Threads::Threads ${CMAKE_DL_LIBS})
    add_dependencies(d2_tests d2_wifi_joint_test)
    add_test(NAME d2_wifi_joint_test COMMAND "${_d2_unshare}" -rn "$<TARGET_FILE:d2_wifi_joint_test>")
    set_tests_properties(d2_wifi_joint_test PROPERTIES LABELS unit RUN_SERIAL TRUE)  # its time limits need a disk that answers
endif()
