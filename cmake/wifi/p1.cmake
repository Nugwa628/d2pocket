# P1 byte-exact send tests at -O0 and -O2 with pattern-filled stack locals.
if(COMMAND d2_modern_game_setup AND TARGET d2_win32posix_kernel)
    if(APPLE)
        set(_p1_gc_link -Wl,-dead_strip)
    else()
        set(_p1_gc_link -Wl,--gc-sections)
    endif()

    foreach(_opt O0 O2)
        string(TOLOWER "${_opt}" _opt_l)

        add_executable(d2_bn_send_bytes_${_opt_l}_test EXCLUDE_FROM_ALL
            "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Tests/BnSendBytesTest.cpp"
            $<TARGET_OBJECTS:d2_win32posix_kernel>)
        d2_modern_game_setup(d2_bn_send_bytes_${_opt_l}_test)
        target_compile_options(d2_bn_send_bytes_${_opt_l}_test PRIVATE
            -${_opt} -ftrivial-auto-var-init=pattern -ffunction-sections -fdata-sections)
        target_link_libraries(d2_bn_send_bytes_${_opt_l}_test PRIVATE
            ${_p1_gc_link} Threads::Threads ${CMAKE_DL_LIBS})
        d2_add_test(d2_bn_send_bytes_${_opt_l}_test d2_bn_send_bytes_${_opt_l}_test)

        add_executable(d2_send_bytes_${_opt_l}_test EXCLUDE_FROM_ALL
            "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/Tests/SendBytesTest.cpp"
            "${CMAKE_SOURCE_DIR}/Source/D2Client/Game/Msg.cpp"
            $<TARGET_OBJECTS:d2_win32posix_kernel>)
        d2_modern_game_setup(d2_send_bytes_${_opt_l}_test)
        target_compile_options(d2_send_bytes_${_opt_l}_test PRIVATE
            -${_opt} -ftrivial-auto-var-init=pattern -ffunction-sections -fdata-sections)
        target_link_libraries(d2_send_bytes_${_opt_l}_test PRIVATE
            ${_p1_gc_link} Threads::Threads ${CMAKE_DL_LIBS})
        d2_add_test(d2_send_bytes_${_opt_l}_test d2_send_bytes_${_opt_l}_test)
    endforeach()
endif()
