# Saving in Wi-Fi play. All tests have made characters and the real stash file.
#   d2_wifi_frame_file_test, d2_wifi_note_test (4 parts)  the two files, killed, cut and failing at every step, and their rules
#   d2_wifi_saves_test          one phone: every row of the tables, the checks, ages, a full disk
#   d2_wifi_saves_kill_test     three phones as processes, one ended at every fifth step of each kind (all: "sweep"), and random rounds,
#                               also with frames that come while others are written
#   d2_wifi_saves_memory_test, d2_wifi_saves_threads_test  no memory at each allocation; all calls at once, also while a game ends
#   d2_largest_character_test   the largest character of the game's own items may join. By hand also with a mod's files
#   d2_wifi_kill_points_test    the kill points for the bench. Built into nothing else unless D2_WIFI_KILL_POINTS is on
if(D2_WIFI_PLAY)
    option(D2_WIFI_KILL_POINTS "Test builds only: D2_WIFI_KILL ends the game at a named moment of saving" OFF)
    if(D2_WIFI_KILL_POINTS)
        add_compile_definitions(D2_WIFI_KILL_POINTS=1)
    endif()

    set(_p7_dir "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix")
    set(_p7_files
        "${_p7_dir}/WifiFrameFile.cpp"
        "${_p7_dir}/WifiNote.cpp"
        "${_p7_dir}/WifiBundle.cpp"
        "${_p7_dir}/PhoneSetupFiles.cpp"
        "${_p7_dir}/ModLibrary.cpp"
        "${_p7_dir}/StashFile.cpp"
        $<TARGET_OBJECTS:d2_win32posix_kernel>)
    set(_p7_saves
        "${_p7_dir}/WifiSaves.cpp"
        "${_p7_dir}/WifiStash.cpp"
        "${_p7_dir}/PhoneSetupSaves.cpp"
        "${_p7_dir}/PhoneSetupWords.cpp"
        "${_p7_dir}/SaveCheck.cpp"
        "${_p7_dir}/ItemCheck.cpp"
        "${_p7_dir}/ItemTables.cpp")
    function(_p7_test _name _file)
        add_executable(${_name} EXCLUDE_FROM_ALL "${_p7_dir}/Tests/${_file}.cpp" ${_p7_files} ${ARGN})
        d2_win32posix_setup(${_name})
        target_compile_options(${_name} PRIVATE -ffunction-sections -fdata-sections)
        target_link_libraries(${_name} PRIVATE -Wl,--gc-sections Threads::Threads ${CMAKE_DL_LIBS})
    endfunction()

    _p7_test(d2_wifi_frame_file_test WifiFrameFileTest)
    d2_add_test(d2_wifi_frame_file_test d2_wifi_frame_file_test)
    _p7_test(d2_wifi_note_test WifiNoteTest)
    foreach(_part 1 2 3 4)
        d2_add_test(d2_wifi_note_test_${_part} d2_wifi_note_test ARGS ${_part})
    endforeach()
    _p7_test(d2_wifi_saves_test WifiSavesTest ${_p7_saves})
    d2_add_test(d2_wifi_saves_test_1 d2_wifi_saves_test ARGS own strange host kept held full uncertain checks refused notes ages begin)
    d2_add_test(d2_wifi_saves_test_2 d2_wifi_saves_test ARGS ownfails give dead final finalkilled toomuch)
    d2_add_test(d2_wifi_saves_test_3 d2_wifi_saves_test ARGS named collect)
    d2_add_test(d2_wifi_saves_test_4 d2_wifi_saves_test ARGS failure stays times)
    d2_add_test(d2_wifi_saves_test_5 d2_wifi_saves_test ARGS seats rejoins pending longfull ownwaits older restored ownpair late heard filepage filename)
    d2_add_test(d2_wifi_saves_test_6 d2_wifi_saves_test ARGS overlap changed numbers notenumbers clock)
    d2_add_test(d2_wifi_saves_test_7 d2_wifi_saves_test ARGS othernote foreign deleted hook lists restore laid loss told played)
    d2_add_test(d2_wifi_saves_test_9 d2_wifi_saves_test ARGS foreigngone)
    d2_add_test(d2_wifi_saves_test_13 d2_wifi_saves_test ARGS copiescut)
    d2_add_test(d2_wifi_saves_test_12 d2_wifi_saves_test ARGS foreignalone)
    d2_add_test(d2_wifi_saves_test_10 d2_wifi_saves_test ARGS unfinished)
    d2_add_test(d2_wifi_saves_test_11 d2_wifi_saves_test ARGS unfinishedonce)
    d2_add_test(d2_wifi_saves_test_8 d2_wifi_saves_test ARGS crowd)
    _p7_test(d2_wifi_saves_kill_test WifiSavesKillTest ${_p7_saves})
    foreach(_who 0 1 2)
        foreach(_part RANGE 11)  # the address checker needs parts this small
            d2_add_test(d2_wifi_saves_kill_test_${_who}_${_part} d2_wifi_saves_kill_test ARGS part ${_who} ${_part} 12)
        endforeach()
    endforeach()
    foreach(_first 1 51 101 151)
        d2_add_test(d2_wifi_saves_kill_test_random_${_first} d2_wifi_saves_kill_test ARGS random ${_first} 50)
        d2_add_test(d2_wifi_saves_kill_test_overlap_${_first} d2_wifi_saves_kill_test ARGS overlap ${_first} 50)
    endforeach()
    _p7_test(d2_wifi_saves_memory_test WifiSavesMemoryTest ${_p7_saves})
    foreach(_who guest host lost calls)
        foreach(_part 0 1 2)
            d2_add_test(d2_wifi_saves_memory_test_${_who}_${_part} d2_wifi_saves_memory_test ARGS ${_who} ${_part} 3)
        endforeach()
    endforeach()
    _p7_test(d2_wifi_saves_threads_test WifiSavesThreadsTest ${_p7_saves})
    foreach(_part calls host guest)
        d2_add_test(d2_wifi_saves_threads_test_${_part} d2_wifi_saves_threads_test ARGS ${_part})
    endforeach()
    _p7_test(d2_wifi_kill_points_test WifiKillTest ${_p7_saves})
    target_compile_definitions(d2_wifi_kill_points_test PRIVATE D2_WIFI_KILL_POINTS=1)
    d2_add_test(d2_wifi_kill_points_test d2_wifi_kill_points_test)
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND AND TARGET d2_save_check_real_test)
        add_test(NAME d2_largest_character_test COMMAND Python3::Interpreter -B "${_p7_dir}/Tests/largest_character.py" "$<TARGET_FILE:d2_save_check_real_test>")
        set_tests_properties(d2_largest_character_test PROPERTIES LABELS data ENVIRONMENT "RD_TEST_DATA_DIR=${REDIVIVUS_TEST_DATA_DIR}"
            SKIP_REGULAR_EXPRESSION "skipped:")
    endif()
endif()
