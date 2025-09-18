#ifndef HASH_H
#define HASH_H

#include <string.h>
#ifdef __cplusplus
extern "C" {
#endif

/**
 * Hardware-accelerated hash with AVX2, SSE4.2, and FNV-1a fallbacks
 * Prioritizes AVX2 for maximum performance on modern CPUs
 */
#include <immintrin.h>
#include <stddef.h>
#include <stdint.h>

static inline uint64_t simd_hash(const void* data, size_t len) {
    const uint8_t* bytes = (const uint8_t*)data;
    if (len <= 8) {
        // Direct uint64_t hash for small keys
        uint64_t value = 0;
        memcpy(&value, data, len);
        return value * 0x9e3779b9;  // Fast multiply hash
    }

#ifdef __AVX2__
    // AVX2 path - process 32 bytes at a time with parallel CRC32
    if (len >= 32) {
        uint32_t crc1 = 0xFFFFFFFF;
        uint32_t crc2 = 0x12345678;
        uint32_t crc3 = 0x9ABCDEF0;
        uint32_t crc4 = 0x87654321;

        const __m256i* ymm_data = (const __m256i*)bytes;
        size_t ymm_count        = len / 32;

        // Process 32-byte chunks with 4-way parallel CRC32
        for (size_t i = 0; i < ymm_count; i++) {
            __m256i chunk = _mm256_loadu_si256(&ymm_data[i]);

            // Extract 64-bit values for CRC32 processing
            uint64_t val1 = _mm256_extract_epi64(chunk, 0);
            uint64_t val2 = _mm256_extract_epi64(chunk, 1);
            uint64_t val3 = _mm256_extract_epi64(chunk, 2);
            uint64_t val4 = _mm256_extract_epi64(chunk, 3);

            crc1 = _mm_crc32_u64(crc1, val1);
            crc2 = _mm_crc32_u64(crc2, val2 ^ 0xAAAAAAAAAAAAAAAAULL);
            crc3 = _mm_crc32_u64(crc3, val3 ^ 0x5555555555555555ULL);
            crc4 = _mm_crc32_u64(crc4, val4 ^ 0xCCCCCCCCCCCCCCCCULL);
        }

        // Process remaining bytes with single CRC32
        const uint8_t* remaining = bytes + (ymm_count * 32);
        size_t remaining_len     = len - (ymm_count * 32);

        // Handle 8-byte chunks
        const uint64_t* qwords = (const uint64_t*)remaining;
        size_t qword_count     = remaining_len / 8;

        for (size_t i = 0; i < qword_count; i++) {
            crc1 = _mm_crc32_u64(crc1, qwords[i]);
        }

        // Handle final bytes
        const uint8_t* final_bytes = remaining + (qword_count * 8);
        size_t final_len           = remaining_len - (qword_count * 8);

        for (size_t i = 0; i < final_len; i++) {
            crc1 = _mm_crc32_u8(crc1, final_bytes[i]);
        }

        // Combine all CRC values for final hash
        uint64_t result = ((uint64_t)crc1) | (((uint64_t)crc2) << 16) | (((uint64_t)crc3) << 32) |
                          (((uint64_t)crc4) << 48);
        return result;
    }
#endif

#ifdef __SSE4_2__
    // SSE4.2 fallback - original CRC32 implementation
    {
        uint32_t crc1 = 0xFFFFFFFF;
        uint32_t crc2 = 0x12345678;

        // Process 8 bytes at a time
        const uint64_t* qwords = (const uint64_t*)bytes;
        size_t qword_count     = len / 8;

        for (size_t i = 0; i < qword_count; i++) {
            crc1 = _mm_crc32_u64(crc1, qwords[i]);
            crc2 = _mm_crc32_u64(crc2, qwords[i] ^ 0xAAAAAAAAAAAAAAAAULL);
        }

        // Handle remaining bytes
        const uint8_t* remaining = bytes + (qword_count * 8);
        size_t remaining_len     = len - (qword_count * 8);

        for (size_t i = 0; i < remaining_len; i++) {
            crc1 = _mm_crc32_u8(crc1, remaining[i]);
            crc2 = _mm_crc32_u8(crc2, remaining[i]);
        }

        return ((uint64_t)crc1) | (((uint64_t)crc2) << 32);
    }
#else
    // Final fallback to optimized FNV-1a with AVX2 if available for XOR/multiply
    {
#ifdef __AVX2__
        // AVX2-optimized FNV-1a for large data
        if (len >= 32) {
            const __m256i fnv_prime = _mm256_set1_epi64x(1099511628211ULL);
            __m256i hash_vec        = _mm256_set1_epi64x(14695981039346656037ULL);

            const __m256i* ymm_data = (const __m256i*)bytes;
            size_t ymm_count        = len / 32;

            for (size_t i = 0; i < ymm_count; i++) {
                __m256i data_chunk = _mm256_loadu_si256(&ymm_data[i]);

                // Process 4 64-bit values in parallel
                for (int j = 0; j < 4; j++) {
                    uint64_t byte_val   = _mm256_extract_epi64(data_chunk, j);
                    __m256i single_hash = _mm256_set1_epi64x(_mm256_extract_epi64(hash_vec, j));

                    // Unrolled FNV-1a for 8 bytes
                    for (int k = 0; k < 8; k++) {
                        uint8_t byte = (byte_val >> (k * 8)) & 0xFF;
                        single_hash  = _mm256_xor_si256(single_hash, _mm256_set1_epi64x(byte));
                        // Note: AVX2 doesn't have 64-bit multiply, so fall back
                        uint64_t temp = _mm256_extract_epi64(single_hash, 0) * 1099511628211ULL;
                        single_hash   = _mm256_set1_epi64x(temp);
                    }

                    hash_vec =
                        _mm256_insert_epi64(hash_vec, _mm256_extract_epi64(single_hash, 0), j);
                }
            }

            // Combine hash vector results
            uint64_t result = 0;
            for (int i = 0; i < 4; i++) {
                result ^= _mm256_extract_epi64(hash_vec, i);
            }

            // Handle remaining bytes
            const uint8_t* remaining = bytes + (ymm_count * 32);
            size_t remaining_len     = len - (ymm_count * 32);

            for (size_t i = 0; i < remaining_len; i++) {
                result ^= remaining[i];
                result *= 1099511628211ULL;
            }

            return result;
        }
#endif

        // Standard optimized FNV-1a fallback
        uint64_t hash = 14695981039346656037ULL;

        // Unroll loop for better performance
        size_t i = 0;
        for (; i + 7 < len; i += 8) {
            hash ^= bytes[i];
            hash *= 1099511628211ULL;
            hash ^= bytes[i + 1];
            hash *= 1099511628211ULL;
            hash ^= bytes[i + 2];
            hash *= 1099511628211ULL;
            hash ^= bytes[i + 3];
            hash *= 1099511628211ULL;
            hash ^= bytes[i + 4];
            hash *= 1099511628211ULL;
            hash ^= bytes[i + 5];
            hash *= 1099511628211ULL;
            hash ^= bytes[i + 6];
            hash *= 1099511628211ULL;
            hash ^= bytes[i + 7];
            hash *= 1099511628211ULL;
        }

        // Handle remaining bytes
        for (; i < len; i++) {
            hash ^= bytes[i];
            hash *= 1099511628211ULL;
        }

        return hash;
    }
#endif
}

#ifdef __cplusplus
}
#endif

#endif  // HASH_H
