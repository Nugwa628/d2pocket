# d2_wifi_wire_test  the limits of Wi-Fi play and its encryption library; d2_wifi_no_x509_test looks into the library.
if(D2_WIFI_PLAY)
    set(_s0b_dir "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix")
    add_executable(d2_wifi_wire_test EXCLUDE_FROM_ALL "${_s0b_dir}/Tests/WifiWireTest.cpp")
    d2_win32posix_setup(d2_wifi_wire_test)
    target_link_libraries(d2_wifi_wire_test PRIVATE d2_mbedtls_headers)
    target_compile_definitions(d2_wifi_wire_test PRIVATE D2_TEST_MBEDTLS_DIR="${D2_MBEDTLS_DIR}")
    d2_add_test(d2_wifi_wire_test d2_wifi_wire_test)

    add_test(NAME d2_wifi_no_x509_test COMMAND sh "${CMAKE_SOURCE_DIR}/cmake/mbedtls/no-x509.sh" "${CMAKE_NM}" "$<TARGET_FILE:d2_mbedtls>")
    set_tests_properties(d2_wifi_no_x509_test PROPERTIES LABELS unit)
    add_dependencies(d2_tests d2_mbedtls)
endif()
