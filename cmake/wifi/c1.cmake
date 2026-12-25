# d2_save_check_test  the strict reader for characters and items (SaveCheck.h); d2_save_check_real_test the same with the
# game's own tables, read through Storm; d2_save_check_fuzz the same under libFuzzer.
if(D2_LINUX_MODERN AND NOT CMAKE_HOST_WIN32)
    set(_check_dir "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix")
    set(_check_sources
        "${_check_dir}/SaveCheck.cpp"
        "${_check_dir}/ItemCheck.cpp"
        "${_check_dir}/ItemTables.cpp"
        "${_check_dir}/PhoneSetupFiles.cpp"
        "${_check_dir}/ModLibrary.cpp"
        $<TARGET_OBJECTS:d2_win32posix_kernel>)
    set(_check_targets d2_save_check_test)
    add_executable(d2_save_check_test EXCLUDE_FROM_ALL "${_check_dir}/Tests/SaveCheckTest.cpp" ${_check_sources})
    if(REDIVIVUS_CHECKED STREQUAL "asan")
        list(APPEND _check_targets d2_save_check_fuzz)
        add_executable(d2_save_check_fuzz EXCLUDE_FROM_ALL "${_check_dir}/Tests/SaveCheckFuzz.cpp" ${_check_sources})
        target_compile_options(d2_save_check_fuzz PRIVATE -fsanitize=fuzzer-no-link)
        target_link_libraries(d2_save_check_fuzz PRIVATE -fsanitize=fuzzer)
        d2_add_test(d2_save_check_fuzz d2_save_check_fuzz ENV "UBSAN_OPTIONS=halt_on_error=1" ARGS -runs=30000 -seed=1 -max_len=4096 -detect_leaks=0)
    endif()
    if(TARGET SDL3::SDL3 AND _posix_rest_objs)
        file(GLOB_RECURSE _check_storm CONFIGURE_DEPENDS LIST_DIRECTORIES false "${CMAKE_SOURCE_DIR}/Source/Storm/*.cpp")
        list(APPEND _check_targets d2_save_check_real_test)
        add_executable(d2_save_check_real_test EXCLUDE_FROM_ALL
            "${_check_dir}/Tests/SaveCheckTest.cpp"
            ${_check_storm}
            "${CMAKE_SOURCE_DIR}/Source/globals/Storm.cpp"
            "${CMAKE_SOURCE_DIR}/Source/globals/globals.cpp"
            $<TARGET_OBJECTS:d2_win32posix_kernel> ${_posix_rest_objs})
        target_compile_definitions(d2_save_check_real_test PRIVATE D2_SAVE_CHECK_REAL=1)
        target_link_libraries(d2_save_check_real_test PRIVATE SDL3::SDL3)
        d2_add_test(d2_save_check_real_test d2_save_check_real_test DATA SKIP_REGULAR_EXPRESSION "skipped:")
    endif()
    foreach(_target IN LISTS _check_targets)
        d2_modern_game_setup(${_target})
        target_compile_options(${_target} PRIVATE -ffunction-sections -fdata-sections)
        target_link_libraries(${_target} PRIVATE -Wl,--gc-sections Threads::Threads ${CMAKE_DL_LIBS})
    endforeach()
    d2_add_test(d2_save_check_test d2_save_check_test)
endif()
