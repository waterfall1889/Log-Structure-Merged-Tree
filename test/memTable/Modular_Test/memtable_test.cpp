#include "skiplist.cpp"
#include "memTable/memTable.cpp"

#include <atomic>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

int gFailures = 0;

void expect(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++gFailures;
    }
}

void expectLive(const std::optional<MemTableEntry<int>>& entry, int value, const char* message) {
    expect(entry.has_value(), message);
    if (!entry.has_value()) {
        return;
    }
    expect(!entry->isTombstone, message);
    expect(entry->value == value, message);
}

void expectTombstone(const std::optional<MemTableEntry<int>>& entry, const char* message) {
    expect(entry.has_value(), message);
    if (!entry.has_value()) {
        return;
    }
    expect(entry->isTombstone, message);
}

void testEmptyTable() {
    MemTable<int, int> table;
    expect(!table.get(0).has_value(), "missing key is absent");
    expect(!table.get(1).has_value(), "get on an empty table is empty");

    std::vector<std::pair<int, MemTableEntry<int>>> results{{99, MemTableEntry<int>(1, false)}};
    table.scan(0, 10, results);
    expect(results.empty(), "scan of an empty table clears and stays empty");
    results.push_back({99, MemTableEntry<int>(1, false)});
    table.scan(5, 1, results);
    expect(results.empty(), "inverted scan clears and stays empty");
}

void testPutGetAndOverwrite() {
    MemTable<int, int> table;
    table.put(1, 10);
    table.put(3, 30);
    table.put(2, 20);
    expectLive(table.get(1), 10, "get 1");
    expectLive(table.get(2), 20, "get 2");
    expectLive(table.get(3), 30, "get 3");
    expect(!table.get(4).has_value(), "missing key stays absent");

    table.put(2, 21);
    expectLive(table.get(2), 21, "put replaces the value");
    expect(!table.get(2)->isTombstone, "replaced entry is not a tombstone");
}

void testRemoveTombstone() {
    MemTable<int, int> table;
    table.remove(5);
    expectTombstone(table.get(5), "remove inserts a tombstone for a missing key");
    expect(!table.get(4).has_value(), "a different key stays absent");

    table.put(5, 50);
    expectLive(table.get(5), 50, "put overwrites a tombstone");

    table.put(1, 10);
    table.put(2, 20);
    table.remove(1);
    expectTombstone(table.get(1), "remove marks an existing key");
    expectLive(table.get(2), 20, "remove leaves the other key");
}

void testScan() {
    MemTable<int, int> table;
    table.put(4, 40);
    table.put(1, 10);
    table.put(2, 20);
    table.remove(2);
    table.put(3, 30);

    std::vector<std::pair<int, MemTableEntry<int>>> results{{-1, MemTableEntry<int>(7, false)}};
    table.scan(1, 4, results);
    expect(results.size() == 4, "scan clears stale results and returns the range");
    expect(results[0].first == 1 && results[0].second.value == 10 && !results[0].second.isTombstone,
           "scan includes the first key");
    expect(results[1].first == 2 && results[1].second.isTombstone, "scan keeps the tombstone");
    expect(results[2].first == 3 && results[2].second.value == 30 && !results[2].second.isTombstone,
           "scan includes the middle key");
    expect(results[3].first == 4 && results[3].second.value == 40 && !results[3].second.isTombstone,
           "scan includes the last key");

    table.scan(3, 3, results);
    expect(results.size() == 1 && results[0].first == 3, "single-key scan");
    table.scan(9, 9, results);
    expect(results.empty(), "scan of a missing key is empty");
}

void testDefaultKeyAndStrings() {
    MemTable<int, int> numbers;
    numbers.put(0, 42);
    expectLive(numbers.get(0), 42, "zero is a real key");

    MemTable<std::string, int> words;
    words.put("b", 2);
    words.put("a", 1);
    words.put("", 0);
    words.put("c", 3);
    words.remove("b");

    std::vector<std::pair<std::string, MemTableEntry<int>>> results;
    words.scan("", "c", results);
    expect(results.size() == 4, "string scan returns every key");
    expect(results[0].first.empty() && results[0].second.value == 0 &&
               !results[0].second.isTombstone,
           "empty string is a real key");
    expect(results[1].first == "a" && results[1].second.value == 1, "string scan keeps order");
    expect(results[2].first == "b" && results[2].second.isTombstone,
           "string tombstone stays in order");
    expect(results[3].first == "c" && results[3].second.value == 3, "last string key");
}

void testManyUpdates() {
    MemTable<int, int> table;
    constexpr int count = 200;
    for (int key = 0; key < count; ++key) {
        table.put(key, key);
    }
    for (int key = 0; key < count; ++key) {
        table.put(key, key + 1);
    }
    for (int key = 0; key < count; key += 2) {
        table.remove(key);
    }

    std::vector<std::pair<int, MemTableEntry<int>>> results;
    table.scan(0, count - 1, results);
    expect(results.size() == static_cast<std::size_t>(count), "bulk scan keeps tombstones");
    for (int key = 0; key < count; ++key) {
        expect(results[static_cast<std::size_t>(key)].first == key, "bulk scan stays ordered");
        if (key % 2 == 0) {
            expect(results[static_cast<std::size_t>(key)].second.isTombstone,
                   "even key is a tombstone");
        } else {
            expect(!results[static_cast<std::size_t>(key)].second.isTombstone,
                   "odd key stays live");
            expect(results[static_cast<std::size_t>(key)].second.value == key + 1,
                   "odd key keeps the update");
        }
    }
}

void testConcurrentDistinctPuts() {
    MemTable<int, int> table;
    constexpr int threadCount = 4;
    constexpr int perThread = 40;
    std::vector<std::thread> workers;
    workers.reserve(threadCount);
    for (int threadId = 0; threadId < threadCount; ++threadId) {
        workers.emplace_back([&table, threadId] {
            for (int offset = 0; offset < perThread; ++offset) {
                const int key = threadId * perThread + offset;
                table.put(key, key + 1);
            }
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }

    for (int key = 0; key < threadCount * perThread; ++key) {
        expectLive(table.get(key), key + 1, "concurrent put keeps every distinct key");
    }
}

void testConcurrentOverwriteAndRemove() {
    MemTable<int, int> table;
    constexpr int keyCount = 80;
    for (int key = 0; key < keyCount; ++key) {
        table.put(key, 0);
    }

    constexpr int threadCount = 4;
    std::vector<std::thread> writers;
    writers.reserve(threadCount);
    for (int threadId = 0; threadId < threadCount; ++threadId) {
        writers.emplace_back([&table, threadId] {
            for (int key = 0; key < keyCount; ++key) {
                table.put(key, threadId + 1);
            }
        });
    }
    for (auto& writer : writers) {
        writer.join();
    }
    for (int key = 0; key < keyCount; ++key) {
        const auto entry = table.get(key);
        expect(entry.has_value() && !entry->isTombstone, "concurrent overwrite stays live");
        expect(entry.has_value() && entry->value >= 1 && entry->value <= threadCount,
               "concurrent overwrite keeps a value written by a thread");
    }

    std::vector<std::thread> removers;
    removers.reserve(threadCount);
    for (int threadId = 0; threadId < threadCount; ++threadId) {
        removers.emplace_back([&table, threadId] {
            for (int key = threadId; key < keyCount; key += threadCount) {
                table.remove(key);
            }
        });
    }
    for (auto& remover : removers) {
        remover.join();
    }
    for (int key = 0; key < keyCount; ++key) {
        expectTombstone(table.get(key), "concurrent remove leaves a tombstone");
    }
}

void testConcurrentScan() {
    MemTable<int, int> table;
    constexpr int keyCount = 100;
    for (int key = 0; key < keyCount; ++key) {
        table.put(key, key);
    }

    std::atomic<bool> stop{false};
    std::atomic<int> badScans{0};
    std::thread writer([&table, &stop] {
        int step = 0;
        while (!stop.load(std::memory_order_relaxed)) {
            const int key = step % keyCount;
            if (step % 5 == 0) {
                table.remove(key);
            } else {
                table.put(key, step);
            }
            ++step;
        }
    });

    std::vector<std::thread> scanners;
    scanners.reserve(3);
    for (int scannerId = 0; scannerId < 3; ++scannerId) {
        scanners.emplace_back([&table, &badScans] {
            for (int repeat = 0; repeat < 40; ++repeat) {
                std::vector<std::pair<int, MemTableEntry<int>>> results{
                    {-1, MemTableEntry<int>(-1, true)}};
                table.scan(0, keyCount - 1, results);
                bool bad = false;
                for (std::size_t index = 0; index < results.size(); ++index) {
                    if (results[index].first < 0 || results[index].first >= keyCount) {
                        bad = true;
                    }
                    if (index > 0 && !(results[index - 1].first < results[index].first)) {
                        bad = true;
                    }
                }
                if (bad) {
                    badScans.fetch_add(1, std::memory_order_relaxed);
                }
            }
        });
    }
    for (auto& scanner : scanners) {
        scanner.join();
    }
    stop.store(true, std::memory_order_relaxed);
    writer.join();
    expect(badScans.load(std::memory_order_relaxed) == 0,
           "scans under the lock stay ordered and drop stale results");
}

} // namespace

int main() {
    testEmptyTable();
    testPutGetAndOverwrite();
    testRemoveTombstone();
    testScan();
    testDefaultKeyAndStrings();
    testManyUpdates();
    testConcurrentDistinctPuts();
    testConcurrentOverwriteAndRemove();
    testConcurrentScan();

    if (gFailures != 0) {
        std::cerr << gFailures << " assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "memtable modular tests passed\n";
    return EXIT_SUCCESS;
}
