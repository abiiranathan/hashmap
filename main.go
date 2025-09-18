package main

import (
	"fmt"
	"math/rand"
	"runtime"
	"sync"
	"time"
)

const (
	PerfTestSize  = 1000000
	MaxKeyLength  = 64
	TestBatchSize = 100000
)

type testPair struct {
	key   string
	value int
}

// generateRandomKey generates a random string key of specified length
func generateRandomKey(length int) string {
	const charset = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
	b := make([]byte, length)
	for i := range b {
		b[i] = charset[rand.Intn(len(charset))]
	}
	return string(b)
}

// testBasicOperations tests basic map operations
func testBasicOperations() {
	fmt.Println("Testing basic operations...")

	m := make(map[string]int)

	// Test insertions
	m["hello"] = 42
	m["world"] = 84

	if len(m) != 2 {
		panic("Expected map size 2")
	}

	// Test lookups
	if val, exists := m["hello"]; !exists || val != 42 {
		panic("Lookup failed for 'hello'")
	}

	if val, exists := m["world"]; !exists || val != 84 {
		panic("Lookup failed for 'world'")
	}

	if _, exists := m["nonexistent"]; exists {
		panic("Unexpected key found")
	}

	// Test updates
	m["hello"] = 100
	if val, exists := m["hello"]; !exists || val != 100 {
		panic("Update failed for 'hello'")
	}

	// Test removal
	delete(m, "hello")
	if _, exists := m["hello"]; exists {
		panic("Remove failed for 'hello'")
	}

	if len(m) != 1 {
		panic("Expected map size 1 after removal")
	}

	delete(m, "nonexistent") // Should not panic

	fmt.Println("✓ Basic operations test passed")
}

// benchmarkInsertions benchmarks map insertion performance
func benchmarkInsertions() {
	fmt.Printf("Benchmarking insertions with %d items...\n", PerfTestSize)

	// Pre-generate test data
	keys := make([]string, PerfTestSize)
	for i := 0; i < PerfTestSize; i++ {
		keys[i] = generateRandomKey(20)
	}

	start := time.Now()
	m := make(map[string]int, 1024) // Pre-allocate some capacity

	for i, key := range keys {
		m[key] = i
	}

	elapsed := time.Since(start)

	fmt.Printf("  Inserted %d items in %v\n", PerfTestSize, elapsed)
	fmt.Printf("  Rate: %.0f insertions/second\n",
		float64(PerfTestSize)/elapsed.Seconds())
	fmt.Printf("  Final size: %d\n", len(m))
	fmt.Println("✓ Insertion benchmark completed")
}

// benchmarkLookups benchmarks map lookup performance
func benchmarkLookups() {
	fmt.Printf("Benchmarking lookups with %d items...\n", PerfTestSize)

	m := make(map[string]int, 1024)

	// Pre-generate and insert test data
	keys := make([]string, PerfTestSize)
	for i := 0; i < PerfTestSize; i++ {
		key := generateRandomKey(20)
		keys[i] = key
		m[key] = i
	}

	fmt.Printf("  Setup complete. Size: %d\n", len(m))

	// Benchmark successful lookups
	start := time.Now()
	for i, key := range keys {
		if val, exists := m[key]; !exists || val != i {
			panic("Lookup failed")
		}
	}
	elapsed := time.Since(start)

	fmt.Printf("  Performed %d successful lookups in %v\n", PerfTestSize, elapsed)
	fmt.Printf("  Rate: %.0f lookups/second\n",
		float64(PerfTestSize)/elapsed.Seconds())

	// Benchmark failed lookups
	missingKeys := make([]string, PerfTestSize)
	for i := 0; i < PerfTestSize; i++ {
		missingKeys[i] = generateRandomKey(25) // Different length to avoid collisions
	}

	start = time.Now()
	for _, key := range missingKeys {
		if _, exists := m[key]; exists {
			panic("Unexpected key found")
		}
	}
	elapsed = time.Since(start)

	fmt.Printf("  Performed %d failed lookups in %v\n", PerfTestSize, elapsed)
	fmt.Printf("  Rate: %.0f failed lookups/second\n",
		float64(PerfTestSize)/elapsed.Seconds())
	fmt.Println("✓ Lookup benchmark completed")
}

// stressTest performs mixed operations stress test
func stressTest() {
	fmt.Println("Running stress test with mixed operations...")

	m := make(map[string]int)
	activeKeys := make([]string, 0, 100000)

	rand.Seed(42) // Reproducible random sequence

	insertCount := 0
	updateCount := 0
	removeCount := 0
	lookupCount := 0

	for i := 0; i < 100000; i++ {
		op := rand.Intn(100)

		if op < 60 && len(activeKeys) < 90000 {
			// 60% chance of insert/update
			key := generateRandomKey(10 + rand.Intn(20))
			if _, exists := m[key]; exists {
				// Update
				m[key] = i
				updateCount++
			} else {
				// Insert
				m[key] = i
				activeKeys = append(activeKeys, key)
				insertCount++
			}

		} else if op < 80 && len(activeKeys) > 0 {
			// 20% chance of removal
			idx := rand.Intn(len(activeKeys))
			key := activeKeys[idx]
			delete(m, key)
			removeCount++

			// Remove from active keys
			activeKeys[idx] = activeKeys[len(activeKeys)-1]
			activeKeys = activeKeys[:len(activeKeys)-1]

		} else if len(activeKeys) > 0 {
			// 20% chance of lookup
			idx := rand.Intn(len(activeKeys))
			key := activeKeys[idx]
			if _, exists := m[key]; !exists {
				panic("Key should exist")
			}
			lookupCount++
		}

		// Occasional status update
		if i%10000 == 0 {
			fmt.Printf("  Progress: %d/100000 ops, size: %d\n", i, len(m))
		}
	}

	fmt.Printf("  Final statistics:\n")
	fmt.Printf("    Inserts: %d\n", insertCount)
	fmt.Printf("    Updates: %d\n", updateCount)
	fmt.Printf("    Removes: %d\n", removeCount)
	fmt.Printf("    Lookups: %d\n", lookupCount)
	fmt.Printf("    Final size: %d\n", len(m))
	fmt.Println("✓ Stress test completed")
}

// benchmarkMemoryUsage benchmarks memory usage patterns
func benchmarkMemoryUsage() {
	fmt.Println("Benchmarking memory usage patterns...")

	// Test with different load factors
	sizes := []int{1000, 10000, 100000, 1000000}

	for _, size := range sizes {
		start := time.Now()
		m := make(map[string]int, size)

		for i := 0; i < size; i++ {
			key := fmt.Sprintf("key_%d_%d", i, rand.Intn(1000))
			m[key] = i
		}

		elapsed := time.Since(start)

		// Sample some memory characteristics
		var memStats runtime.MemStats
		runtime.ReadMemStats(&memStats)

		fmt.Printf("  Size: %d, Time: %v, HeapAlloc: %.2f MB\n",
			size, elapsed, float64(memStats.HeapAlloc)/1024/1024)
	}
	fmt.Println("✓ Memory usage benchmark completed")
}

// benchmarkConcurrentAccess benchmarks concurrent access patterns
func benchmarkConcurrentAccess() {
	fmt.Println("Benchmarking concurrent access...")

	m := make(map[string]int)
	for i := 0; i < 10000; i++ {
		key := generateRandomKey(15)
		m[key] = i
	}

	// Use sync.Mutex for thread-safe access
	var mu sync.Mutex
	start := time.Now()

	var wg sync.WaitGroup
	workers := 4
	opsPerWorker := 25000

	for w := 0; w < workers; w++ {
		wg.Add(1)
		go func(workerID int) {
			defer wg.Done()
			for i := 0; i < opsPerWorker; i++ {
				op := rand.Intn(100)
				key := generateRandomKey(15 + rand.Intn(10))

				mu.Lock()
				if op < 70 {
					// 70% reads
					_ = m[key]
				} else if op < 90 {
					// 20% writes
					m[key] = workerID*1000000 + i
				} else {
					// 10% deletes
					delete(m, key)
				}
				mu.Unlock()
			}
		}(w)
	}

	wg.Wait()
	elapsed := time.Since(start)

	totalOps := workers * opsPerWorker
	fmt.Printf("  Performed %d concurrent operations in %v\n", totalOps, elapsed)
	fmt.Printf("  Rate: %.0f ops/second\n", float64(totalOps)/elapsed.Seconds())
	fmt.Println("✓ Concurrent access benchmark completed")
}

func main() {
	fmt.Println("Go Map Performance Benchmark Suite")
	fmt.Println("===================================")
	fmt.Println()

	rand.Seed(time.Now().UnixNano())

	// Run all benchmarks
	testBasicOperations()
	fmt.Println()

	benchmarkInsertions()
	fmt.Println()

	benchmarkLookups()
	fmt.Println()

	stressTest()
	fmt.Println()

	benchmarkMemoryUsage()
	fmt.Println()

	benchmarkConcurrentAccess()
	fmt.Println()

	fmt.Println("🎉 All Go map benchmarks completed successfully!")
	fmt.Println("Compare these results with your C Swiss table implementation.")
}
