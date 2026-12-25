# P10: the text of the Wi-Fi report, compared as a whole.
if(D2_WIFI_PLAY AND COMMAND d2_modern_game_setup AND TARGET d2_win32posix_kernel)
    if(APPLE)
        set(_p10_gc_link -Wl,-dead_strip)
    else()
        set(_p10_gc_link -Wl,--gc-sections)
    endif()
    add_executable(d2_wifi_report_test EXCLUDE_FROM_ALL
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Tests/WifiReportTest.cpp"
        "${CMAKE_SOURCE_DIR}/Source/D2Client/UI/WifiBoxes.cpp"
        $<TARGET_OBJECTS:d2_win32posix_kernel>)
    d2_modern_game_setup(d2_wifi_report_test)
    target_compile_options(d2_wifi_report_test PRIVATE -ffunction-sections -fdata-sections)
    target_link_libraries(d2_wifi_report_test PRIVATE ${_p10_gc_link} Threads::Threads ${CMAKE_DL_LIBS})
    d2_add_test(d2_wifi_report_test d2_wifi_report_test)
endif()

# With the stand-ins, the file that D2_WIFI_KEYS names is the controller, and a P in it opens the panel.
if(D2_WIFI_STAND_IN)
    set_property(SOURCE "${CMAKE_SOURCE_DIR}/Source/D2Client/UI/WifiBoxes.cpp" APPEND PROPERTY COMPILE_DEFINITIONS D2_WIFI_STAND_IN=1)
endif()
