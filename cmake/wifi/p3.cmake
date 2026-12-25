# d2_host_join_test: what a joining player sends to the host; CCmd.cpp, Clients.cpp and PlayerSave2.cpp are the real ones, linked as d2_save_skills_test.
if(D2_LINUX_MODERN AND NOT CMAKE_HOST_WIN32)
    add_executable(d2_host_join_test EXCLUDE_FROM_ALL
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Tests/HostJoinTest.cpp"
        "${CMAKE_SOURCE_DIR}/Source/D2Game/Game/CCmd.cpp"
        "${CMAKE_SOURCE_DIR}/Source/D2Game/Game/Clients.cpp"
        "${CMAKE_SOURCE_DIR}/Source/D2Game/Player/PlayerSave2.cpp"
        "${CMAKE_SOURCE_DIR}/Source/Fog/BitBuffer.cpp"
        "${CMAKE_SOURCE_DIR}/Source/Fog/Save.cpp"
        "${CMAKE_SOURCE_DIR}/Source/Storm/Source/SSTR.cpp"
        "${CMAKE_SOURCE_DIR}/Source/globals/Fog.cpp"
        "${CMAKE_SOURCE_DIR}/Source/globals/Storm.cpp"
        $<TARGET_OBJECTS:d2_win32posix_kernel>)
    d2_modern_game_setup(d2_host_join_test)
    target_compile_options(d2_host_join_test PRIVATE -ffunction-sections -fdata-sections)
    target_link_libraries(d2_host_join_test PRIVATE -Wl,--gc-sections Threads::Threads ${CMAKE_DL_LIBS})
    d2_add_test(d2_host_join_test d2_host_join_test)
endif()
