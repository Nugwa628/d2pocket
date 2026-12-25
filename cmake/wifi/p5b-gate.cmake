# The gate (P5) as a whole: host and guest over the loopback, with stand-ins for the saves, the search and the game.
if(D2_WIFI_PLAY AND D2_LINUX_MODERN AND NOT CMAKE_HOST_WIN32)
    set(_gate_dir "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix")
    foreach(_test d2_uni_test d2_user_test)
        if(TARGET ${_test})
            target_sources(${_test} PRIVATE "${_gate_dir}/Tests/WifiNoArchives.cpp")
        endif()
    endforeach()
    if(TARGET d2_save_check_real_test)
        target_link_libraries(d2_save_check_real_test PRIVATE d2_mbedtls)
    endif()
    get_source_file_property(_version "${_gate_dir}/WifiGate.cpp" COMPILE_DEFINITIONS)
    set_source_files_properties("${_gate_dir}/Tests/WifiGateTest.cpp" PROPERTIES COMPILE_DEFINITIONS "${_version}")

    find_program(_d2_unshare unshare)
    if(NOT _d2_unshare)
        message(FATAL_ERROR "d2_wifi_gate_test needs unshare (util-linux): it runs in a network of its own")
    endif()

    set(_whole_gate
        "${_gate_dir}/WifiGate.cpp"
        "${_gate_dir}/WifiHost.cpp"
        "${_gate_dir}/WifiGuest.cpp"
        "${_gate_dir}/WifiLine.cpp"
        "${_gate_dir}/WifiPace.cpp"
        "${_gate_dir}/WifiPin.cpp"
        "${_gate_dir}/WifiTls.cpp"
        "${_gate_dir}/WifiStream.cpp"
        "${_gate_dir}/WifiWire.cpp"
        "${_gate_dir}/WifiBundle.cpp"
        "${_gate_dir}/PhoneSetupFiles.cpp"
        $<TARGET_OBJECTS:d2_wifi_stream_game>
        $<TARGET_OBJECTS:d2_win32posix_kernel>)
    function(_whole_gate_program _name)
        add_executable(${_name} EXCLUDE_FROM_ALL ${ARGN} ${_whole_gate})
        d2_win32posix_setup(${_name})
        target_compile_options(${_name} PRIVATE -ffunction-sections -fdata-sections)
        if(ARGV1 MATCHES "WifiGateTest")
            target_link_options(${_name} PRIVATE "-Wl,--wrap=_ZN10Win32Posix4Wifi3Tls7Channel9HandshakeEv,--wrap=_ZN10Win32Posix4Wifi3Tls7Channel7ForHostENS1_8HostSideERNS1_2IoENS1_6LimitsE,--wrap=mbedtls_ssl_handshake_step,--wrap=calloc")
        endif()
        target_link_libraries(${_name} PRIVATE d2_mbedtls d2_mbedtls_headers -Wl,--gc-sections Threads::Threads ${CMAKE_DL_LIBS})
        add_dependencies(d2_tests ${_name})
    endfunction()
    function(_gate_group _name)
        add_test(NAME ${_name} COMMAND "${_d2_unshare}" -rn "$<TARGET_FILE:d2_wifi_gate_test>" ${ARGN})
        set_tests_properties(${_name} PROPERTIES LABELS unit)
    endfunction()

    _whole_gate_program(d2_wifi_gate_test "${_gate_dir}/Tests/WifiGateTest.cpp")
    # The same with the real search instead of its stand-in.
    _whole_gate_program(d2_wifi_gate_find_test "${_gate_dir}/Tests/WifiGateTest.cpp" "${_gate_dir}/WifiFind.cpp")
    target_compile_definitions(d2_wifi_gate_find_test PRIVATE D2_WIFI_GATE_FINDS=1)
    add_test(NAME d2_wifi_gate_find_test COMMAND "${_d2_unshare}" -rn "$<TARGET_FILE:d2_wifi_gate_find_test>" found)
    set_tests_properties(d2_wifi_gate_find_test PROPERTIES LABELS unit)
    add_test(NAME d2_wifi_gate_find_test_nothingopen COMMAND "${_d2_unshare}" -rn "$<TARGET_FILE:d2_wifi_gate_find_test>" nothingopen)
    set_tests_properties(d2_wifi_gate_find_test_nothingopen PROPERTIES LABELS unit)
    foreach(_group ready play one asks verdicts rules joins other pin once network ports there many between newpin endmeanwhile eight back collect unconfirmed forged players doors pause edges end after order silence saving largeafter dies faults slow
            waits checks oneask oneno lasttry lasttries listens late nottaken nomemory commit later refused again repeats report empty endless meanwhile othergame
            cantload strangeends floodend floodgone brokenstep seatstates guestaway askflood freemoves)
        _gate_group(d2_wifi_gate_test_${_group} ${_group})
    endforeach()
    _gate_group(d2_wifi_gate_test_brokenmemory brokenmemory 0/197)  # of ten thousand places; without a part it takes them all
    # The messages as kill points (WifiKill.h): the program says each of them into its log, the test reads it.
    _whole_gate_program(d2_wifi_gate_points_test "${_gate_dir}/Tests/WifiGateTest.cpp")
    target_compile_definitions(d2_wifi_gate_points_test PRIVATE D2_WIFI_KILL_POINTS=1)
    add_test(NAME d2_wifi_gate_points_test COMMAND "${_d2_unshare}" -rn "$<TARGET_FILE:d2_wifi_gate_points_test>" points)
    set_tests_properties(d2_wifi_gate_points_test PROPERTIES LABELS unit ENVIRONMENT "D2_WIFI_KILL=count:${CMAKE_CURRENT_BINARY_DIR}")
    foreach(_part RANGE 7)
        _gate_group(d2_wifi_gate_test_cut${_part} cut ${_part}/8)
    endforeach()
    # These two measure time.
    foreach(_group flood delay)
        _gate_group(d2_wifi_gate_test_${_group} ${_group})
        set_tests_properties(d2_wifi_gate_test_${_group} PROPERTIES RUN_SERIAL TRUE)
    endforeach()

    if(REDIVIVUS_CHECKED STREQUAL "asan")
        _whole_gate_program(d2_wifi_half_fuzz "${_gate_dir}/Tests/WifiHalfFuzz.cpp")
        target_compile_options(d2_wifi_half_fuzz PRIVATE -fsanitize=fuzzer-no-link)
        target_link_libraries(d2_wifi_half_fuzz PRIVATE -fsanitize=fuzzer)
        add_test(NAME d2_wifi_half_fuzz COMMAND "${_d2_unshare}" -rn "$<TARGET_FILE:d2_wifi_half_fuzz>" -runs=800 -seed=1 -max_len=600 -len_control=0 -rss_limit_mb=2048 -close_fd_mask=2)
        set_tests_properties(d2_wifi_half_fuzz PROPERTIES LABELS unit ENVIRONMENT "UBSAN_OPTIONS=halt_on_error=1")
    endif()
endif()
