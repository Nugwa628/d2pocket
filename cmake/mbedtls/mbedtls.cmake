# D2_WIFI_PLAY and d2_mbedtls: Wi-Fi play and its encryption, only if D2_MBEDTLS_DIR names the Mbed TLS source that android/get-mbedtls.sh unpacks.
include_guard(GLOBAL)

set(D2_MBEDTLS_VERSION 4.1.2)
set(D2_MBEDTLS_DIR "" CACHE PATH "The unpacked source of Mbed TLS ${D2_MBEDTLS_VERSION} (android/get-mbedtls.sh). Empty: no Wi-Fi play.")
set(D2_MBEDTLS_OURS "${CMAKE_CURRENT_LIST_DIR}")

if(D2_MBEDTLS_DIR STREQUAL "")
    message(STATUS "Wi-Fi play is LEFT OUT: no Mbed TLS. Run android/get-mbedtls.sh <folder> and configure with -DD2_MBEDTLS_DIR=<folder>")
    set(D2_WIFI_PLAY OFF)
    add_library(d2_mbedtls INTERFACE)
    return()
endif()

set(_build_info "${D2_MBEDTLS_DIR}/include/mbedtls/build_info.h")
if(NOT EXISTS "${_build_info}")
    message(FATAL_ERROR "D2_MBEDTLS_DIR=${D2_MBEDTLS_DIR} is not the source of Mbed TLS (android/get-mbedtls.sh makes it)")
endif()
file(STRINGS "${_build_info}" _version REGEX "^#define MBEDTLS_VERSION_STRING +\"")
if(NOT _version MATCHES "\"${D2_MBEDTLS_VERSION}\"")
    message(FATAL_ERROR "D2_MBEDTLS_DIR=${D2_MBEDTLS_DIR} is not Mbed TLS ${D2_MBEDTLS_VERSION}: ${_version}")
endif()

# The sources that give code with our configuration.
set(_sources
    library/mps_reader.c
    library/ssl_ciphersuites.c
    library/ssl_client.c
    library/ssl_msg.c
    library/ssl_tls.c
    library/ssl_tls12_client.c
    library/ssl_tls12_server.c
    library/ssl_tls13_client.c
    library/ssl_tls13_generic.c
    library/ssl_tls13_keys.c
    library/ssl_tls13_server.c
    tf-psa-crypto/core/psa_crypto.c
    tf-psa-crypto/core/psa_crypto_client.c
    tf-psa-crypto/core/psa_crypto_driver_wrappers_no_static.c
    tf-psa-crypto/core/psa_crypto_random.c
    tf-psa-crypto/core/psa_crypto_slot_management.c
    tf-psa-crypto/core/psa_util.c
    tf-psa-crypto/drivers/builtin/src/aes.c
    tf-psa-crypto/drivers/builtin/src/aesce.c
    tf-psa-crypto/drivers/builtin/src/aesni.c
    tf-psa-crypto/drivers/builtin/src/bignum.c
    tf-psa-crypto/drivers/builtin/src/bignum_core.c
    tf-psa-crypto/drivers/builtin/src/block_cipher.c
    tf-psa-crypto/drivers/builtin/src/ccm.c
    tf-psa-crypto/drivers/builtin/src/ctr_drbg.c
    tf-psa-crypto/drivers/builtin/src/ecjpake.c
    tf-psa-crypto/drivers/builtin/src/ecp.c
    tf-psa-crypto/drivers/builtin/src/ecp_curves.c
    tf-psa-crypto/drivers/builtin/src/entropy.c
    tf-psa-crypto/drivers/builtin/src/entropy_poll.c
    tf-psa-crypto/drivers/builtin/src/psa_crypto_aead.c
    tf-psa-crypto/drivers/builtin/src/psa_crypto_cipher.c
    tf-psa-crypto/drivers/builtin/src/psa_crypto_ecp.c
    tf-psa-crypto/drivers/builtin/src/psa_crypto_hash.c
    tf-psa-crypto/drivers/builtin/src/psa_crypto_mac.c
    tf-psa-crypto/drivers/builtin/src/psa_crypto_pake.c
    tf-psa-crypto/drivers/builtin/src/psa_crypto_rsa.c
    tf-psa-crypto/drivers/builtin/src/psa_util_internal.c
    tf-psa-crypto/drivers/builtin/src/sha256.c
    tf-psa-crypto/extras/md.c
    tf-psa-crypto/platform/platform_util.c
    tf-psa-crypto/platform/threading.c
    tf-psa-crypto/utilities/constant_time.c)

# Every file in the folders the compiler searches, with its SHA-256 in the release: none changed, none missing, none added.
set(_list "${D2_MBEDTLS_OURS}/mbedtls-${D2_MBEDTLS_VERSION}.sha256")
file(STRINGS "${_list}" _lines)
set(_listed)
foreach(_line IN LISTS _lines)
    if(NOT _line MATCHES "^([0-9a-f]+)  ([^ ]+)$")
        message(FATAL_ERROR "${_list}: bad line: ${_line}")
    endif()
    set(_want "${CMAKE_MATCH_1}")
    set(_name "${CMAKE_MATCH_2}")
    set(_file "${D2_MBEDTLS_DIR}/${_name}")
    if(NOT EXISTS "${_file}")
        message(FATAL_ERROR "D2_MBEDTLS_DIR=${D2_MBEDTLS_DIR}: ${_name} is missing")
    endif()
    file(SHA256 "${_file}" _have)
    if(NOT _have STREQUAL _want)
        message(FATAL_ERROR "D2_MBEDTLS_DIR=${D2_MBEDTLS_DIR}: ${_name} is not as in the release of Mbed TLS ${D2_MBEDTLS_VERSION}")
    endif()
    list(APPEND _listed "${_name}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_file}")
endforeach()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_list}")
set(_there)
foreach(_folder include library tf-psa-crypto/include tf-psa-crypto/core tf-psa-crypto/dispatch
        tf-psa-crypto/drivers/builtin tf-psa-crypto/extras tf-psa-crypto/platform tf-psa-crypto/utilities)
    file(GLOB_RECURSE _files RELATIVE "${D2_MBEDTLS_DIR}" CONFIGURE_DEPENDS "${D2_MBEDTLS_DIR}/${_folder}/*")
    list(APPEND _there ${_files})
endforeach()
list(REMOVE_ITEM _there ${_listed})
if(_there)
    message(FATAL_ERROR "D2_MBEDTLS_DIR=${D2_MBEDTLS_DIR}: not in the release of Mbed TLS ${D2_MBEDTLS_VERSION}: ${_there}")
endif()
set(D2_MBEDTLS_SOURCES)
foreach(_name IN LISTS _sources)
    if(NOT _name IN_LIST _listed)
        message(FATAL_ERROR "${_list} does not name ${_name}")
    endif()
    list(APPEND D2_MBEDTLS_SOURCES "${D2_MBEDTLS_DIR}/${_name}")
endforeach()

# The licence page's text, declared in Source/StormMac/Win32Posix/WifiPlay.h.
file(READ "${D2_MBEDTLS_DIR}/LICENSE" D2_MBEDTLS_LICENCE)
set(D2_MBEDTLS_LICENCE_CPP "${CMAKE_CURRENT_BINARY_DIR}/mbedtls/Licence.cpp")
file(CONFIGURE OUTPUT "${D2_MBEDTLS_LICENCE_CPP}" @ONLY CONTENT [[
// Made from Mbed TLS's LICENSE by cmake/mbedtls/mbedtls.cmake.
namespace Win32Posix::Wifi {
const char* LicenceCredit();
const char* LicenceText();
const char* LicenceCredit() { return "Mbed TLS, Copyright The Mbed TLS Contributors, used under Apache-2.0"; }
const char* LicenceText() { return R"LICENCE(@D2_MBEDTLS_LICENCE@)LICENCE"; }
}
]])

# What a unit needs to include the library's headers; nothing else of the build gets it.
set(D2_MBEDTLS_DEFINES WIFI_NO_CERT
    "MBEDTLS_CONFIG_FILE=\"config/mbedtls_config.h\"" "TF_PSA_CRYPTO_CONFIG_FILE=\"config/crypto_config.h\"")
set(D2_MBEDTLS_INCLUDES "${D2_MBEDTLS_OURS}" "${D2_MBEDTLS_DIR}/include"
    "${D2_MBEDTLS_DIR}/tf-psa-crypto/include" "${D2_MBEDTLS_DIR}/tf-psa-crypto/drivers/builtin/include")

# d2_mbedtls_library(<name> [<definition>...]): the library, or another one for a fuzzer; <name>_headers is for tests that include its headers.
function(d2_mbedtls_library _name)
    add_library(${_name} STATIC EXCLUDE_FROM_ALL ${D2_MBEDTLS_SOURCES})
    set_target_properties(${_name} PROPERTIES POSITION_INDEPENDENT_CODE ON
        C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
    add_library(${_name}_headers INTERFACE)
    target_compile_definitions(${_name}_headers INTERFACE ${D2_MBEDTLS_DEFINES} ${ARGN})
    target_include_directories(${_name}_headers SYSTEM INTERFACE ${D2_MBEDTLS_INCLUDES})
    target_compile_definitions(${_name} PRIVATE ${D2_MBEDTLS_DEFINES} ${ARGN})
    set(_crypto "${D2_MBEDTLS_DIR}/tf-psa-crypto")
    target_include_directories(${_name} PRIVATE ${D2_MBEDTLS_INCLUDES}
        "${D2_MBEDTLS_DIR}/library" "${_crypto}/core" "${_crypto}/dispatch" "${_crypto}/drivers/builtin/src"
        "${_crypto}/extras" "${_crypto}/platform" "${_crypto}/utilities")
    # Optimised in every build, as measured in the encryption proof.
    target_compile_options(${_name} PRIVATE -O2 -w -fvisibility=hidden -ffunction-sections -fdata-sections)
    target_link_libraries(${_name} PRIVATE Threads::Threads)
endfunction()

find_package(Threads REQUIRED)
d2_mbedtls_library(d2_mbedtls)
target_sources(d2_mbedtls PRIVATE "${D2_MBEDTLS_LICENCE_CPP}")

set(_isystem)
foreach(_dir IN LISTS D2_MBEDTLS_INCLUDES)
    list(APPEND _isystem -isystem "${_dir}")
endforeach()
set_source_files_properties("${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/WifiTls.cpp" PROPERTIES
    COMPILE_DEFINITIONS "${D2_MBEDTLS_DEFINES}" COMPILE_OPTIONS "${_isystem}")

# The app's version, for what the phones tell each other about themselves; build.gradle is the only place that has it.
set(_gradle "${D2_MBEDTLS_OURS}/../../android/app/build.gradle")
file(STRINGS "${_gradle}" _version_names REGEX "^ *versionName *=")
if(NOT _version_names MATCHES "^ *versionName *= *\"([0-9A-Za-z.-]+)\" *$")
    message(FATAL_ERROR "android/app/build.gradle: not exactly one line versionName = \"...\": ${_version_names}")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_gradle}")
set_source_files_properties("${CMAKE_SOURCE_DIR}/Source/StormMac/Win32Posix/WifiGate.cpp" PROPERTIES
    COMPILE_DEFINITIONS "D2_APP_VERSION=\"${CMAKE_MATCH_1}\"")

# For the whole build, so that every unit sees the same value.
set(D2_WIFI_PLAY ON)
add_compile_definitions(D2_WIFI_PLAY=1)
message(STATUS "Wi-Fi play is built in, with Mbed TLS ${D2_MBEDTLS_VERSION} from ${D2_MBEDTLS_DIR}")
