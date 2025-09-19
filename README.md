# hashmap

A **high-performance Swiss-table style hashmap** for C with **incremental rehashing**,  
SIMD-optimized lookups, and optional custom memory management.

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

---

## ✨ Features

- ⚡ **Swiss-table design** – SIMD-accelerated probing for cache-friendly lookups.
- 🔁 **Incremental rehashing** – grows gradually, avoiding long rehash pauses.
- 🧩 **Custom hooks** – plug in your own hash function, key equality, and cleanup callbacks.
- 🛡️ **Memory-safe API** – the table owns keys/values and calls your free functions on destroy.

---

## 📦 Installation

```bash
git clone https://github.com/abiiranathan/hashmap.git
cd hashmap
make            # optional: build tests/examples if you add a Makefile
````

Just include the header and link the implementation file in your project:

```c
#include "swiss_hashmap.h"
```

Compile your code together with `swiss_hashmap.c` (once you add the `.c` implementation).

---

## 🚀 Quick Start

```c
#include "swiss_hashmap.h"
#include <stdio.h>
#include <string.h>

static uint64_t simple_hash(const void *key, size_t len) {
    // Example: FNV-1a or your favorite hash
    const unsigned char *p = key;
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < len; i++) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

int main(void) {
    hashmap_t *map = hashmap_create(
        16,                       // initial capacity
        simple_hash,              // custom hash (NULL for default)
        NULL,                     // default key equality (memcmp)
        free,                     // free keys
        free                      // free values
    );

    char *key   = strdup("hello");
    char *value = strdup("world");
    hashmap_insert(map, key, strlen(key), value);

    hashmap_result_t res = hashmap_get(map, "hello", 5);
    if (res.success) {
        printf("%s\n", (char *)res.value); // prints "world"
    }

    hashmap_destroy(map);
    return 0;
}
```

---

## 🛠️ API Overview

| Function                                                  | Purpose                                    |
| --------------------------------------------------------- | ------------------------------------------ |
| `hashmap_create(cap, hash_fn, eq_fn, key_free, val_free)` | Create a new hashmap.                      |
| `hashmap_destroy(map)`                                    | Free the table and call cleanup functions. |
| `hashmap_insert(map, key, key_size, value)`               | Insert or update a key/value.              |
| `hashmap_get(map, key, key_size)`                         | Retrieve a value by key.                   |
| `hashmap_remove(map, key, key_size)`                      | Remove a key/value pair.                   |
| `hashmap_size(map)`                                       | Current number of pairs.                   |
| `hashmap_load_factor(map)`                                | Table load factor (0.0–1.0).               |
| `hashmap_is_rehashing(map)`                               | Check if incremental rehashing is active.  |

See [`swiss_hashmap.h`](swiss_hashmap.h) for detailed comments.

---

## 🔬 Design Notes

* **Swiss Table**: inspired by Abseil’s and Rust’s hashbrown—uses 8-byte control bytes and SIMD probes.
* **Incremental Rehashing**: resizing is spread over subsequent operations, eliminating latency spikes.
* **Ownership**: The hashmap takes ownership of key and value pointers you insert.

---

## 📄 License

MIT License – see [LICENSE](LICENSE) for details.

---

## 🤝 Contributing

1. Fork the repo.
2. Create a feature branch: `git checkout -b feature/your-feature`.
3. Commit your changes and open a Pull Request.

---

Made with ❤️ by [@abiiranathan](https://github.com/abiiranathan)


