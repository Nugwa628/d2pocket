# d2_wifi_frame_file_test, d2_wifi_note_test  the host's frame file and a guest's note, killed, cut and failing at every step, and their rules.
if(D2_WIFI_PLAY)
    set(_p7_dir "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix")
    set(_p7_sources
        "${_p7_dir}/WifiFrameFile.cpp"
        "${_p7_dir}/WifiNote.cpp"
        "${_p7_dir}/WifiBundle.cpp"
        "${_p7_dir}/PhoneSetupFiles.cpp"
        "${_p7_dir}/ModLibrary.cpp"
        $<TARGET_OBJECTS:d2_win32posix_kernel>)
    foreach(_p7 "frame_file;WifiFrameFileTest" "note;WifiNoteTest")
        list(GET _p7 0 _name)
        list(GET _p7 1 _file)
        add_executable(d2_wifi_${_name}_test EXCLUDE_FROM_ALL "${_p7_dir}/Tests/${_file}.cpp" ${_p7_sources})
        d2_win32posix_setup(d2_wifi_${_name}_test)
        target_compile_options(d2_wifi_${_name}_test PRIVATE -ffunction-sections -fdata-sections)
        target_link_libraries(d2_wifi_${_name}_test PRIVATE -Wl,--gc-sections Threads::Threads ${CMAKE_DL_LIBS})
        d2_add_test(d2_wifi_${_name}_test d2_wifi_${_name}_test)
    endforeach()
endif()
