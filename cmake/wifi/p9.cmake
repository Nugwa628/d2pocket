# P9: what the title screens decide and say, without a game.
if(D2_WIFI_PLAY)
    add_executable(d2_wifi_pad_test EXCLUDE_FROM_ALL
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Tests/WifiPadTest.cpp" "${CMAKE_SOURCE_DIR}/Source/D2Launch/Src/WifiWords.cpp")
    d2_win32posix_setup(d2_wifi_pad_test)
    d2_add_test(d2_wifi_pad_test d2_wifi_pad_test)
endif()

# With the stand-ins, D2_WIFI_ALONE=<character> makes the first tap on Multiplayer ask what single player will ask.
if(D2_WIFI_STAND_IN)
    set_property(SOURCE "${CMAKE_SOURCE_DIR}/Source/D2Launch/Src/WifiScreens.cpp" APPEND PROPERTY COMPILE_DEFINITIONS D2_WIFI_STAND_IN=1)
endif()
