# Android native build (libmain.so): D2Uni software renderer on SDL3 and Win32Posix, NDK clang.

set(REDIVIVUS_OPENGL OFF CACHE BOOL "D2Uni software renderer only on Android Stage 1." FORCE)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Signed char matches Windows/x86; arm64 defaults to unsigned char and breaks RLE blitter counts.
# NDK r27 injects -D_FORTIFY_SOURCE=2 even in Debug builds, and Bionic activates fortify at -O0;
# disable it so decompiled string/memory operations do not abort under __BIONIC_FORTIFY.
add_compile_options(-fsigned-char -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0)
add_compile_options("$<$<COMPILE_LANGUAGE:CXX,OBJCXX>:SHELL:-include ${CMAKE_SOURCE_DIR}/Source/D2Headers/D2Arch.h>")
# Wi-Fi play, with d2_mbedtls, if D2_MBEDTLS_DIR is given.
include("${CMAKE_SOURCE_DIR}/cmake/mbedtls/mbedtls.cmake")

# VC8 had no TBAA; -fno-strict-aliasing preserves decompiled type-punned accesses under -O2.
set(D2_ANDROID_CC_FLAGS -fpascal-strings -Wno-writable-strings -ferror-limit=0 -fno-strict-aliasing)
set(D2_ANDROID_SHORTEN_FLAGS -Wshorten-64-to-32)

set(_d2_android_abi "${ANDROID_ABI}")
if(NOT _d2_android_abi AND CMAKE_ANDROID_ARCH_ABI)
    set(_d2_android_abi "${CMAKE_ANDROID_ARCH_ABI}")
endif()
if(_d2_android_abi STREQUAL "arm64-v8a" OR (NOT _d2_android_abi AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$"))
    set(D2_ANDROID_ARCH ARM64)
elseif(_d2_android_abi STREQUAL "x86_64" OR (NOT _d2_android_abi AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$"))
    set(D2_ANDROID_ARCH X64)
else()
    message(FATAL_ERROR "android-modern: unsupported ABI '${_d2_android_abi}' / processor '${CMAKE_SYSTEM_PROCESSOR}' (expected arm64-v8a or x86_64)")
endif()

find_package(Threads REQUIRED)
# NDK toolchain sets CMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY, so bypass root path for SDL3_DIR.
find_package(SDL3 CONFIG REQUIRED NO_CMAKE_FIND_ROOT_PATH)

set(D2_MODERN_MODULES
    D2Common D2CMP D2Lang D2Game D2Client Fog Storm D2Win D2gfx D2Sound D2Net D2Launch D2Hell
    D2Multi D2MCPClient Bnclient Game)
set(D2_MODERN_SOURCES)
foreach(m IN LISTS D2_MODERN_MODULES)
    file(GLOB_RECURSE _m_sources CONFIGURE_DEPENDS LIST_DIRECTORIES false
        "${CMAKE_SOURCE_DIR}/Source/${m}/*.cpp")
    list(APPEND D2_MODERN_SOURCES ${_m_sources})
    if(EXISTS "${CMAKE_SOURCE_DIR}/Source/globals/${m}.cpp")
        list(APPEND D2_MODERN_SOURCES "${CMAKE_SOURCE_DIR}/Source/globals/${m}.cpp")
    endif()
endforeach()
list(APPEND D2_MODERN_SOURCES "${CMAKE_SOURCE_DIR}/Source/globals/globals.cpp")
foreach(_crashy_unit inspectorreport win/BlizzardError BlizzardError win/DebugHelp win/Logging win/Exception Utils win/Utils win/Context win/Module win/StackTrace)
    list(APPEND D2_MODERN_SOURCES "${CMAKE_SOURCE_DIR}/3rdparty/crashy/src/${_crashy_unit}.cpp")
endforeach()
list(APPEND D2_MODERN_SOURCES "${CMAKE_SOURCE_DIR}/Redivivus/d2_static_init.cpp")
list(FILTER D2_MODERN_SOURCES EXCLUDE REGEX "/Source/(D2gfx|D2Hell)/Mac/")
list(FILTER D2_MODERN_SOURCES EXCLUDE REGEX "/Source/D2Client/Core/Lng\\.cpp$")
list(FILTER D2_MODERN_SOURCES EXCLUDE REGEX "/Source/D2Client/Warden/(WardenClient\\.cpp|NWardenClient/.*)$")
list(REMOVE_DUPLICATES D2_MODERN_SOURCES)
list(SORT D2_MODERN_SOURCES)

file(GLOB_RECURSE _modern_headers CONFIGURE_DEPENDS LIST_DIRECTORIES false
    "${CMAKE_SOURCE_DIR}/Source/*.h")
list(FILTER _modern_headers EXCLUDE REGEX
    "^${CMAKE_SOURCE_DIR}/Source/(D2OpenGL|MacSpecific|StormMac|D2Rave|D2Uni|D2Server|D2VideoTest|Launcher)/")
set(D2_MODERN_INCLUDE_DIRS "${CMAKE_SOURCE_DIR}")
foreach(h IN LISTS _modern_headers)
    get_filename_component(_dir "${h}" DIRECTORY)
    list(APPEND D2_MODERN_INCLUDE_DIRS "${_dir}")
endforeach()
list(REMOVE_DUPLICATES D2_MODERN_INCLUDE_DIRS)

function(d2_modern_game_setup _target)
    set_target_properties(${_target} PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
    target_include_directories(${_target} PRIVATE ${D2_MODERN_INCLUDE_DIRS})
    target_compile_definitions(${_target} PRIVATE D2_TARGET_CLIENT=1)
    target_compile_options(${_target} PRIVATE
        -g -fwrapv ${D2_ANDROID_CC_FLAGS}
        ${D2_ANDROID_SHORTEN_FLAGS} -Wno-ignored-attributes -Wno-deprecated-declarations
        "SHELL:-include ${CMAKE_SOURCE_DIR}/Source/D2Headers/d2_platform.h"
        -Werror=implicit-function-declaration)
endfunction()

add_library(d2_modern_objs OBJECT EXCLUDE_FROM_ALL ${D2_MODERN_SOURCES})
d2_modern_game_setup(d2_modern_objs)
target_link_libraries(d2_modern_objs PRIVATE SDL3::SDL3)

file(GLOB _uni_sources CONFIGURE_DEPENDS LIST_DIRECTORIES false "${CMAKE_SOURCE_DIR}/Source/D2Uni/Src/*.cpp")
list(FILTER _uni_sources EXCLUDE REGEX "/Source/D2Uni/Src/(dspCore|qdCore)\\.cpp$")

add_library(d2_uni_objs OBJECT EXCLUDE_FROM_ALL ${_uni_sources})
d2_modern_game_setup(d2_uni_objs)
target_link_libraries(d2_uni_objs PRIVATE SDL3::SDL3)

file(GLOB _posix_all CONFIGURE_DEPENDS LIST_DIRECTORIES false
    "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/*.cpp")
set(_posix_kernel ${_posix_all})
list(FILTER _posix_kernel INCLUDE REGEX "/Win32Posix/Kernel[^/]*\\.cpp$")
set(_posix_rest ${_posix_all})
list(FILTER _posix_rest EXCLUDE REGEX "/Win32Posix/Kernel[^/]*\\.cpp$")
set(_posix_system_only "${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/SocketsBsd.cpp")
foreach(_src IN LISTS _posix_all)
    file(STRINGS "${_src}" _reads_host REGEX "#include \"Source/StormMac/Win32Posix/Win32Posix(Host|KernelPriv)\\.h\"" LIMIT_COUNT 1)
    if(NOT _reads_host AND NOT _src IN_LIST _posix_system_only)
        set_source_files_properties("${_src}" PROPERTIES
            COMPILE_OPTIONS "-include;${CMAKE_SOURCE_DIR}/Source/D2Headers/d2_platform.h")
    endif()
endforeach()

function(d2_win32posix_setup _target)
    set_target_properties(${_target} PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS ON)
    target_include_directories(${_target} PRIVATE "${CMAKE_SOURCE_DIR}")
    target_compile_definitions(${_target} PRIVATE D2_TARGET_CLIENT=1)
    target_compile_options(${_target} PRIVATE
        -g -fwrapv ${D2_ANDROID_CC_FLAGS} ${D2_ANDROID_SHORTEN_FLAGS} -Wno-ignored-attributes
        -Wno-deprecated-declarations -Werror=implicit-function-declaration)
    target_link_libraries(${_target} PRIVATE d2_mbedtls)
endfunction()

add_library(d2_win32posix_kernel OBJECT EXCLUDE_FROM_ALL ${_posix_kernel})
d2_win32posix_setup(d2_win32posix_kernel)
target_link_libraries(d2_win32posix_kernel PRIVATE SDL3::SDL3)

set(_posix_rest_objs)
if(_posix_rest)
    add_library(d2_win32posix OBJECT EXCLUDE_FROM_ALL ${_posix_rest})
    d2_win32posix_setup(d2_win32posix)
    target_link_libraries(d2_win32posix PRIVATE SDL3::SDL3)
    set(_posix_rest_objs $<TARGET_OBJECTS:d2_win32posix>)
endif()

add_library(d2_modern_link_deps OBJECT EXCLUDE_FROM_ALL
    "${CMAKE_SOURCE_DIR}/3rdparty/modernstubs/bink_stub.cpp"
    "${CMAKE_SOURCE_DIR}/3rdparty/modernstubs/smack_stub.cpp"
    "${CMAKE_SOURCE_DIR}/3rdparty/modernstubs/crashy_posix.cpp"
    "${CMAKE_SOURCE_DIR}/Redivivus/x64/d2_ijl.cpp")
d2_win32posix_setup(d2_modern_link_deps)
target_include_directories(d2_modern_link_deps PRIVATE ${D2_MODERN_INCLUDE_DIRS})
target_include_directories(d2_modern_link_deps SYSTEM PRIVATE "${CMAKE_SOURCE_DIR}/3rdparty/stb")
set_source_files_properties("${CMAKE_SOURCE_DIR}/Redivivus/x64/d2_ijl.cpp" PROPERTIES COMPILE_OPTIONS -Wno-unused-function)

add_library(d2_modern SHARED EXCLUDE_FROM_ALL
    $<TARGET_OBJECTS:d2_modern_objs>
    $<TARGET_OBJECTS:d2_uni_objs>
    $<TARGET_OBJECTS:d2_win32posix_kernel>
    ${_posix_rest_objs}
    $<TARGET_OBJECTS:d2_modern_link_deps>)
set_target_properties(d2_modern PROPERTIES OUTPUT_NAME "main")
# Export symbols for self-dlsym (GetProcAddress) and align PT_LOAD to 16 KB for Android 15+.
target_link_options(d2_modern PRIVATE -Wl,--export-dynamic -Wl,-z,max-page-size=16384)
target_link_libraries(d2_modern PRIVATE SDL3::SDL3 log android m ${CMAKE_DL_LIBS} Threads::Threads)
target_link_libraries(d2_modern PRIVATE d2_mbedtls)
