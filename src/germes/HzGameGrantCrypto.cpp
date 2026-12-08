#include "germes_target.h"
#include "germes/HzGameGrantCrypto.h"

#include <string.h>
#include <mbedtls/bignum.h>
#include <mbedtls/ecp.h>
#include <mbedtls/ecdsa.h>
#include <mbedtls/sha256.h>

namespace HzGameGrantCrypto {

bool publicKeyId(const uint8_t publicKey65[65], uint8_t out32[32])
{
    if (!publicKey65 || !out32 || publicKey65[0] != 0x04)
        return false;
    return mbedtls_sha256(publicKey65, 65, out32, 0) == 0;
}

bool verifyP256(void *context, const uint8_t publicKey65[65],
                const uint8_t *message, size_t messageSize,
                const uint8_t signature64[64])
{
    (void)context;
    if (!publicKey65 || publicKey65[0] != 0x04 || (!message && messageSize) || !signature64)
        return false;

    uint8_t digest[32]{};
    if (mbedtls_sha256(message, messageSize, digest, 0) != 0)
        return false;

    mbedtls_ecp_group group;
    mbedtls_ecp_point publicPoint;
    mbedtls_mpi r, s, halfOrder;
    mbedtls_ecp_group_init(&group);
    mbedtls_ecp_point_init(&publicPoint);
    mbedtls_mpi_init(&r);
    mbedtls_mpi_init(&s);
    mbedtls_mpi_init(&halfOrder);

    bool valid = false;
    do {
        if (mbedtls_ecp_group_load(&group, MBEDTLS_ECP_DP_SECP256R1) != 0)
            break;
        if (mbedtls_ecp_point_read_binary(&group, &publicPoint, publicKey65, 65) != 0 ||
            mbedtls_ecp_check_pubkey(&group, &publicPoint) != 0)
            break;
        if (mbedtls_mpi_read_binary(&r, signature64, 32) != 0 ||
            mbedtls_mpi_read_binary(&s, signature64 + 32, 32) != 0)
            break;
        // secp256r1 order / 2. Canonical low-S avoids signature malleability.
        if (mbedtls_mpi_read_string(&halfOrder, 16,
                "7FFFFFFF800000007FFFFFFFFFFFFFFFDE737D56D38BCF4279DCE5617E3192A8") != 0)
            break;
        if (mbedtls_mpi_cmp_int(&r, 0) <= 0 || mbedtls_mpi_cmp_mpi(&r, &group.N) >= 0 ||
            mbedtls_mpi_cmp_int(&s, 0) <= 0 || mbedtls_mpi_cmp_mpi(&s, &halfOrder) > 0)
            break;
        valid = mbedtls_ecdsa_verify(&group, digest, sizeof(digest), &publicPoint, &r, &s) == 0;
    } while (false);

    mbedtls_mpi_free(&halfOrder);
    mbedtls_mpi_free(&s);
    mbedtls_mpi_free(&r);
    mbedtls_ecp_point_free(&publicPoint);
    mbedtls_ecp_group_free(&group);
    memset(digest, 0, sizeof(digest));
    return valid;
}

} // namespace HzGameGrantCrypto
