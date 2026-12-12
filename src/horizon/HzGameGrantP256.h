#pragma once
#include "HzGameGrant.h"
#include <mbedtls/ecdsa.h>
#include <mbedtls/sha256.h>

#if !defined(MBEDTLS_ECDSA_C) || !defined(MBEDTLS_ECP_DP_SECP256R1_ENABLED) || !defined(MBEDTLS_SHA256_C)
#error "Game assignments require ECDSA P-256 and SHA-256"
#endif

namespace HzGameGrant {
struct PinnedP256 {
    uint8_t point[65]{}; // SEC1 uncompressed public key provisioned by the operator
    bool operator()(const uint8_t *body, size_t length, const uint8_t *keyId, const uint8_t *signature) const
    {
        uint8_t digest[32];
        if (point[0] != 4 || mbedtls_sha256(point, sizeof(point), digest, 0) ||
            memcmp(digest, keyId, sizeof(digest)) || mbedtls_sha256(body, length, digest, 0))
            return false;
        mbedtls_ecp_group group;
        mbedtls_ecp_point pub;
        mbedtls_mpi r, s;
        mbedtls_ecp_group_init(&group);
        mbedtls_ecp_point_init(&pub);
        mbedtls_mpi_init(&r);
        mbedtls_mpi_init(&s);
        const bool ok = mbedtls_ecp_group_load(&group, MBEDTLS_ECP_DP_SECP256R1) == 0 &&
            mbedtls_ecp_point_read_binary(&group, &pub, point, sizeof(point)) == 0 &&
            mbedtls_ecp_check_pubkey(&group, &pub) == 0 &&
            mbedtls_mpi_read_binary(&r, signature, 32) == 0 &&
            mbedtls_mpi_read_binary(&s, signature + 32, 32) == 0 &&
            mbedtls_ecdsa_verify(&group, digest, sizeof(digest), &pub, &r, &s) == 0;
        mbedtls_mpi_free(&s);
        mbedtls_mpi_free(&r);
        mbedtls_ecp_point_free(&pub);
        mbedtls_ecp_group_free(&group);
        return ok;
    }
};
} // namespace HzGameGrant
