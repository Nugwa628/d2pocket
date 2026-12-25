# d2_wifi_find_test  finding games on the same Wi-Fi (WifiFind.h, Finder in WifiPlay.h); d2_wifi_find_fuzz under libFuzzer.
if(D2_WIFI_PLAY AND NOT CMAKE_HOST_WIN32)
    set(_p4_dir "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix")
    find_package(Threads REQUIRED)

    add_executable(d2_wifi_find_test EXCLUDE_FROM_ALL
        "${_p4_dir}/Tests/WifiFindTest.cpp"
        "${_p4_dir}/WifiFind.cpp")
    d2_win32posix_setup(d2_wifi_find_test)
    target_compile_definitions(d2_wifi_find_test PRIVATE D2_WIFI_FIND_TEST=1)
    target_link_libraries(d2_wifi_find_test PRIVATE Threads::Threads)

    find_program(_d2_unshare unshare)
    if(_d2_unshare)
        add_test(NAME d2_wifi_find_test COMMAND "${_d2_unshare}" -rn "$<TARGET_FILE:d2_wifi_find_test>")
        set_tests_properties(d2_wifi_find_test PROPERTIES
            LABELS unit
            ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_VIDEODRIVER=dummy;SDL_AUDIO_DRIVER=dummy;SDL_AUDIODRIVER=dummy")
        add_dependencies(d2_tests d2_wifi_find_test)
    else()
        d2_add_test(d2_wifi_find_test d2_wifi_find_test)
    endif()

    if(REDIVIVUS_CHECKED STREQUAL "asan")
        add_executable(d2_wifi_find_fuzz EXCLUDE_FROM_ALL
            "${_p4_dir}/Tests/WifiFindFuzz.cpp"
            "${_p4_dir}/WifiFind.cpp")
        d2_win32posix_setup(d2_wifi_find_fuzz)
        target_compile_definitions(d2_wifi_find_fuzz PRIVATE D2_WIFI_FIND_TEST=1)
        target_compile_options(d2_wifi_find_fuzz PRIVATE -fsanitize=fuzzer-no-link)
        target_link_libraries(d2_wifi_find_fuzz PRIVATE -fsanitize=fuzzer Threads::Threads)
        d2_add_test(d2_wifi_find_fuzz d2_wifi_find_fuzz
            ENV "UBSAN_OPTIONS=halt_on_error=1"
            ARGS -runs=50000 -seed=1 -max_len=1024 -rss_limit_mb=2048 -detect_leaks=0)
    endif()
endif()
