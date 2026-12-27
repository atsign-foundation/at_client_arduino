/*
 * The atchops sources the atclient under test signs and encodes with,
 * in their own translation unit so that their file-local names cannot
 * collide with the atclient sources in test_sources.c.
 */
#include "../../src/atchops_mbedtls.c"
#include "../../src/atchops_base64.c"
#include "../../src/atchops_hex.c"
#include "../../src/atchops_sha.c"
#include "../../src/atchops_iv.c"
#include "../../src/atchops_aes.c"
#include "../../src/atchops_aes_ctr.c"
#include "../../src/atchops_rsa_key.c"
#include "../../src/atchops_rsa.c"
#include "../../src/atchops_utf8.c"
