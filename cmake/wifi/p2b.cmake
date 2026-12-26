# d2_server_messages_test: the client's handlers with what a hostile host can send. The whole game is linked, the tables are made up; no game files.
if(D2_WIFI_PLAY AND TARGET d2_uni_objs)
    add_library(d2_server_messages_main_obj OBJECT EXCLUDE_FROM_ALL "${CMAKE_SOURCE_DIR}/Source/Game/Main.cpp")
    d2_modern_game_setup(d2_server_messages_main_obj)
    target_link_libraries(d2_server_messages_main_obj PRIVATE SDL3::SDL3)
    target_compile_definitions(d2_server_messages_main_obj PRIVATE "main=D2GameMain")
    set(_server_messages_wraps
        -Wl,--wrap=D2CRASH_ReportHalt
        -Wl,--wrap=_ZN10Win32Posix4Wifi3NowEv
        -Wl,--wrap=_ZN6D2Lang8StrTable8strtable15GetLocaleStringEt
        -Wl,--wrap=_ZN10Win32Posix4Wifi11ClientFaultEPKc
        -Wl,--wrap=_ZN8D2Client4GAME12HostMessages6HandleEPFvPvS2_ES2_S2_
        -Wl,--wrap=_ZN8D2Client4GAME12HostMessages9StepWorldEPFvvE
        -Wl,--wrap=_ZN8D2Client2UI2ui33ArchiveLoadOverlayImageUsedInGameEPc
        -Wl,--wrap=_ZN5D2gfx5D2GFX16DrawShiftedImageEP13D2GfxDataStrciiijj
        -Wl,--wrap=_ZN5D2Net3SRC6Client11IsConnectedEv
        -Wl,--wrap=_ZN5D2Net3SRC6Client23ExtractPacketSizeTo0xAEEPcj
        -Wl,--wrap=_ZN5D2Net3SRC6Client25ExtractPacketSizeFrom0xAEEPcj
        -Wl,--wrap=_ZN8D2Client4UNIT5CUnit13CreateMonsterEP23D2CreateMonsterUnitStrcPhS4_tsi)
    add_executable(d2_server_messages_test EXCLUDE_FROM_ALL
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Tests/ServerMessagesTest.cpp"
        $<TARGET_OBJECTS:d2_modern_objs> $<TARGET_OBJECTS:d2_server_messages_main_obj>
        $<TARGET_OBJECTS:d2_uni_objs> $<TARGET_OBJECTS:d2_win32posix_kernel>
        ${_posix_rest_objs} $<TARGET_OBJECTS:d2_modern_link_deps> ${_media_objs} ${_ogl_objs})
    d2_modern_game_setup(d2_server_messages_test)
    target_link_libraries(d2_server_messages_test PRIVATE d2_mbedtls SDL3::SDL3 OpenGL::GL OpenGL::GLU Threads::Threads ${CMAKE_DL_LIBS} m ${_server_messages_wraps})
    set_target_properties(d2_server_messages_test PROPERTIES BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN" ENABLE_EXPORTS ON)
    d2_add_test(d2_server_messages_test d2_server_messages_test)

    # The same made-up world for the fuzzer; only the readers of a host's bytes are watched for new ways.
    if(REDIVIVUS_CHECKED STREQUAL "asan")
        set(_fuzzed "Source/(D2Client/Game/(SCmd|HostMessages|HostItems)|D2Client/Unit/Item|D2Common/Items/Items|Fog/BitBuffer)\\.cpp")
        set(_fuzzed_sources
            "${CMAKE_SOURCE_DIR}/Source/D2Client/Game/SCmd.cpp" "${CMAKE_SOURCE_DIR}/Source/D2Client/Game/HostMessages.cpp"
            "${CMAKE_SOURCE_DIR}/Source/D2Client/Game/HostItems.cpp" "${CMAKE_SOURCE_DIR}/Source/D2Client/Unit/Item.cpp"
            "${CMAKE_SOURCE_DIR}/Source/D2Common/Items/Items.cpp" "${CMAKE_SOURCE_DIR}/Source/Fog/BitBuffer.cpp")
        add_executable(d2_server_messages_fuzz EXCLUDE_FROM_ALL
            "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Tests/ServerMessagesTest.cpp" ${_fuzzed_sources}
            "$<FILTER:$<TARGET_OBJECTS:d2_modern_objs>,EXCLUDE,${_fuzzed}>" $<TARGET_OBJECTS:d2_server_messages_main_obj>
            $<TARGET_OBJECTS:d2_uni_objs> $<TARGET_OBJECTS:d2_win32posix_kernel>
            ${_posix_rest_objs} $<TARGET_OBJECTS:d2_modern_link_deps> ${_media_objs} ${_ogl_objs})
        d2_modern_game_setup(d2_server_messages_fuzz)
        target_compile_definitions(d2_server_messages_fuzz PRIVATE D2_SERVER_MESSAGES_FUZZ=1)
        target_compile_options(d2_server_messages_fuzz PRIVATE -fsanitize=fuzzer-no-link)
        target_link_libraries(d2_server_messages_fuzz PRIVATE -fsanitize=fuzzer d2_mbedtls SDL3::SDL3 OpenGL::GL OpenGL::GLU Threads::Threads ${CMAKE_DL_LIBS} m ${_server_messages_wraps})
        set_target_properties(d2_server_messages_fuzz PROPERTIES BUILD_RPATH "$ORIGIN" INSTALL_RPATH "$ORIGIN" ENABLE_EXPORTS ON)
        d2_add_test(d2_server_messages_fuzz d2_server_messages_fuzz ENV "ASAN_OPTIONS=detect_leaks=0"
            ARGS -runs=20000 -seed=1 -max_len=260 -len_control=0 -rss_limit_mb=2048)
    endif()
endif()
