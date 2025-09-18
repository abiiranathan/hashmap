#ifndef SWISS_HASHMAP_H
#define SWISS_HASHMAP_H

#include <stdbool.h>  // for bool
#include <stdint.h>   // for uint64_t
#include <stdlib.h>   // for size_t

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Function pointer types for key operations.
 */
typedef uint64_t (*hash_fn_t)(const void* key, size_t key_size);
typedef bool (*key_eq_fn_t)(const void* key1, size_t key1_size, const void* key2, size_t key2_size);
typedef void (*key_free_fn_t)(void* key);
typedef void (*value_free_fn_t)(void* value);

/**
 * Opaque hashmap structure.
 * Implementation details are hidden in the source file.
 */
typedef struct hashmap_t hashmap_t;

/**
 * Result structure for hashmap operations.
 */
typedef struct {
    bool success;
    void* value;
} hashmap_result_t;

/**
 * Creates a new Swiss table hashmap with incremental rehashing.
 * @param initial_capacity Initial capacity of the hashmap.
 * @param hash_fn Hash function for keys (NULL for default FNV-1a).
 * @param key_eq_fn Key equality function (NULL for default memcmp).
 * @param key_free_fn Key cleanup function (optional, can be NULL).
 * @param value_free_fn Value cleanup function (optional, can be NULL).
 * @return Pointer to new hashmap on success, NULL on failure.
 * @note Caller must free the returned hashmap using hashmap_destroy().
 */
hashmap_t* hashmap_create(size_t initial_capacity, hash_fn_t hash_fn, key_eq_fn_t key_eq_fn,
                          key_free_fn_t key_free_fn, value_free_fn_t value_free_fn);

/**
 * Destroys a hashmap and frees all associated memory.
 * @param map Pointer to hashmap to destroy (can be NULL).
 * @note This will call key_free_fn and value_free_fn for all remaining pairs.
 */
void hashmap_destroy(hashmap_t* map);

/**
 * Inserts or updates a key-value pair in the hashmap.
 * Performs incremental rehashing automatically when needed.
 * @param map Pointer to hashmap.
 * @param key Pointer to key data.
 * @param key_size Size of key in bytes.
 * @param value Pointer to value data.
 * @param value_size Size of value in bytes (unused if value_size was set in create).
 * @return Result structure indicating success and any previous value.
 * @note The hashmap takes ownership of key and value pointers.
 */
hashmap_result_t hashmap_insert(hashmap_t* map, void* key, size_t key_size, void* value);

/**
 * Looks up a value by key in the hashmap.
 * Performs incremental rehashing automatically during lookup.
 * @param map Pointer to hashmap.
 * @param key Pointer to key data.
 * @param key_size Size of key in bytes.
 * @return Result structure with found value or NULL if not found.
 */
hashmap_result_t hashmap_get(hashmap_t* map, const void* key, size_t key_size);

/**
 * Removes a key-value pair from the hashmap.
 * Performs incremental rehashing automatically during removal.
 * @param map Pointer to hashmap.
 * @param key Pointer to key data.
 * @param key_size Size of key in bytes.
 * @return Result structure with removed value or NULL if not found.
 * @note true on success or false on failure.
 */
bool hashmap_remove(hashmap_t* map, const void* key, size_t key_size);

/**
 * Gets the current number of key-value pairs in the hashmap.
 * @param map Pointer to hashmap.
 * @return Number of pairs, or 0 if map is NULL.
 */
size_t hashmap_size(const hashmap_t* map);

/**
 * Gets the current load factor of the hashmap.
 * @param map Pointer to hashmap.
 * @return Load factor as a float between 0.0 and 1.0.
 */
float hashmap_load_factor(const hashmap_t* map);

/**
 * Checks if incremental rehashing is currently active.
 * @param map Pointer to hashmap.
 * @return True if rehashing is in progress.
 */
bool hashmap_is_rehashing(const hashmap_t* map);

#ifdef __cplusplus
}
#endif

#endif /* SWISS_HASHMAP_H */
