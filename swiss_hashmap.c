#include <assert.h>     // for assert
#include <immintrin.h>  // for SIMD intrinsics (SSE2/AVX2)
#include <stdbool.h>    // for bool, true, false
#include <stdint.h>     // for uint8_t, uint32_t, uint64_t
#include <stdio.h>      // for fprintf, stderr
#include <stdlib.h>     // for malloc, free, aligned_alloc
#include <string.h>     // for memset, memcmp

#include "swiss_hashmap.h"

/** Maximum load factor before triggering rehash (87.5%) */
#define HASHMAP_MAX_LOAD_FACTOR 0.875

/** Minimum capacity for a hashmap */
#define HASHMAP_MIN_CAPACITY 16

/** Number of slots to rehash per operation during incremental rehashing */
#define REHASH_BATCH_SIZE 8

/** Group size for Swiss table (matches cache line / SIMD width) */
#define GROUP_SIZE 16

/** Control byte values for Swiss table metadata */
#define CTRL_EMPTY    (uint8_t)0x80  // 10000000 - empty slot
#define CTRL_DELETED  (uint8_t)0xFE  // 11111110 - deleted slot
#define CTRL_SENTINEL (uint8_t)0xFF  // 11111111 - sentinel (end of probe sequence)

// The key insight was understanding that in Swiss Tables:
//
// Full slots: 0x00 to 0x7F (high bit = 0, contains 7-bit hash fragment)
// Empty slots: 0x80 (high bit = 1)
// Deleted slots: 0xFE (high bit = 1)
// Sentinel: 0xFF (high bit = 1)

/** Extract the 7-bit hash from full hash for control byte */
#define H2(hash) ((uint8_t)((hash) & 0x7F))

/** Check if control byte represents an empty slot */
#define IS_EMPTY(ctrl) ((ctrl) == CTRL_EMPTY)

/** Check if control byte represents a deleted slot */
#define IS_DELETED(ctrl) ((ctrl) == CTRL_DELETED)

/** Check if control byte represents a full slot (has hash fragment) */
#define IS_FULL(ctrl) ((ctrl) < 0x80)  // CRITICAL FIX: Full slots have high bit = 0

/**
 * Swiss table group - contains control bytes for fast parallel scanning.
 * Aligned to 16 bytes for optimal SIMD operations.
 */
typedef struct {
    /** Control bytes indicating slot states and hash fragments */
    uint8_t ctrl[GROUP_SIZE];
} __attribute__((aligned(16))) group_t;

/**
 * Key-value pair structure.
 * Generic implementation using void pointers.
 */
typedef struct {
    /** Pointer to key data */
    void* key;

    /** Actual key size */
    size_t key_size;

    /** Pointer to value data */
    void* value;
} kvpair_t;

/**
 * Swiss table bucket structure containing groups and key-value pairs.
 */
typedef struct {
    /** Number of groups in this bucket */
    size_t group_count;
    /** Array of control byte groups for fast scanning */
    group_t* groups;
    /** Array of key-value pairs */
    kvpair_t* slots;
    /** Current number of occupied slots */
    size_t size;
    /** Total capacity (number of slots) */
    size_t capacity;
} bucket_t;

/**
 * High-performance Swiss table hashmap with incremental rehashing.
 * Thread-safe operations require external synchronization.
 */
typedef struct hashmap_t {
    bucket_t primary;              /** Primary bucket (active) */
    bucket_t secondary;            /** Secondary bucket (used during incremental rehashing) */
    hash_fn_t hash_fn;             /** Hash function for keys */
    key_eq_fn_t key_eq_fn;         /** Key equality comparison function */
    key_free_fn_t key_free_fn;     /** Key cleanup function (optional) */
    value_free_fn_t value_free_fn; /** Value cleanup function (optional) */

    /** Incremental rehashing state */
    struct {
        bool active;      /** True if rehashing is in progress */
        size_t next_slot; /** Next slot index to rehash */
    } rehash_state;
} hashmap_t;

// Forward declarations
static bool bucket_init(bucket_t* bucket, size_t capacity);
static void bucket_destroy(bucket_t* bucket, key_free_fn_t key_free, value_free_fn_t value_free);
static void advance_rehash(hashmap_t* map);

/**
 * FNV-1a hash function - fast and well-distributed.
 * @param data Pointer to data to hash.
 * @param len Length of data in bytes.
 * @return 64-bit hash value.
 */
static uint64_t fnv1a_hash(const void* data, size_t len) {
    const uint8_t* bytes = (const uint8_t*)data;
    uint64_t hash        = 14695981039346656037ULL;  // FNV offset basis

    for (size_t i = 0; i < len; i++) {
        hash ^= bytes[i];
        hash *= 1099511628211ULL;  // FNV prime
    }

    return hash;
}

/**
 * Default key equality function using memcmp.
 * @param key1 First key to compare.
 * @param key1_size Size of first key.
 * @param key2 Second key to compare.
 * @param key2_size Size of second key.
 * @return True if keys are equal.
 */
static bool default_key_eq(const void* key1, size_t key1_size, const void* key2, size_t key2_size) {
    return key1_size == key2_size && memcmp(key1, key2, key1_size) == 0;
}

/**
 * Find empty or deleted slots in a group using SIMD operations.
 * @param group Pointer to group to search.
 * @return Bitmask of available positions.
 */
static uint32_t group_match_empty_or_deleted(const group_t* group) {
    __m128i ctrl_vec = _mm_load_si128((__m128i*)group->ctrl);

    // Create vectors for empty and deleted bytes
    __m128i empty_vec   = _mm_set1_epi8((char)CTRL_EMPTY);
    __m128i deleted_vec = _mm_set1_epi8((char)CTRL_DELETED);

    // Compare for empty and deleted slots
    __m128i cmp_empty   = _mm_cmpeq_epi8(ctrl_vec, empty_vec);
    __m128i cmp_deleted = _mm_cmpeq_epi8(ctrl_vec, deleted_vec);

    // Combine the comparisons
    __m128i cmp = _mm_or_si128(cmp_empty, cmp_deleted);

    return (uint32_t)_mm_movemask_epi8(cmp);
}

/**
 * Find matching slots in a group using SIMD operations.
 * @param group Pointer to group to search.
 * @param hash_fragment 7-bit hash fragment to match.
 * @return Bitmask of matching positions.
 */
static uint32_t group_match(const group_t* group, uint8_t hash_fragment) {
    // Load 16 control bytes into SIMD register
    __m128i ctrl_vec = _mm_load_si128((__m128i*)group->ctrl);

    // Create vector with hash fragment replicated 16 times
    __m128i hash_vec = _mm_set1_epi8((char)hash_fragment);

    // Compare all bytes in parallel
    __m128i cmp = _mm_cmpeq_epi8(ctrl_vec, hash_vec);

    // Convert comparison result to bitmask
    return (uint32_t)_mm_movemask_epi8(cmp);
}

/**
 * Find empty slots in a group using SIMD operations.
 * @param group Pointer to group to search.
 * @return Bitmask of empty positions.
 */
static uint32_t group_match_empty(const group_t* group) {
    __m128i ctrl_vec  = _mm_load_si128((__m128i*)group->ctrl);
    __m128i empty_vec = _mm_set1_epi8((char)CTRL_EMPTY);
    __m128i cmp       = _mm_cmpeq_epi8(ctrl_vec, empty_vec);
    return (uint32_t)_mm_movemask_epi8(cmp);
}

/**
 * Get the index of the lowest set bit.
 * @param mask Bitmask to analyze.
 * @return Index of lowest set bit, or 32 if no bits set.
 */
static inline uint32_t trailing_zeros(uint32_t mask) {
    return mask > 0 ? (uint32_t)__builtin_ctz(mask) : 32;
}

/**
 * Initialize a bucket with the specified capacity.
 * @param bucket Pointer to bucket to initialize.
 * @param capacity Desired capacity (will be rounded up to multiple of GROUP_SIZE).
 * @return True on success, false on allocation failure.
 */
static bool bucket_init(bucket_t* bucket, size_t capacity) {
    if (capacity < HASHMAP_MIN_CAPACITY) {
        capacity = HASHMAP_MIN_CAPACITY;
    }

    // Round up capacity to a multiple of GROUP_SIZE
    size_t required_slots = ((capacity + GROUP_SIZE - 1) / GROUP_SIZE) * GROUP_SIZE;

    // Number of actual groups needed
    size_t required_groups = required_slots / GROUP_SIZE;

    // Add one extra group for sentinel padding
    size_t total_groups = required_groups + 1;

    bucket->capacity    = required_slots;
    bucket->size        = 0;
    bucket->group_count = required_groups;  // Only count actual usable groups

    // Allocate groups with extra sentinel group
    bucket->groups = aligned_alloc(16, total_groups * sizeof(group_t));
    if (bucket->groups == NULL) {
        return false;
    }

    bucket->slots = malloc(bucket->capacity * sizeof(kvpair_t));
    if (bucket->slots == NULL) {
        free(bucket->groups);
        return false;
    }

    // CRITICAL FIX: Initialize all control bytes properly
    // 1. Initialize all usable control bytes to EMPTY
    for (size_t i = 0; i < required_groups; i++) {
        memset(bucket->groups[i].ctrl, CTRL_EMPTY, GROUP_SIZE);
    }

    // 2. Initialize the sentinel group
    memset(bucket->groups[required_groups].ctrl, CTRL_SENTINEL, GROUP_SIZE);

    return true;
}

/**
 * Destroy a bucket and free all associated memory.
 * @param bucket Pointer to bucket to destroy.
 * @param key_free Function to free keys (optional).
 * @param value_free Function to free values (optional).
 */
static void bucket_destroy(bucket_t* bucket, key_free_fn_t key_free, value_free_fn_t value_free) {
    if (bucket == NULL) {
        return;
    }

    // Free key-value pairs if cleanup functions provided
    if (bucket->slots != NULL && bucket->groups != NULL &&
        (key_free != NULL || value_free != NULL)) {
        for (size_t i = 0; i < bucket->capacity; i++) {
            size_t group_idx = i / GROUP_SIZE;
            size_t offset    = i % GROUP_SIZE;

            // SAFETY: Bounds checking
            if (group_idx >= bucket->group_count) {
                break;  // Beyond usable groups
            }

            uint8_t ctrl = bucket->groups[group_idx].ctrl[offset];

            // CRITICAL FIX: Only process slots that are actually full
            if (IS_FULL(ctrl)) {
                kvpair_t* slot = &bucket->slots[i];

                // Additional safety: check that pointers are valid
                if (key_free != NULL && slot->key != NULL) {
                    key_free(slot->key);
                    slot->key = NULL;
                }

                if (value_free != NULL && slot->value != NULL) {
                    value_free(slot->value);
                    slot->value = NULL;
                }

                // Mark as processed to prevent double-free
                bucket->groups[group_idx].ctrl[offset] = CTRL_EMPTY;
            }
        }
    }

    // Free arrays
    if (bucket->slots != NULL) {
        free(bucket->slots);
        bucket->slots = NULL;
    }

    if (bucket->groups != NULL) {
        free(bucket->groups);
        bucket->groups = NULL;
    }

    // Reset fields
    bucket->capacity    = 0;
    bucket->size        = 0;
    bucket->group_count = 0;
}

static kvpair_t* bucket_find(const bucket_t* bucket, const void* key, size_t key_size,
                             uint64_t hash, key_eq_fn_t key_eq) {
    if (bucket->capacity == 0) {
        return NULL;
    }

    uint8_t hash_fragment = H2(hash);
    size_t group_idx      = hash % bucket->group_count;

    // Probe groups using quadratic probing
    for (size_t probe = 0; probe < bucket->group_count; probe++) {
        // Check group index boundary
        if (group_idx >= bucket->group_count) {
            group_idx = 0;  // Wrap around
        }

        const group_t* group = &bucket->groups[group_idx];

        // Find all slots with matching hash fragment
        uint32_t match_mask = group_match(group, hash_fragment);

        while (match_mask != 0) {
            uint32_t slot_offset = trailing_zeros(match_mask);
            size_t abs_idx       = group_idx * GROUP_SIZE + slot_offset;

            if (abs_idx < bucket->capacity) {
                const kvpair_t* slot = &bucket->slots[abs_idx];

                // Only consider full slots for key comparison
                if (IS_FULL(group->ctrl[slot_offset])) {
                    if (key_eq(key, key_size, slot->key, slot->key_size)) {
                        return (kvpair_t*)slot;
                    }
                }
            }

            // Clear the processed bit and continue
            match_mask &= match_mask - 1;
        }

        // Check for empty group to terminate probing
        if (group_match_empty(group) != 0) {
            break;
        }

        // Move to next group (quadratic probing)
        group_idx = (group_idx + probe + 1) % bucket->group_count;
    }

    return NULL;
}

/**
 * Insert or update a key-value pair in the bucket.
 * @param bucket Pointer to bucket for insertion.
 * @param key Key to insert.
 * @param key_size Size of key in bytes.
 * @param value Value to insert.
 * @param hash Pre-computed hash of the key.
 * @param key_eq Key equality function.
 * @param map_key_size Key size from hashmap (0 for variable size).
 * @return Pointer to the inserted/updated slot, NULL on failure.
 */
static kvpair_t* bucket_insert(bucket_t* bucket, void* key, size_t key_size, void* value,
                               uint64_t hash, key_eq_fn_t key_eq) {
    if (bucket->capacity == 0) {
        return NULL;
    }

    uint8_t hash_fragment = H2(hash);
    size_t group_idx      = hash % bucket->group_count;

    // First pass: look for existing key
    for (size_t probe = 0; probe < bucket->group_count; probe++) {
        group_t* group = &bucket->groups[group_idx];

        uint32_t match_mask = group_match(group, hash_fragment);
        while (match_mask != 0) {
            uint32_t slot_offset = trailing_zeros(match_mask);
            size_t abs_idx       = group_idx * GROUP_SIZE + slot_offset;

            if (abs_idx < bucket->capacity) {
                kvpair_t* slot = &bucket->slots[abs_idx];
                if (key_eq(key, key_size, slot->key, slot->key_size)) {
                    // Update existing slot
                    slot->value = value;
                    return slot;
                }
            }

            match_mask &= match_mask - 1;
        }

        // Check for available slot (empty or deleted)
        uint32_t available_mask = group_match_empty_or_deleted(group);
        if (available_mask != 0) {
            uint32_t slot_offset = trailing_zeros(available_mask);
            size_t abs_idx       = group_idx * GROUP_SIZE + slot_offset;

            if (abs_idx < bucket->capacity) {
                kvpair_t* slot = &bucket->slots[abs_idx];

                // Insert new key-value pair
                group->ctrl[slot_offset] = hash_fragment;
                slot->key                = key;
                slot->key_size           = key_size;
                slot->value              = value;
                bucket->size++;

                return slot;
            }
        }

        // Check if we hit an empty slot (end of probe sequence)
        if (group_match_empty(group) != 0) {
            break;
        }

        group_idx = (group_idx + probe + 1) % bucket->group_count;
    }

    return NULL;  // Bucket is full
}

/**
 * Remove a key from the bucket.
 * @param bucket Pointer to bucket for removal.
 * @param key Key to remove.
 * @param key_size Size of key in bytes.
 * @param hash Pre-computed hash of the key.
 * @param key_eq Key equality function.
 * @param map_key_size Key size from hashmap (0 for variable size).
 * @return Pointer to removed slot, NULL if not found.
 */
static kvpair_t* bucket_remove(bucket_t* bucket, const void* key, size_t key_size, uint64_t hash,
                               key_eq_fn_t key_eq) {
    kvpair_t* slot = bucket_find(bucket, key, key_size, hash, key_eq);
    if (slot == NULL) {
        return NULL;
    }

    // Calculate the control byte position
    size_t abs_idx     = (size_t)(slot - bucket->slots);
    size_t group_idx   = abs_idx / GROUP_SIZE;
    size_t slot_offset = abs_idx % GROUP_SIZE;

    // Mark as deleted
    bucket->groups[group_idx].ctrl[slot_offset] = CTRL_DELETED;
    bucket->size--;

    return slot;
}

/**
 * Perform one batch of incremental rehashing.
 * @param map Pointer to hashmap performing rehashing.
 */
static void advance_rehash(hashmap_t* map) {
    if (!map->rehash_state.active) {
        return;
    }

    bucket_t* old_bucket = &map->secondary;
    bucket_t* new_bucket = &map->primary;
    size_t rehashed      = 0;

    while (rehashed < REHASH_BATCH_SIZE && map->rehash_state.next_slot < old_bucket->capacity) {
        size_t slot_idx  = map->rehash_state.next_slot;
        size_t group_idx = slot_idx / GROUP_SIZE;
        size_t offset    = slot_idx % GROUP_SIZE;

        // Bounds check
        if (group_idx >= old_bucket->group_count) {
            map->rehash_state.next_slot++;
            continue;
        }

        uint8_t ctrl = old_bucket->groups[group_idx].ctrl[offset];

        // CRITICAL FIX: Only rehash actually full slots
        if (IS_FULL(ctrl)) {
            kvpair_t* old_slot = &old_bucket->slots[slot_idx];

            // Safety check for valid pointers
            if (old_slot->key == NULL) {
                // Already processed, mark as empty and continue
                old_bucket->groups[group_idx].ctrl[offset] = CTRL_EMPTY;
                map->rehash_state.next_slot++;
                continue;
            }

            size_t key_size = old_slot->key_size;
            uint64_t hash   = map->hash_fn(old_slot->key, key_size);

            kvpair_t* new_slot = bucket_insert(new_bucket, old_slot->key, key_size, old_slot->value,
                                               hash, map->key_eq_fn);

            if (new_slot == NULL) {
                // New bucket full - this shouldn't happen
                break;
            }

            // CRITICAL: Clear the old slot FIRST, then mark control byte
            old_slot->key      = NULL;
            old_slot->key_size = 0;
            old_slot->value    = NULL;

            // THEN mark as empty (not deleted) since we're transferring, not deleting
            old_bucket->groups[group_idx].ctrl[offset] = CTRL_EMPTY;

            old_bucket->size--;
            rehashed++;
        }

        map->rehash_state.next_slot++;
    }

    // Check if rehashing is complete
    if (map->rehash_state.next_slot >= old_bucket->capacity) {
        // All slots processed, clean up secondary bucket
        // Use NULL cleanup functions since data was transferred
        bucket_destroy(old_bucket, NULL, NULL);
        *old_bucket = (bucket_t){0};

        map->rehash_state.active    = false;
        map->rehash_state.next_slot = 0;
    }
}

/**
 * Create a new hashmap with the specified parameters.
 * @param initial_capacity Initial capacity of the hashmap.
 * @param hash_fn Hash function for keys (NULL for default).
 * @param key_eq_fn Key equality function (NULL for default).
 * @param key_free_fn Key cleanup function (optional).
 * @param value_free_fn Value cleanup function (optional).
 * @return Pointer to new hashmap on success, NULL on failure.
 */
hashmap_t* hashmap_create(size_t initial_capacity, hash_fn_t hash_fn, key_eq_fn_t key_eq_fn,
                          key_free_fn_t key_free_fn, value_free_fn_t value_free_fn) {

    hashmap_t* map = malloc(sizeof(hashmap_t));
    if (map == NULL) {
        return NULL;
    }

    // Initialize the primary bucket
    if (!bucket_init(&map->primary, initial_capacity)) {
        free(map);
        return NULL;
    }

    // Initialize secondary bucket as empty
    map->secondary = (bucket_t){0};

    // Set up function pointers
    map->hash_fn       = hash_fn != NULL ? hash_fn : fnv1a_hash;
    map->key_eq_fn     = key_eq_fn != NULL ? key_eq_fn : default_key_eq;
    map->key_free_fn   = key_free_fn;
    map->value_free_fn = value_free_fn;

    // Initialize rehashing state
    map->rehash_state.active    = false;
    map->rehash_state.next_slot = 0;

    return map;
}

/**
 * Destroy a hashmap and free all associated memory.
 * @param map Pointer to hashmap to destroy.
 */
void hashmap_destroy(hashmap_t* map) {
    if (map == NULL) {
        return;
    }

    bucket_destroy(&map->primary, map->key_free_fn, map->value_free_fn);
    bucket_destroy(&map->secondary, map->key_free_fn, map->value_free_fn);

    free(map);
}

/**
 * Insert or update a key-value pair in the hashmap.
 * @param map Pointer to hashmap.
 * @param key Pointer to key data.
 * @param key_size Size of key in bytes.
 * @param value Pointer to value data.
 * @return Result structure indicating success and previous value.
 */
hashmap_result_t hashmap_insert(hashmap_t* map, void* key, size_t key_size, void* value) {
    hashmap_result_t result = {false, NULL};
    if (map == NULL || key == NULL) {
        return result;
    }

    advance_rehash(map);
    uint64_t hash = map->hash_fn(key, key_size);

    // --- NEW, CORRECT LOGIC ---

    // Step 1: Check primary table for an existing key. If found, update it.
    kvpair_t* slot = bucket_find(&map->primary, key, key_size, hash, map->key_eq_fn);
    if (slot != NULL) {
        // Key exists in primary. Free the incoming duplicate key and the old value.
        if (map->key_free_fn) map->key_free_fn(key);
        if (map->value_free_fn) map->value_free_fn(slot->value);

        slot->value    = value;
        result.success = true;
        return result;
    }

    // Step 2: If rehashing, check secondary table. If found, update it.
    if (map->rehash_state.active) {
        slot = bucket_find(&map->secondary, key, key_size, hash, map->key_eq_fn);
        if (slot != NULL) {
            // Key exists in secondary. Free the incoming duplicate key and the old value.
            if (map->key_free_fn) map->key_free_fn(key);
            if (map->value_free_fn) map->value_free_fn(slot->value);

            slot->value    = value;
            result.success = true;
            return result;
        }
    }

    // --- Key does NOT exist in either table. Proceed with insertion. ---

    // Step 3: Check if the primary table is full. If so, start a rehash.
    // This check prevents inserting into a table that's about to be replaced.
    if (map->primary.size >= (size_t)(map->primary.capacity * HASHMAP_MAX_LOAD_FACTOR)) {
        if (!map->rehash_state.active) {
            size_t new_capacity = map->primary.capacity * 2;
            if (new_capacity == 0) new_capacity = HASHMAP_MIN_CAPACITY;

            map->secondary = map->primary;
            if (!bucket_init(&map->primary, new_capacity)) {
                map->primary   = map->secondary;
                map->secondary = (bucket_t){0};
                if (map->key_free_fn) map->key_free_fn(key);
                if (map->value_free_fn) map->value_free_fn(value);
                return result;  // Out of memory
            }
            map->rehash_state.active    = true;
            map->rehash_state.next_slot = 0;
            advance_rehash(map);  // Move some items over immediately.
        }
    }

    // Step 4: Insert the new element into the primary table.
    slot = bucket_insert(&map->primary, key, key_size, value, hash, map->key_eq_fn);
    if (slot != NULL) {
        result.success = true;
    } else {
        // This case should be rare, but if bucket_insert fails, we must free the memory.
        if (map->key_free_fn) map->key_free_fn(key);
        if (map->value_free_fn) map->value_free_fn(value);
    }

    return result;
}

/**
 * Look up a value by key in the hashmap.
 * @param map Pointer to hashmap.
 * @param key Pointer to key data.
 * @param key_size Size of key in bytes.
 * @return Result structure with found value or NULL if not found.
 */
hashmap_result_t hashmap_get(hashmap_t* map, const void* key, size_t key_size) {
    hashmap_result_t result = {false, NULL};
    if (map == NULL || key == NULL) {
        return result;
    }

    // Advance incremental rehashing
    advance_rehash(map);

    uint64_t hash = map->hash_fn(key, key_size);

    // Search primary bucket
    kvpair_t* slot = bucket_find(&map->primary, key, key_size, hash, map->key_eq_fn);
    if (slot != NULL) {
        result.success = true;
        result.value   = slot->value;
        return result;
    }

    // Search secondary bucket if rehashing
    if (map->rehash_state.active) {
        slot = bucket_find(&map->secondary, key, key_size, hash, map->key_eq_fn);
        if (slot != NULL) {
            result.success = true;
            result.value   = slot->value;
        }
    }

    return result;
}

/**
 * Remove a key-value pair from the hashmap.
 * @param map Pointer to hashmap.
 * @param key Pointer to key data.
 * @param key_size Size of key in bytes.
 * @return true if removed or false if not found or invalid arguments.
 */
bool hashmap_remove(hashmap_t* map, const void* key, size_t key_size) {
    if (map == NULL || key == NULL) {
        return false;
    }

    // Advance incremental rehashing
    advance_rehash(map);

    uint64_t hash = map->hash_fn(key, key_size);

    // Try primary bucket first
    kvpair_t* slot = bucket_remove(&map->primary, key, key_size, hash, map->key_eq_fn);
    if (slot != NULL) {
        // Free key and value if cleanup functions provided
        if (map->key_free_fn != NULL && slot->key != NULL) {
            map->key_free_fn(slot->key);
            slot->key = NULL;  // Prevent double-free
        }

        if (map->value_free_fn != NULL && slot->value != NULL) {
            map->value_free_fn(slot->value);
            slot->value = NULL;  // Prevent double-free
        }
        return true;
    }

    // Try secondary bucket if rehashing
    if (map->rehash_state.active) {
        slot = bucket_remove(&map->secondary, key, key_size, hash, map->key_eq_fn);
        if (slot != NULL) {
            // Free key and value if cleanup functions provided
            if (map->key_free_fn != NULL) {
                map->key_free_fn(slot->key);
                slot->key = NULL;  // Prevent double-free
            }
            if (map->value_free_fn != NULL) {
                map->value_free_fn(slot->value);
                slot->value = NULL;  // Prevent double-free
            }
            return true;
        }
    }
    return false;
}

/**
 * Get the current number of key-value pairs in the hashmap.
 * @param map Pointer to hashmap.
 * @return Number of pairs, or 0 if map is NULL.
 */
size_t hashmap_size(const hashmap_t* map) {
    if (map == NULL) {
        return 0;
    }

    return map->primary.size + map->secondary.size;
}

/**
 * Get the current load factor of the hashmap.
 * @param map Pointer to hashmap.
 * @return Load factor as a float between 0.0 and 1.0.
 */
float hashmap_load_factor(const hashmap_t* map) {
    if (map == NULL || map->primary.capacity == 0) {
        return 0.0f;
    }

    return (float)(hashmap_size(map) / (float)map->primary.capacity);
}

/**
 * Check if incremental rehashing is currently active.
 * @param map Pointer to hashmap.
 * @return True if rehashing is in progress.
 */
bool hashmap_is_rehashing(const hashmap_t* map) {
    return map != NULL && map->rehash_state.active;
}
