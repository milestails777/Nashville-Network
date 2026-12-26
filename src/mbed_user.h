/* NT 4.0 adjustments to the default mbedTLS 3.6 configuration */
#undef MBEDTLS_NET_C
#undef MBEDTLS_TIMING_C
#undef MBEDTLS_AESNI_C
#undef MBEDTLS_PADLOCK_C
#undef MBEDTLS_PSA_CRYPTO_STORAGE_C
#undef MBEDTLS_PSA_ITS_FILE_C
#define MBEDTLS_NO_PLATFORM_ENTROPY      /* default uses BCrypt (Vista+) */
#define MBEDTLS_ENTROPY_HARDWARE_ALT     /* we feed CryptGenRandom */
#define MBEDTLS_PLATFORM_GMTIME_R_ALT    /* msvcrt on NT4 has no gmtime_s */
