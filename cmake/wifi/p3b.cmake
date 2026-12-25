# d2_play_messages_test: messages no honest game sends, given to the real handlers of d2_save_load_test with made-up tables.
if(TARGET d2_save_load_objs)
    add_executable(d2_play_messages_test EXCLUDE_FROM_ALL
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Tests/PlayMessagesTest.cpp"
        "${CMAKE_SOURCE_DIR}/3rdparty/modernstubs/crashy_posix.cpp"
        "${CMAKE_SOURCE_DIR}/Source/D2Game/Player/PlayerTrade.cpp"  # here with its Wi-Fi part
        $<FILTER:$<TARGET_OBJECTS:d2_save_load_objs>,EXCLUDE,PlayerTrade[.]cpp>
        $<TARGET_OBJECTS:d2_win32posix_kernel>
        $<TARGET_OBJECTS:d2_save_load_headless>)
    d2_modern_game_setup(d2_play_messages_test)
    target_link_libraries(d2_play_messages_test PRIVATE -Wl,--wrap=D2CRASH_ReportHalt,--wrap=_ZN6D2Game4GAME7Clients6SeatOfEi,--wrap=_ZN8D2Common5Units15UpdateAnimSpeedEP10D2UnitStrcPci,--wrap=_ZN6D2Game4UNIT5SUnit27FreeCombatAndChangeAnimModeEP9SGAMEDATAP10D2UnitStrcj,--wrap=_ZN6D2Game4GAME4SCmd13SendTradeGoldEP12D2ClientStrcjh,--wrap=_ZN6D2Game5ITEMS5Items4Drop27DuplicateFromSerializedDataEP9SGAMEDATAP10D2UnitStrcS6_i,--wrap=_ZN8D2Common8DATATBLS7TokTbls17GetGridDimensionsEiiP23D2GridScreenCoordinates Threads::Threads ${CMAKE_DL_LIBS} m)
    d2_add_test(d2_play_messages_test d2_play_messages_test)
endif()
