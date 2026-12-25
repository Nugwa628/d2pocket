# The tree's test programs under CTest: `ctest --test-dir <build>` after building them.
#
# d2_add_test(<name> <target> [DATA] [SKIP_REGULAR_EXPRESSION <regex>] [WORKING_DIRECTORY <dir>]
#             [ENV <VAR=value>...] [ARGS <arg>...])
#   registers <target> as test <name>, run in <dir> (default: the build directory). A Windows
#   program built on another host runs under wine (REDIVIVUS_TEST_WINE, found on PATH). Every
#   test gets RD_TEST_DATA_DIR, the directory of the 1.14d MPQs (REDIVIVUS_TEST_DATA_DIR, from
#   the environment's RD_TEST_DATA_DIR or D2_MPQ_DIR at configure time); a test that needs the
#   tables says it skipped without them. DATA labels the test `data` (it reads the MPQs), else it
#   is labelled `unit`: `ctest -L unit` runs what needs no game data. A test whose output
#   matches SKIP_REGULAR_EXPRESSION is reported skipped, not passed (its input was missing).
#   The SDL tests run headless on SDL's dummy drivers. The targets stay outside `all`: build
#   them (the `d2_tests` target builds every registered one), then run ctest.
include_guard(GLOBAL)
enable_testing()

set(_d2_test_data_default "$ENV{RD_TEST_DATA_DIR}")
if(NOT _d2_test_data_default)
    set(_d2_test_data_default "$ENV{D2_MPQ_DIR}")
endif()
set(REDIVIVUS_TEST_DATA_DIR "${_d2_test_data_default}" CACHE PATH
    "The 1.14d MPQs for the tests that need the game's tables (empty: those tests skip)")

set(D2_TEST_LAUNCHER)
if(WIN32 AND NOT CMAKE_HOST_WIN32)
    find_program(REDIVIVUS_TEST_WINE NAMES wine wine64 DOC "wine, which runs the Windows test programs on this host")
    if(REDIVIVUS_TEST_WINE)
        set(D2_TEST_LAUNCHER "${REDIVIVUS_TEST_WINE}")
    else()
        message(STATUS "No wine on PATH: the Windows test programs are registered but cannot run here")
    endif()
endif()

if(NOT TARGET d2_tests)
    add_custom_target(d2_tests)
endif()

function(d2_add_test _name _target)
    cmake_parse_arguments(PARSE_ARGV 2 _t "DATA" "WORKING_DIRECTORY;SKIP_REGULAR_EXPRESSION" "ENV;ARGS")
    if(NOT _t_WORKING_DIRECTORY)
        set(_t_WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
    endif()
    add_test(NAME ${_name} COMMAND ${D2_TEST_LAUNCHER} "$<TARGET_FILE:${_target}>" ${_t_ARGS}
        WORKING_DIRECTORY "${_t_WORKING_DIRECTORY}")
    set(_env "RD_TEST_DATA_DIR=${REDIVIVUS_TEST_DATA_DIR}"
        "SDL_VIDEO_DRIVER=dummy" "SDL_VIDEODRIVER=dummy" "SDL_AUDIO_DRIVER=dummy" "SDL_AUDIODRIVER=dummy"
        ${_t_ENV})
    if(D2_TEST_LAUNCHER)
        list(APPEND _env "WINEDEBUG=-all")
    endif()
    if(_t_DATA)
        set(_label data)
    else()
        set(_label unit)
    endif()
    set_tests_properties(${_name} PROPERTIES ENVIRONMENT "${_env}" LABELS ${_label})
    if(_t_SKIP_REGULAR_EXPRESSION)
        set_tests_properties(${_name} PROPERTIES SKIP_REGULAR_EXPRESSION "${_t_SKIP_REGULAR_EXPRESSION}")
    endif()
    add_dependencies(d2_tests ${_target})
endfunction()

# The Win32Posix layer's and the engine pieces' own tests (cmake/mac-modern.cmake,
# cmake/linux-modern.cmake): every one of these that the platform defined, as a `unit` test.
# d2_bink_test needs .bik movies (REDIVIVUS_TEST_BIK_DIR) and reports skipped without them.
function(d2_add_layer_tests)
    # d2_phone_setup_test  getting the game files from a PC (PhoneSetup.h), over sockets on this machine.
    if(COMMAND d2_win32posix_setup AND NOT CMAKE_HOST_WIN32)
        set(_setup_dir "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix")
        find_package(Threads REQUIRED)
        add_executable(d2_phone_setup_test EXCLUDE_FROM_ALL
            "${_setup_dir}/Tests/PhoneSetupTest.cpp"
            "${_setup_dir}/PhoneSetupServer.cpp"
            "${_setup_dir}/PhoneSetupFiles.cpp"
            "${_setup_dir}/PhoneSetupPage.cpp"
            "${_setup_dir}/PhoneSetupSaves.cpp"
            "${_setup_dir}/PhoneSetupWords.cpp"
            "${_setup_dir}/PhoneSetupServerMods.cpp"
            "${_setup_dir}/ModLibrary.cpp"
            "${_setup_dir}/StashFile.cpp"
            $<TARGET_OBJECTS:d2_win32posix_kernel>)
        if(EXISTS "${_setup_dir}/Tests/PhoneSetupSavesTest.cpp")
            target_sources(d2_phone_setup_test PRIVATE "${_setup_dir}/Tests/PhoneSetupSavesTest.cpp")
            target_compile_definitions(d2_phone_setup_test PRIVATE D2_PHONE_SETUP_SAVES_TEST=1)
        endif()
        d2_win32posix_setup(d2_phone_setup_test)
        target_link_libraries(d2_phone_setup_test PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
        # d2_phone_setup_folder_test  getting them from a folder on the phone (PhoneSetupFolder.h).
        add_executable(d2_phone_setup_folder_test EXCLUDE_FROM_ALL
            "${_setup_dir}/Tests/PhoneSetupFolderTest.cpp"
            "${_setup_dir}/PhoneSetupFolder.cpp"
            "${_setup_dir}/PhoneSetupServer.cpp"
            "${_setup_dir}/PhoneSetupFiles.cpp"
            "${_setup_dir}/PhoneSetupPage.cpp"
            "${_setup_dir}/PhoneSetupSaves.cpp"
            "${_setup_dir}/PhoneSetupWords.cpp"
            "${_setup_dir}/PhoneSetupServerMods.cpp"
            "${_setup_dir}/ModLibrary.cpp"
            "${_setup_dir}/StashFile.cpp"
            $<TARGET_OBJECTS:d2_win32posix_kernel>)
        d2_win32posix_setup(d2_phone_setup_folder_test)
        target_link_libraries(d2_phone_setup_folder_test PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
        # d2_mod_library_test  the mods on the phone (ModLibrary.h), and the words for them.
        add_executable(d2_mod_library_test EXCLUDE_FROM_ALL
            "${_setup_dir}/Tests/ModLibraryTest.cpp"
            "${_setup_dir}/ModLibrary.cpp"
            "${_setup_dir}/PhoneSetupFiles.cpp"
            "${_setup_dir}/PhoneSetupSaves.cpp"
            "${_setup_dir}/PhoneSetupWords.cpp"
            "${_setup_dir}/StashFile.cpp"
            $<TARGET_OBJECTS:d2_win32posix_kernel>)
        d2_win32posix_setup(d2_mod_library_test)
        target_link_libraries(d2_mod_library_test PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
        # d2_character_move_test  characters from the separate app (CharacterMove.h).
        add_executable(d2_character_move_test EXCLUDE_FROM_ALL
            "${_setup_dir}/Tests/CharacterMoveTest.cpp"
            "${_setup_dir}/CharacterMove.cpp"
            "${_setup_dir}/ModLibrary.cpp"
            "${_setup_dir}/PhoneSetupFiles.cpp"
            "${_setup_dir}/PhoneSetupSaves.cpp"
            "${_setup_dir}/StashFile.cpp"
            $<TARGET_OBJECTS:d2_win32posix_kernel>)
        d2_win32posix_setup(d2_character_move_test)
        target_link_libraries(d2_character_move_test PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
        # d2_restore_test  a backup restored as a whole (PhoneSetupInternal.h), killed and failing at every step.
        add_executable(d2_restore_test EXCLUDE_FROM_ALL
            "${_setup_dir}/Tests/RestoreTest.cpp"
            "${_setup_dir}/ModLibrary.cpp"
            "${_setup_dir}/PhoneSetupFiles.cpp"
            "${_setup_dir}/PhoneSetupSaves.cpp"
            "${_setup_dir}/PhoneSetupWords.cpp"
            "${_setup_dir}/StashFile.cpp"
            $<TARGET_OBJECTS:d2_win32posix_kernel>)
        d2_win32posix_setup(d2_restore_test)
        target_link_libraries(d2_restore_test PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
        # d2_stash_file_test  the shared stash's files, saved with a character (StashFile.h), killed and failing at every step.
        add_executable(d2_stash_file_test EXCLUDE_FROM_ALL
            "${_setup_dir}/Tests/StashFileTest.cpp"
            "${_setup_dir}/StashFile.cpp"
            "${_setup_dir}/PhoneSetupFiles.cpp"
            $<TARGET_OBJECTS:d2_win32posix_kernel>)
        d2_win32posix_setup(d2_stash_file_test)
        target_link_libraries(d2_stash_file_test PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
        # With SDL3 the d2_mpqdir_test also asks POSIX_LocateGameData whether a mod may start.
        if(TARGET d2_mpqdir_test AND TARGET SDL3::SDL3)
            target_sources(d2_mpqdir_test PRIVATE
                "${_setup_dir}/GameData.cpp"
                "${_setup_dir}/Phone.cpp"
                "${_setup_dir}/ModLibrary.cpp"
                "${_setup_dir}/PhoneSetupFiles.cpp"
                "${_setup_dir}/PhoneSetupSaves.cpp"
                "${_setup_dir}/StashFile.cpp")
            target_compile_definitions(d2_mpqdir_test PRIVATE D2_MPQDIR_TEST_GAMEDATA=1)
            target_link_libraries(d2_mpqdir_test PRIVATE SDL3::SDL3)
        endif()
    endif()
    foreach(_t d2_win32posix_test d2_win32posix_crt_test d2_mpqdir_test d2_smem_test d2_fogmem_test
               d2_scomp_test d2_unicode_format_test d2_sockets_test d2_directsound_test d2_uni_test
               d2_user_test d2_pad_test d2_phone_setup_test
               d2_phone_setup_folder_test d2_mod_library_test d2_character_move_test d2_stash_file_test)
        if(TARGET ${_t})
            d2_add_test(${_t} ${_t})
        endif()
    endforeach()
    if(TARGET d2_restore_test)
        foreach(_part RANGE 0 9)  # it is killed at every step: ten parts run side by side
            d2_add_test(d2_restore_test_${_part} d2_restore_test ARGS part ${_part} 10)
        endforeach()
    endif()
    if(TARGET d2_bink_test)
        d2_add_test(d2_bink_test d2_bink_test SKIP_REGULAR_EXPRESSION "SKIP: no \\.bik movies"
            ENV "REDIVIVUS_TEST_BIK_DIR=$ENV{REDIVIVUS_TEST_BIK_DIR}")
    endif()
    # The tests of playing over Wi-Fi: one file a part, so that parts can be built side by side.
    file(GLOB _wifi_tests CONFIGURE_DEPENDS LIST_DIRECTORIES false "${CMAKE_SOURCE_DIR}/cmake/wifi/*.cmake")
    foreach(_t IN LISTS _wifi_tests)
        include("${_t}")
    endforeach()
endfunction()
