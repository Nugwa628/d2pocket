# d2_wifi_wire_test    messages, limits and the encryption library of Wi-Fi play; d2_wifi_bundle_test: characters with their stash as bytes;
# d2_wifi_wire_fuzz    broken messages and bundles, under libFuzzer;
# d2_wifi_no_x509_test looks into the library. d2_wifi_base is for the tests of the other parts: messages, bundles and SHA-256.
if(D2_WIFI_PLAY)
    set(_s0b_dir "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix")
    set(_s0b_base "${_s0b_dir}/WifiWire.cpp" "${_s0b_dir}/WifiBundle.cpp" "${_s0b_dir}/PhoneSetupFiles.cpp")
    add_library(d2_wifi_base STATIC EXCLUDE_FROM_ALL ${_s0b_base})
    # PhoneSetupFiles.cpp has SHA-256 and much else that these tests don't link.
    target_link_options(d2_wifi_base INTERFACE -Wl,--gc-sections)
    set(_s0b_targets d2_wifi_base d2_wifi_wire_test d2_wifi_bundle_test)

    add_executable(d2_wifi_wire_test EXCLUDE_FROM_ALL "${_s0b_dir}/Tests/WifiWireTest.cpp")
    target_link_libraries(d2_wifi_wire_test PRIVATE d2_wifi_base d2_mbedtls_headers)
    target_compile_definitions(d2_wifi_wire_test PRIVATE D2_TEST_MBEDTLS_DIR="${D2_MBEDTLS_DIR}")
    add_executable(d2_wifi_bundle_test EXCLUDE_FROM_ALL "${_s0b_dir}/Tests/WifiBundleTest.cpp")
    target_link_libraries(d2_wifi_bundle_test PRIVATE d2_wifi_base)
    d2_add_test(d2_wifi_wire_test d2_wifi_wire_test)
    d2_add_test(d2_wifi_bundle_test d2_wifi_bundle_test)

    if(REDIVIVUS_CHECKED STREQUAL "asan")
        list(APPEND _s0b_targets d2_wifi_wire_fuzz)
        add_executable(d2_wifi_wire_fuzz EXCLUDE_FROM_ALL "${_s0b_dir}/Tests/WifiWireFuzz.cpp" ${_s0b_base})
        target_compile_options(d2_wifi_wire_fuzz PRIVATE -fsanitize=fuzzer-no-link)
        target_link_libraries(d2_wifi_wire_fuzz PRIVATE -fsanitize=fuzzer -Wl,--gc-sections)
        d2_add_test(d2_wifi_wire_fuzz d2_wifi_wire_fuzz ENV "UBSAN_OPTIONS=halt_on_error=1" ARGS -runs=200000 -seed=1 -max_len=4096 -detect_leaks=0)
    endif()
    foreach(_target IN LISTS _s0b_targets)
        d2_win32posix_setup(${_target})
        target_compile_options(${_target} PRIVATE -ffunction-sections -fdata-sections)
    endforeach()

    add_test(NAME d2_wifi_no_x509_test COMMAND sh "${CMAKE_SOURCE_DIR}/cmake/mbedtls/no-x509.sh" "${CMAKE_NM}" "$<TARGET_FILE:d2_mbedtls>")
    set_tests_properties(d2_wifi_no_x509_test PROPERTIES LABELS unit)
    add_dependencies(d2_tests d2_mbedtls)
endif()
