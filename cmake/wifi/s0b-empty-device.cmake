# d2_wifi_empty_device_test: the network part on Linux (S0b) isn't built yet and refuses. Whoever builds it removes this file and the test.
if(D2_WIFI_PLAY)
    set(_empty_dir "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix")
    add_executable(d2_wifi_empty_device_test EXCLUDE_FROM_ALL "${_empty_dir}/Tests/WifiEmptyDeviceTest.cpp" "${_empty_dir}/WifiDevice.cpp")
    d2_win32posix_setup(d2_wifi_empty_device_test)
    d2_add_test(d2_wifi_empty_device_test d2_wifi_empty_device_test)
endif()
