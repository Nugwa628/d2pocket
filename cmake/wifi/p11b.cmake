# P11b: the pad's pages where several play, the real PanelPages.cpp with the game around it made up.
if(D2_WIFI_PLAY AND COMMAND d2_modern_game_setup)
    add_executable(d2_pad_pages_test EXCLUDE_FROM_ALL
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Tests/PadPagesTest.cpp"
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/SnapLogic.cpp"
        "${CMAKE_SOURCE_DIR}/Source/D2Client/Input/PanelPages.cpp")
    d2_modern_game_setup(d2_pad_pages_test)
    d2_add_test(d2_pad_pages_test d2_pad_pages_test)
endif()
