#include <assert.h>    // for assert
#include <inttypes.h>  // for PRIu64
#include <stdio.h>     // for printf, fprintf
#include <stdlib.h>    // for malloc, free, rand, srand
#include <string.h>    // for strlen, strdup
#include <time.h>      // for clock, time

#include "swiss_hashmap.h"

#define PERF_TEST_SIZE 1000000
#define MAX_KEY_LENGTH 64

typedef struct {
    char* key;
    int value;
} test_pair_t;

static uint64_t string_hash(const void* key, size_t key_size) {
    (void)key_size;  // Unused for null-terminated strings
    const char* str = (const char*)key;
    uint64_t hash   = 5381;

    int c;
    while ((c = *str++)) {
        hash = ((hash << 5) + hash) + (uint64_t)c;  // hash * 33 + c
    }
    return hash;
}

static bool string_eq(const void* key1, size_t key1_size, const void* key2, size_t key2_size) {
    (void)key1_size;
    (void)key2_size;  // Unused
    return strcmp((const char*)key1, (const char*)key2) == 0;
}

static void string_free(void* key) {
    free(key);
}

static void int_free(void* value) {
    free(value);
}

static char* generate_random_key(size_t length) {
    char* key = malloc(length + 1);
    if (key == nullptr) {
        return nullptr;
    }

    const char charset[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";

    for (size_t i = 0; i < length; i++) {
        key[i] = charset[(size_t)(rand()) % (sizeof(charset) - 1)];
    }
    key[length] = '\0';

    return key;
}

static void test_basic_operations(void) {
    printf("Testing basic operations...\n");

    hashmap_t* map = hashmap_create(16, string_hash, string_eq, string_free, int_free);
    assert(map != nullptr);
    assert(hashmap_size(map) == 0);

    // Test insertions
    char* key1  = strdup("hello");
    int* value1 = malloc(sizeof(int));
    assert(value1);
    *value1 = 42;

    hashmap_result_t result = hashmap_insert(map, key1, strlen(key1), value1);
    assert(result.success);
    assert(hashmap_size(map) == 1);

    char* key2  = strdup("world");
    int* value2 = malloc(sizeof(int));
    assert(value2);
    *value2 = 84;

    result = hashmap_insert(map, key2, strlen(key2), value2);
    assert(result.success);
    assert(hashmap_size(map) == 2);

    // Test lookups
    result = hashmap_get(map, "hello", 5);
    assert(result.success);
    assert(*(int*)result.value == 42);

    result = hashmap_get(map, "world", 5);
    assert(result.success);
    assert(*(int*)result.value == 84);

    result = hashmap_get(map, "nonexistent", 11);
    assert(!result.success);
    assert(result.value == nullptr);

    // Test updates
    char* key1_update  = strdup("hello");
    int* value1_update = malloc(sizeof(int));
    *value1_update     = 100;

    result = hashmap_insert(map, key1_update, strlen(key1_update), value1_update);
    assert(result.success);
    assert(hashmap_size(map) == 2);  // Size shouldn't change

    result = hashmap_get(map, "hello", 5);
    assert(result.success);
    assert(*(int*)result.value == 100);

    // Test removal
    bool success;
    success = hashmap_remove(map, "hello", 5);
    assert(success);
    assert(hashmap_size(map) == 1);

    result = hashmap_get(map, "hello", 5);
    assert(!result.success);

    success = hashmap_remove(map, "nonexistent", 11);
    assert(!success);

    hashmap_destroy(map);
    printf("✓ Basic operations test passed\n");
}

/**
 * Test incremental rehashing behavior.
 */
static void test_incremental_rehashing(void) {
    printf("Testing incremental rehashing...\n");

    hashmap_t* map = hashmap_create(16, string_hash, string_eq, string_free, int_free);
    assert(map != nullptr);

    const size_t num_items = 100;
    test_pair_t* pairs     = malloc(num_items * sizeof(test_pair_t));

    // Insert enough items to trigger rehashing
    for (size_t i = 0; i < num_items; i++) {
        pairs[i].key   = generate_random_key(16);
        pairs[i].value = (int)i;

        char* key_copy = strdup(pairs[i].key);
        assert(key_copy);
        int* value_copy = malloc(sizeof(int));
        assert(value_copy);
        *value_copy = pairs[i].value;

        hashmap_result_t result = hashmap_insert(map, key_copy, strlen(key_copy), value_copy);
        assert(result.success);

        // Check if rehashing is triggered
        if (hashmap_is_rehashing(map)) {
            printf("  Rehashing triggered at size %zu, load factor: %.2f\n", hashmap_size(map),
                   hashmap_load_factor(map));
        }
    }

    assert(hashmap_size(map) == num_items);

    // Verify all items can still be found
    for (size_t i = 0; i < num_items; i++) {
        hashmap_result_t result = hashmap_get(map, pairs[i].key, strlen(pairs[i].key));
        assert(result.success);
        assert(*(int*)result.value == pairs[i].value);
    }

    // Trigger more operations to complete rehashing
    for (size_t i = 0; i < 20; i++) {
        hashmap_result_t result = hashmap_get(map, pairs[0].key, strlen(pairs[0].key));
        assert(result.success);

        if (!hashmap_is_rehashing(map)) {
            printf("  Rehashing completed after %zu additional operations\n", i + 1);
            break;
        }
    }

    assert(!hashmap_is_rehashing(map));

    // Cleanup
    for (size_t i = 0; i < num_items; i++) {
        free(pairs[i].key);
    }
    free(pairs);

    hashmap_destroy(map);
    printf("✓ Incremental rehashing test passed\n");
}

/**
 * Performance benchmark comparing insertion speed.
 */
static void benchmark_insertions(void) {
    printf("Benchmarking insertions with %d items...\n", PERF_TEST_SIZE);

    hashmap_t* map = hashmap_create(1024, string_hash, string_eq, string_free, int_free);
    assert(map != nullptr);

    // Pre-generate test data
    char** keys = malloc(PERF_TEST_SIZE * sizeof(char*));
    for (int i = 0; i < PERF_TEST_SIZE; i++) {
        keys[i] = generate_random_key(20);
    }

    clock_t start = clock();

    for (int i = 0; i < PERF_TEST_SIZE; i++) {
        char* key_copy = strdup(keys[i]);
        int* value     = malloc(sizeof(int));
        *value         = i;

        hashmap_result_t result = hashmap_insert(map, key_copy, strlen(key_copy), value);
        assert(result.success);
    }

    clock_t end    = clock();
    double elapsed = ((double)(end - start)) / CLOCKS_PER_SEC;

    printf("  Inserted %d items in %.3f seconds\n", PERF_TEST_SIZE, elapsed);
    printf("  Rate: %.0f insertions/second\n", PERF_TEST_SIZE / elapsed);
    printf("  Final size: %zu, load factor: %.2f\n", hashmap_size(map), hashmap_load_factor(map));

    // Cleanup test data
    for (int i = 0; i < PERF_TEST_SIZE; i++) {
        free(keys[i]);
    }
    free(keys);

    hashmap_destroy(map);
    printf("✓ Insertion benchmark completed\n");
}

/**
 * Performance benchmark comparing lookup speed.
 */
static void benchmark_lookups(void) {
    printf("Benchmarking lookups with %d items...\n", PERF_TEST_SIZE);

    hashmap_t* map = hashmap_create(1024, string_hash, string_eq, nullptr, nullptr);
    assert(map != nullptr);

    // Pre-generate and insert test data
    char** keys = malloc(PERF_TEST_SIZE * sizeof(char*));
    for (int i = 0; i < PERF_TEST_SIZE; i++) {
        keys[i] = generate_random_key(20);

        hashmap_result_t result =
            hashmap_insert(map, keys[i], strlen(keys[i]), (void*)(uintptr_t)i);
        assert(result.success);
    }

    // Wait for rehashing to complete
    while (hashmap_is_rehashing(map)) {
        hashmap_result_t result = hashmap_get(map, keys[0], strlen(keys[0]));
        (void)result;  // Suppress unused variable warning
    }

    printf("  Setup complete. Size: %zu, load factor: %.2f\n", hashmap_size(map),
           hashmap_load_factor(map));

    // Benchmark successful lookups
    clock_t start = clock();

    for (int i = 0; i < PERF_TEST_SIZE; i++) {
        hashmap_result_t result = hashmap_get(map, keys[i], strlen(keys[i]));
        assert(result.success);
        assert((uintptr_t)result.value == (uintptr_t)i);
    }

    clock_t end    = clock();
    double elapsed = ((double)(end - start)) / CLOCKS_PER_SEC;

    printf("  Performed %d successful lookups in %.3f seconds\n", PERF_TEST_SIZE, elapsed);
    printf("  Rate: %.0f lookups/second\n", PERF_TEST_SIZE / elapsed);

    // Benchmark failed lookups
    char** missing_keys = malloc(PERF_TEST_SIZE * sizeof(char*));
    for (int i = 0; i < PERF_TEST_SIZE; i++) {
        missing_keys[i] = generate_random_key(25);  // Different length to avoid collisions
    }

    start = clock();

    for (int i = 0; i < PERF_TEST_SIZE; i++) {
        hashmap_result_t result = hashmap_get(map, missing_keys[i], strlen(missing_keys[i]));
        assert(!result.success);
    }

    end     = clock();
    elapsed = ((double)(end - start)) / CLOCKS_PER_SEC;

    printf("  Performed %d failed lookups in %.3f seconds\n", PERF_TEST_SIZE, elapsed);
    printf("  Rate: %.0f failed lookups/second\n", PERF_TEST_SIZE / elapsed);

    // Cleanup
    for (int i = 0; i < PERF_TEST_SIZE; i++) {
        free(keys[i]);
        free(missing_keys[i]);
    }
    free(keys);
    free(missing_keys);

    hashmap_destroy(map);
    printf("✓ Lookup benchmark completed\n");
}

/**
 * Stress test with mixed operations.
 */
static void stress_test(void) {
    printf("Running stress test with mixed operations...\n");

    hashmap_t* map = hashmap_create(64, string_hash, string_eq, string_free, int_free);
    assert(map != nullptr);

    const int num_ops = 100000;
    int insert_count  = 0;
    int update_count  = 0;
    int remove_count  = 0;
    int lookup_count  = 0;

    // Keep track of keys for removal
    char** active_keys = malloc(num_ops * sizeof(char*));
    int active_count   = 0;

    srand(42);  // Reproducible random sequence

    for (int i = 0; i < num_ops; i++) {
        int op = rand() % 100;

        if (op < 60 && active_count < num_ops - 100) {
            // 60% chance of insert/update
            char* key  = generate_random_key(10 + (size_t)rand() % 20);
            int* value = malloc(sizeof(int));
            *value     = i;

            hashmap_result_t result = hashmap_get(map, key, strlen(key));
            if (result.success) {
                // Update existing key
                hashmap_insert(map, key, strlen(key), value);
                update_count++;
            } else {
                // Insert new key
                hashmap_insert(map, key, strlen(key), value);
                active_keys[active_count++] = key;
                insert_count++;
            }

        } else if (op < 80 && active_count > 0) {
            // 20% chance of removal
            int idx   = rand() % active_count;
            char* key = active_keys[idx];

            bool success = hashmap_remove(map, key, strlen(key));
            if (success) {
                remove_count++;
                active_keys[idx] = active_keys[--active_count];
            }

        } else if (active_count > 0) {
            // 20% chance of lookup
            int idx   = rand() % active_count;
            char* key = active_keys[idx];

            hashmap_result_t result = hashmap_get(map, key, strlen(key));
            assert(result.success);
            lookup_count++;
        }

        // Occasional status update
        if (i % 10000 == 0) {
            printf("  Progress: %d/%d ops, size: %zu, rehashing: %s\n", i, num_ops,
                   hashmap_size(map), hashmap_is_rehashing(map) ? "yes" : "no");
        }
    }

    printf("  Final statistics:\n");
    printf("    Inserts: %d\n", insert_count);
    printf("    Updates: %d\n", update_count);
    printf("    Removes: %d\n", remove_count);
    printf("    Lookups: %d\n", lookup_count);
    printf("    Final size: %zu\n", hashmap_size(map));
    printf("    Load factor: %.2f\n", hashmap_load_factor(map));

    // Cleanup remaining keys
    free(active_keys);

    hashmap_destroy(map);
    printf("✓ Stress test completed\n");
}

/**
 * Main function to run all tests.
 */
int main(void) {
    printf("Swiss Table Hashmap Test Suite\n");
    printf("==============================\n\n");

    // Seed random number generator
    srand((unsigned int)time(nullptr));

    // Run all tests
    test_basic_operations();
    printf("\n");

    test_incremental_rehashing();
    printf("\n");

    benchmark_insertions();
    printf("\n");

    benchmark_lookups();
    printf("\n");

    stress_test();
    printf("\n");

    printf("🎉 All tests passed successfully!\n");
    printf("The Swiss table hashmap implementation is working correctly.\n");

    return 0;
}
