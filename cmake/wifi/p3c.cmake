# d2_odd_items_test: items no honest game makes, given to the real server code of d2_save_load_test with made-up tables.
if(TARGET d2_save_load_objs)
    add_executable(d2_odd_items_test EXCLUDE_FROM_ALL
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Tests/OddItemsTest.cpp"
        "${CMAKE_SOURCE_DIR}/3rdparty/modernstubs/crashy_posix.cpp"
        $<TARGET_OBJECTS:d2_save_load_objs>
        $<TARGET_OBJECTS:d2_win32posix_kernel>
        $<TARGET_OBJECTS:d2_save_load_headless>)
    d2_modern_game_setup(d2_odd_items_test)
    target_compile_options(d2_odd_items_test PRIVATE -UD2_WIFI_PLAY)
    target_link_libraries(d2_odd_items_test PRIVATE -Wl,--wrap=D2CRASH_ReportHalt Threads::Threads ${CMAKE_DL_LIBS} m)
    d2_add_test(d2_odd_items_test d2_odd_items_test)
endif()
