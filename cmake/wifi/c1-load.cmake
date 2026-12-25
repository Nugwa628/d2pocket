# Standalone server save-loader test (d2_save_load_test), linked from the game's server modules.
if(D2_LINUX_MODERN AND NOT CMAKE_HOST_WIN32)
    set(_c1_srv_modules Fog Storm D2Hell D2Lang D2Net D2Game D2CMP D2Common)
    set(_c1_srv_sources)
    foreach(_m IN LISTS _c1_srv_modules)
        file(GLOB_RECURSE _m_src CONFIGURE_DEPENDS LIST_DIRECTORIES false
            "${CMAKE_SOURCE_DIR}/Source/${_m}/*.cpp")
        list(APPEND _c1_srv_sources ${_m_src})
        if(EXISTS "${CMAKE_SOURCE_DIR}/Source/globals/${_m}.cpp")
            list(APPEND _c1_srv_sources "${CMAKE_SOURCE_DIR}/Source/globals/${_m}.cpp")
        endif()
    endforeach()
    list(APPEND _c1_srv_sources
        "${CMAKE_SOURCE_DIR}/Source/globals/globals.cpp"
        "${CMAKE_SOURCE_DIR}/Redivivus/Server/ServerStaticInit.cpp")
    foreach(_crashy_unit inspectorreport win/BlizzardError BlizzardError win/DebugHelp win/Logging win/Exception Utils win/Utils win/Context win/Module win/StackTrace)
        list(APPEND _c1_srv_sources "${CMAKE_SOURCE_DIR}/3rdparty/crashy/src/${_crashy_unit}.cpp")
    endforeach()
    list(FILTER _c1_srv_sources EXCLUDE REGEX "/Source/(D2gfx|D2Hell)/Mac/")
    list(REMOVE_DUPLICATES _c1_srv_sources)
    list(SORT _c1_srv_sources)

    add_library(d2_save_load_objs OBJECT EXCLUDE_FROM_ALL ${_c1_srv_sources})
    d2_modern_game_setup(d2_save_load_objs)
    target_compile_options(d2_save_load_objs PRIVATE -UD2_WIFI_PLAY)  # the old loader alone, without the gate
    if(TARGET SDL3::SDL3)
        target_link_libraries(d2_save_load_objs PRIVATE SDL3::SDL3)
    endif()

    add_library(d2_save_load_headless OBJECT EXCLUDE_FROM_ALL
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/UserHeadless.cpp"
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Sockets.cpp"
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/SocketsBsd.cpp"
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Runtime.cpp"
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Shell.cpp"
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/UserRect.cpp"
        # what PlayerSave.cpp and SharedStash.cpp need of the phone and the stash file
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/ModLibrary.cpp"
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Phone.cpp"
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/PhoneSetupFiles.cpp"
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/PhoneSetupSaves.cpp"
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/StashFile.cpp")
    d2_win32posix_setup(d2_save_load_headless)
    target_compile_options(d2_save_load_headless PRIVATE -UD2_WIFI_PLAY)
    target_compile_definitions(d2_save_load_headless PRIVATE D2_WIN32POSIX_HEADLESS=1)
    set_source_files_properties(
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/UserHeadless.cpp"
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Sockets.cpp"
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Runtime.cpp"
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Shell.cpp"
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/UserRect.cpp"
        PROPERTIES COMPILE_OPTIONS "-include;${CMAKE_SOURCE_DIR}/Source/D2Headers/d2_platform.h")

    add_executable(d2_save_load_test EXCLUDE_FROM_ALL
        "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Tests/SaveLoadTest.cpp"
        "${CMAKE_SOURCE_DIR}/3rdparty/modernstubs/crashy_posix.cpp"
        $<TARGET_OBJECTS:d2_save_load_objs>
        $<TARGET_OBJECTS:d2_win32posix_kernel>
        $<TARGET_OBJECTS:d2_save_load_headless>)
    d2_modern_game_setup(d2_save_load_test)
    target_compile_options(d2_save_load_test PRIVATE -UD2_WIFI_PLAY)
    target_link_libraries(d2_save_load_test PRIVATE Threads::Threads ${CMAKE_DL_LIBS} m)
    set_target_properties(d2_save_load_test PROPERTIES ENABLE_EXPORTS ON)
    d2_add_test(d2_save_load_test d2_save_load_test DATA SKIP_REGULAR_EXPRESSION "SKIP:")
endif()
