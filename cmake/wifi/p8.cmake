# d2_wifi_background_test: leaving the app in a Wi-Fi game, with SDL's event watch.
if(D2_WIFI_PLAY AND D2_LINUX_MODERN AND TARGET SDL3::SDL3)
    add_executable(d2_wifi_background_test EXCLUDE_FROM_ALL
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Tests/WifiBackgroundTest.cpp"
        "${CMAKE_SOURCE_DIR}/Source/D2Client/Input/WifiBackground.cpp")
    d2_win32posix_setup(d2_wifi_background_test)
    target_link_libraries(d2_wifi_background_test PRIVATE SDL3::SDL3 Threads::Threads ${CMAKE_DL_LIBS})
    d2_add_test(d2_wifi_background_test d2_wifi_background_test)
endif()
