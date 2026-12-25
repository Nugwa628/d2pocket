# P2 guest receive path and Huffman decode table tests and fuzzer.
if(COMMAND d2_modern_game_setup AND TARGET d2_win32posix_kernel)
    if(APPLE)
        set(_p2_gc_link -Wl,-dead_strip)
    else()
        set(_p2_gc_link -Wl,--gc-sections)
    endif()

    add_library(d2_p2_sockets_bsd_objs OBJECT EXCLUDE_FROM_ALL
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/SocketsBsd.cpp")
    d2_win32posix_setup(d2_p2_sockets_bsd_objs)

    set(_p2_game_sources
        "${CMAKE_SOURCE_DIR}/Source/D2Net/Src/Client.cpp"
        "${CMAKE_SOURCE_DIR}/Source/D2Net/Src/D2Net.cpp"
        "${CMAKE_SOURCE_DIR}/Source/D2Net/Src/Server.cpp"
        "${CMAKE_SOURCE_DIR}/Source/Fog/Source/SSComp.cpp"
        "${CMAKE_SOURCE_DIR}/Source/Fog/Src/D2Net.cpp"
        "${CMAKE_SOURCE_DIR}/Source/globals/Fog.cpp"
        "${CMAKE_SOURCE_DIR}/Source/globals/D2Net.cpp"
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Sockets.cpp"
        $<TARGET_OBJECTS:d2_p2_sockets_bsd_objs>
        $<TARGET_OBJECTS:d2_win32posix_kernel>)

    add_executable(d2_net_receive_test EXCLUDE_FROM_ALL
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Tests/NetReceiveTest.cpp"
        ${_p2_game_sources})
    d2_modern_game_setup(d2_net_receive_test)
    target_compile_options(d2_net_receive_test PRIVATE -ffunction-sections -fdata-sections)
    target_link_libraries(d2_net_receive_test PRIVATE ${_p2_gc_link} Threads::Threads ${CMAKE_DL_LIBS})
    d2_add_test(d2_net_receive_test d2_net_receive_test)

    if(REDIVIVUS_CHECKED STREQUAL "asan" AND EXISTS "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Tests/NetReceiveFuzz.cpp")
        add_executable(d2_net_receive_fuzz EXCLUDE_FROM_ALL
            "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Tests/NetReceiveFuzz.cpp"
            ${_p2_game_sources})
        d2_modern_game_setup(d2_net_receive_fuzz)
        target_compile_options(d2_net_receive_fuzz PRIVATE -ffunction-sections -fdata-sections -fsanitize=fuzzer-no-link)
        target_link_libraries(d2_net_receive_fuzz PRIVATE ${_p2_gc_link} -fsanitize=fuzzer Threads::Threads ${CMAKE_DL_LIBS})
        d2_add_test(d2_net_receive_fuzz d2_net_receive_fuzz
            ENV "UBSAN_OPTIONS=halt_on_error=1"
            ARGS -runs=30000 -seed=1 -max_len=4096 -rss_limit_mb=2048 -detect_leaks=0)
    endif()
endif()
