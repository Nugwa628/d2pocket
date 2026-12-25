# d2_wifi_device_test: the network and the folders of Wi-Fi play off Android.
if(D2_WIFI_PLAY)
    set(_device_dir "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix")
    add_executable(d2_wifi_device_test EXCLUDE_FROM_ALL "${_device_dir}/Tests/WifiDeviceTest.cpp" "${_device_dir}/WifiDevice.cpp")
    d2_win32posix_setup(d2_wifi_device_test)
    d2_add_test(d2_wifi_device_test d2_wifi_device_test)
endif()
