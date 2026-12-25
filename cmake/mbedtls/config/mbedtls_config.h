// The smallest TLS part for D2Pocket's Wi-Fi play. Everything not named here is off.
#pragma once
#define MBEDTLS_CONFIG_VERSION 0x04000000

#define MBEDTLS_SSL_TLS_C
#define MBEDTLS_SSL_CLI_C
#define MBEDTLS_SSL_SRV_C
// Without it a wrong PIN looks like a lost connection to the guest.
#define MBEDTLS_SSL_ALL_ALERT_MESSAGES

// PIN on: TLS 1.2 with J-PAKE.
#define MBEDTLS_SSL_PROTO_TLS1_2
#define MBEDTLS_KEY_EXCHANGE_ECJPAKE_ENABLED
#define MBEDTLS_SSL_EXTENDED_MASTER_SECRET

// Join again, collect: TLS 1.3 with a secret and fresh keys. The mode without fresh keys stays off.
#define MBEDTLS_SSL_PROTO_TLS1_3
#define MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_PSK_EPHEMERAL_ENABLED

// WIFI_NO_CERT: PIN off uses the secret's mode with a public key instead; no certificates at all.
#ifndef WIFI_NO_CERT
// PIN off: TLS 1.3 with a certificate made for this hosting.
#define MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_EPHEMERAL_ENABLED
// Never offered or accepted (see MBEDTLS_SSL_CIPHERSUITES). Mbed TLS 4.1.2 can't start a J-PAKE guest beside the line above without it.
#define MBEDTLS_KEY_EXCHANGE_ECDHE_ECDSA_ENABLED
#define MBEDTLS_X509_USE_C
#define MBEDTLS_X509_CRT_PARSE_C
#define MBEDTLS_X509_CREATE_C
#define MBEDTLS_X509_CRT_WRITE_C
#endif
#define MBEDTLS_SSL_KEEP_PEER_CERTIFICATE

#define MBEDTLS_SSL_CIPHERSUITES MBEDTLS_TLS1_3_AES_128_CCM_SHA256, MBEDTLS_TLS_ECJPAKE_WITH_AES_128_CCM_8
