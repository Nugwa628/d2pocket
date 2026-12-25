# The gate (P5): tests and fuzzers of the stream reader, the PIN's limits and the encrypted connection.
if(D2_WIFI_PLAY AND D2_LINUX_MODERN AND NOT CMAKE_HOST_WIN32)
    set(_gate_dir "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix")
    set(_gate_link -Wl,--gc-sections Threads::Threads ${CMAKE_DL_LIBS})

    add_library(d2_wifi_stream_game OBJECT EXCLUDE_FROM_ALL
        "${CMAKE_SOURCE_DIR}/Source/D2Net/Src/Server.cpp"
        "${CMAKE_SOURCE_DIR}/Source/Fog/Src/D2Net.cpp"
        "${CMAKE_SOURCE_DIR}/Source/Fog/Source/SSComp.cpp"
        "${CMAKE_SOURCE_DIR}/Source/Storm/Source/SSTR.cpp"
        "${CMAKE_SOURCE_DIR}/Source/Storm/Source/SErr.cpp"
        "${CMAKE_SOURCE_DIR}/Source/globals/Fog.cpp")
    d2_modern_game_setup(d2_wifi_stream_game)
    target_compile_options(d2_wifi_stream_game PRIVATE -ffunction-sections -fdata-sections)

    function(_gate_program _name)
        add_executable(${_name} EXCLUDE_FROM_ALL ${ARGN})
        d2_win32posix_setup(${_name})
        target_compile_options(${_name} PRIVATE -ffunction-sections -fdata-sections)
        target_link_libraries(${_name} PRIVATE ${_gate_link})
    endfunction()

    set(_gate_stream "${_gate_dir}/WifiStream.cpp" $<TARGET_OBJECTS:d2_wifi_stream_game> $<TARGET_OBJECTS:d2_win32posix_kernel>)
    _gate_program(d2_wifi_stream_test "${_gate_dir}/Tests/WifiStreamTest.cpp" ${_gate_stream})
    d2_add_test(d2_wifi_stream_test d2_wifi_stream_test)

    _gate_program(d2_wifi_pin_test "${_gate_dir}/Tests/WifiPinTest.cpp" "${_gate_dir}/WifiPin.cpp")
    d2_add_test(d2_wifi_pin_test d2_wifi_pin_test)

    _gate_program(d2_wifi_tls_test "${_gate_dir}/Tests/WifiTlsTest.cpp" "${_gate_dir}/WifiTls.cpp")
    target_link_libraries(d2_wifi_tls_test PRIVATE d2_mbedtls d2_mbedtls_headers -Wl,--wrap=calloc,--wrap=free,--wrap=psa_generate_random)
    foreach(_group doors kinds names random alerts slow busy count limits replay ingame resume threads)
        d2_add_test(d2_wifi_tls_test_${_group} d2_wifi_tls_test ARGS ${_group})
    endforeach()
    # A share of each long group: all of them take minutes.
    foreach(_group cut flip nomemory)
        d2_add_test(d2_wifi_tls_test_${_group} d2_wifi_tls_test ARGS ${_group} 0/64)
    endforeach()

    if(REDIVIVUS_CHECKED STREQUAL "asan")
        set(_gate_fuzzers d2_wifi_stream_fuzz d2_wifi_gate_fuzz)
        _gate_program(d2_wifi_stream_fuzz "${_gate_dir}/Tests/WifiStreamFuzz.cpp" ${_gate_stream})
        d2_mbedtls_library(d2_wifi_gate_fuzz_mbedtls WIFI_TEST_RNG)
        target_compile_options(d2_wifi_gate_fuzz_mbedtls PRIVATE -fsanitize=fuzzer-no-link)
        _gate_program(d2_wifi_gate_fuzz "${_gate_dir}/Tests/WifiGateFuzz.cpp" "${_gate_dir}/WifiTls.cpp")
        target_link_libraries(d2_wifi_gate_fuzz PRIVATE d2_wifi_gate_fuzz_mbedtls d2_wifi_gate_fuzz_mbedtls_headers -Wl,--wrap=psa_aead_encrypt)
        foreach(_fuzzer IN LISTS _gate_fuzzers)
            target_compile_options(${_fuzzer} PRIVATE -fsanitize=fuzzer-no-link)
            target_link_libraries(${_fuzzer} PRIVATE -fsanitize=fuzzer)
        endforeach()
        d2_add_test(d2_wifi_stream_fuzz d2_wifi_stream_fuzz ENV "UBSAN_OPTIONS=halt_on_error=1" ARGS -runs=100000 -seed=1 -max_len=1500 -len_control=0)
        d2_add_test(d2_wifi_gate_fuzz d2_wifi_gate_fuzz ENV "UBSAN_OPTIONS=halt_on_error=1" ARGS -runs=1000 -seed=1 -max_len=1500 -len_control=0)
    endif()
endif()
