#include "skiplist.cpp"
#include "memTable/memTable.cpp"
#include "lsmStorageEngine/lsmStorageInner.cpp"

#include <atomic>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>
#include <thread>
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

void testEmptyInner() {
    LsmStorageInner<int, int> inner;
    expect(!inner.get(0).has_value(), "a missing key is absent");
    expect(!inner.get(1).has_value(), "get on an empty inner is empty");
}

void testPutRemoveAndGet() {
    LsmStorageInner<int, int> inner;
    inner.put(1, 10);
    inner.put(2, 20);
    inner.put(2, 21);
    expectLive(inner.get(1), 10, "get returns the stored value");
    expectLive(inner.get(2), 21, "put replaces the previous value");
    expect(!inner.get(3).has_value(), "an unwritten key stays absent");

    inner.remove(4);
    expectTombstone(inner.get(4), "remove inserts a tombstone for a missing key");

    inner.remove(1);
    expectTombstone(inner.get(1), "remove marks an existing key");
    expectLive(inner.get(2), 21, "remove leaves the other key");

    inner.put(1, 11);
    expectLive(inner.get(1), 11, "put overwrites a tombstone");
}

void testDefaultKeyAndStrings() {
    LsmStorageInner<int, int> numbers;
    numbers.put(0, 42);
    expectLive(numbers.get(0), 42, "zero is a real key");
    numbers.remove(0);
    expectTombstone(numbers.get(0), "zero can become a tombstone");

    LsmStorageInner<std::string, int> words;
    words.put("", 0);
    words.put("a", 1);
    words.remove("a");
    const auto empty = words.get("");
    const auto removed = words.get("a");
    const auto missing = words.get("b");
    expect(empty.has_value() && !empty->isTombstone && empty->value == 0,
           "empty string is a real key");
    expect(removed.has_value() && removed->isTombstone, "string remove writes a tombstone");
    expect(!missing.has_value(), "a missing string stays absent");
}

void testConcurrentDistinctPuts() {
    LsmStorageInner<int, int> inner;
    constexpr int threadCount = 4;
    constexpr int perThread = 40;
    std::vector<std::thread> workers;
    workers.reserve(threadCount);
    for (int threadId = 0; threadId < threadCount; ++threadId) {
        workers.emplace_back([&inner, threadId] {
            for (int offset = 0; offset < perThread; ++offset) {
                const int key = threadId * perThread + offset;
                inner.put(key, key + 1);
            }
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }

    for (int key = 0; key < threadCount * perThread; ++key) {
        expectLive(inner.get(key), key + 1, "concurrent put keeps every distinct key");
    }
}

void testConcurrentOverwriteAndRemove() {
    LsmStorageInner<int, int> inner;
    constexpr int keyCount = 60;
    for (int key = 0; key < keyCount; ++key) {
        inner.put(key, 0);
    }

    constexpr int threadCount = 4;
    std::vector<std::thread> writers;
    writers.reserve(threadCount);
    for (int threadId = 0; threadId < threadCount; ++threadId) {
        writers.emplace_back([&inner, threadId] {
            for (int key = 0; key < keyCount; ++key) {
                inner.put(key, threadId + 1);
            }
        });
    }
    for (auto& writer : writers) {
        writer.join();
    }
    for (int key = 0; key < keyCount; ++key) {
        const auto entry = inner.get(key);
        expect(entry.has_value() && !entry->isTombstone, "concurrent overwrite stays live");
        expect(entry.has_value() && entry->value >= 1 && entry->value <= threadCount,
               "concurrent overwrite keeps a value written by a thread");
    }

    std::vector<std::thread> removers;
    removers.reserve(threadCount);
    for (int threadId = 0; threadId < threadCount; ++threadId) {
        removers.emplace_back([&inner, threadId] {
            for (int key = threadId; key < keyCount; key += threadCount) {
                inner.remove(key);
            }
        });
    }
    for (auto& remover : removers) {
        remover.join();
    }
    for (int key = 0; key < keyCount; ++key) {
        expectTombstone(inner.get(key), "concurrent remove leaves a tombstone");
    }
}

void testConcurrentGet() {
    LsmStorageInner<int, int> inner;
    constexpr int keyCount = 50;
    for (int key = 0; key < keyCount; ++key) {
        inner.put(key, key);
    }

    std::atomic<bool> stop{false};
    std::atomic<int> badReads{0};
    std::thread writer([&inner, &stop] {
        int step = 0;
        while (!stop.load(std::memory_order_relaxed)) {
            const int key = step % keyCount;
            if (step % 5 == 0) {
                inner.remove(key);
            } else {
                inner.put(key, step);
            }
            ++step;
        }
    });

    std::vector<std::thread> readers;
    readers.reserve(3);
    for (int readerId = 0; readerId < 3; ++readerId) {
        readers.emplace_back([&inner, &badReads] {
            for (int repeat = 0; repeat < 40; ++repeat) {
                for (int key = 0; key < keyCount; ++key) {
                    const auto entry = inner.get(key);
                    if (entry.has_value() && !entry->isTombstone && entry->value < 0) {
                        badReads.fetch_add(1, std::memory_order_relaxed);
                    }
                }
            }
        });
    }
    for (auto& reader : readers) {
        reader.join();
    }
    stop.store(true, std::memory_order_relaxed);
    writer.join();
    expect(badReads.load(std::memory_order_relaxed) == 0,
           "concurrent get sees only written values");
}

} // namespace

int main() {
    testEmptyInner();
    testPutRemoveAndGet();
    testDefaultKeyAndStrings();
    testConcurrentDistinctPuts();
    testConcurrentOverwriteAndRemove();
    testConcurrentGet();

    if (gFailures != 0) {
        std::cerr << gFailures << " assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "lsm storage inner modular tests passed\n";
    return EXIT_SUCCESS;
}
