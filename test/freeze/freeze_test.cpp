#include "skiplist.cpp"
#include "memTable/memTable.cpp"
#include "lsmStorageEngine/lsmStorageInner.cpp"

#include <atomic>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

int gFailures = 0;

const std::string kValue(1020, 'a');
const int kPerTable = static_cast<int>(MemTable<int, std::string>::MAX_SIZE / 1024);

void expect(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++gFailures;
    }
}

bool liveValue(const std::optional<MemTableEntry<std::string>>& entry, const std::string& value) {
    return entry.has_value() && !entry->isTombstone && entry->value == value;
}

template <typename Func> void expectThrows(Func&& func, const char* message) {
    bool threw = false;
    try {
        std::forward<Func>(func)();
    } catch (const std::invalid_argument&) {
        threw = true;
    } catch (...) {
        threw = false;
    }
    expect(threw, message);
}

void testOversizedRejected() {
    const std::string longKey(65536, 'k');
    const std::string longValue(65536, 'v');

    MemTable<std::string, std::string> table;
    expectThrows([&] { table.put("", "v"); }, "memtable rejects an empty key");
    expect(table.approximate_size() == 0, "rejected empty key does not change capacity");
    expectThrows([&] { table.remove(""); }, "memtable rejects an empty key on remove");
    expect(table.approximate_size() == 0, "rejected empty remove does not change capacity");
    expectThrows([&] { table.put(longKey, "v"); }, "memtable rejects an oversized key");
    expect(table.approximate_size() == 0, "rejected key does not change capacity");
    expect(!table.get(longKey).has_value(), "rejected key is absent");
    expectThrows([&] { table.put("k", longValue); }, "memtable rejects an oversized value");
    expect(table.approximate_size() == 0, "rejected value does not change capacity");
    expect(!table.get("k").has_value(), "rejected value is absent");

    LsmStorageInner<std::string, std::string> inner;
    expectThrows([&] { inner.put(longKey, "v"); }, "inner rejects an oversized key");
    expect(!inner.get(longKey).has_value(), "inner does not keep an oversized key");
    expectThrows([&] { inner.put("k", longValue); }, "inner rejects an oversized value");
    expect(!inner.get("k").has_value(), "inner does not keep an oversized value");

    LsmStorageState<std::string, std::string> state;
    expectThrows([&] { state.mutableMemtable().put(longKey, "v"); },
                 "state rejects an oversized key");
    expectThrows([&] { state.mutableMemtable().put("k", longValue); },
                 "state rejects an oversized value");
    expect(state.getImmutableMemtables().empty(), "an oversized write does not freeze");
    expect(state.mutableMemtable().approximate_size() == 0, "state capacity stays empty");
}

void putRange(LsmStorageInner<int, std::string>& inner, int first, int last) {
    for (int key = first; key <= last; ++key) {
        inner.put(key, kValue);
    }
}

void testOneFullTable() {
    LsmStorageInner<int, std::string> inner;
    putRange(inner, 1, kPerTable);
    expect(liveValue(inner.get(kPerTable), kValue),
           "the key that filled the table is still readable from the frozen table");

    const int next = kPerTable + 1;
    inner.put(next, kValue);
    expect(liveValue(inner.get(next), kValue), "a write after freezing enters the new table");
}

void testTwoFrozenTablesOnState() {
    LsmStorageState<int, std::string> state;
    for (int key = 1; key <= kPerTable; ++key) {
        state.mutableMemtable().put(key, kValue);
    }
    expect(state.mutableMemtable().approximate_size() == MemTable<int, std::string>::MAX_SIZE,
           "2048 entries reach the soft limit");
    state.freezeAndBuildNewMutableMemtable(std::make_unique<MemTable<int, std::string>>());

    for (int key = kPerTable + 1; key <= kPerTable * 2; ++key) {
        state.mutableMemtable().put(key, kValue);
    }
    state.freezeAndBuildNewMutableMemtable(std::make_unique<MemTable<int, std::string>>());

    auto& frozen = state.getImmutableMemtables();
    expect(frozen.size() == 2, "two freezes keep two immutable tables");
    expect(liveValue(frozen[0]->get(kPerTable * 2), kValue), "the newest frozen table holds 4096");
    expect(!frozen[0]->get(kPerTable).has_value(), "the newest frozen table does not hold 2048");
    expect(liveValue(frozen[1]->get(kPerTable), kValue), "the older frozen table holds 2048");
    expect(!frozen[1]->get(kPerTable * 2).has_value(), "the older frozen table does not hold 4096");
    expect(!state.mutableMemtable().get(kPerTable).has_value(),
           "the mutable table does not hold 2048");
    expect(state.id() == 2, "each freeze advances the current id");
}

void testTwoFrozenTablesOnInner() {
    LsmStorageInner<int, std::string> inner;
    putRange(inner, 1, kPerTable * 2);
    expect(liveValue(inner.get(kPerTable), kValue), "2048 is readable from the older frozen table");
    expect(liveValue(inner.get(kPerTable * 2), kValue),
           "4096 is readable from the newer frozen table");
    const int next = kPerTable * 2 + 1;
    inner.put(next, kValue);
    expect(liveValue(inner.get(next), kValue), "4097 is stored on the new mutable table");
}

void testNewestValueHidesFrozenValue() {
    const std::string oldValue(1020, 'o');
    const std::string newValue(1020, 'n');
    LsmStorageInner<int, std::string> inner;
    inner.put(1, oldValue);
    putRange(inner, 2, kPerTable);
    inner.put(1, newValue);
    expect(liveValue(inner.get(1), newValue), "the mutable value hides the frozen value");
    expect(!liveValue(inner.get(1), oldValue), "the frozen value is not returned");
}

void testNewestTombstoneHidesFrozenValue() {
    LsmStorageInner<int, std::string> inner;
    inner.put(1, kValue);
    putRange(inner, 2, kPerTable);
    inner.remove(1);
    const auto entry = inner.get(1);
    expect(entry.has_value(), "a newer tombstone is visible");
    if (entry.has_value()) {
        expect(entry->isTombstone, "the tombstone hides the frozen value");
    }
}

void testConcurrentGetDuringFreeze() {
    const std::string oldValue(1020, 'o');
    const std::string newValue(1020, 'n');
    LsmStorageInner<int, std::string> inner;
    inner.put(1, oldValue);
    putRange(inner, 2, kPerTable);

    constexpr int kReaders = 2;
    constexpr int kWriters = 2;
    std::atomic<int> errors{0};
    std::atomic<int> badReads{0};
    std::atomic<bool> stop{false};
    std::vector<std::thread> readers;
    std::vector<std::thread> writers;
    readers.reserve(kReaders);
    writers.reserve(kWriters);

    for (int index = 0; index < kReaders; ++index) {
        readers.emplace_back([&] {
            try {
                while (!stop.load(std::memory_order_relaxed)) {
                    const auto entry = inner.get(1);
                    if (!entry.has_value()) {
                        badReads.fetch_add(1, std::memory_order_relaxed);
                        continue;
                    }
                    if (!entry->isTombstone && entry->value != oldValue &&
                        entry->value != newValue) {
                        badReads.fetch_add(1, std::memory_order_relaxed);
                    }
                }
            } catch (...) {
                errors.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }

    for (int index = 0; index < kWriters; ++index) {
        writers.emplace_back([&, index] {
            try {
                const int first = 100000 + index * 1100;
                for (int key = first; key < first + 1100; ++key) {
                    inner.put(key, kValue);
                }
                inner.put(1, newValue);
                inner.remove(1);
            } catch (...) {
                errors.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }

    for (auto& writer : writers) {
        writer.join();
    }
    stop.store(true, std::memory_order_relaxed);
    for (auto& reader : readers) {
        reader.join();
    }

    expect(errors.load(std::memory_order_relaxed) == 0, "concurrent get and freeze do not throw");
    expect(badReads.load(std::memory_order_relaxed) == 0, "concurrent get sees only real versions");
    const auto entry = inner.get(1);
    expect(entry.has_value() && entry->isTombstone, "the newest tombstone remains after the race");
}

void testConcurrentFreeze() {
    LsmStorageInner<int, std::string> inner;
    constexpr int kThreads = 4;
    constexpr int kPerThread = 600;
    std::atomic<int> errors{0};
    std::vector<std::thread> threads;
    threads.reserve(kThreads);
    for (int index = 0; index < kThreads; ++index) {
        threads.emplace_back([&, index] {
            try {
                const int first = index * kPerThread + 1;
                putRange(inner, first, first + kPerThread - 1);
            } catch (...) {
                errors.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }
    expect(errors.load(std::memory_order_relaxed) == 0, "concurrent puts do not throw");

    int visible = 0;
    const int total = kThreads * kPerThread;
    for (int key = 1; key <= total; ++key) {
        if (liveValue(inner.get(key), kValue)) {
            ++visible;
        }
    }
    expect(visible == total, "frozen keys stay readable after the concurrent writes");

    inner.put(total + 1, kValue);
    expect(liveValue(inner.get(total + 1), kValue),
           "a write after the concurrent freeze is readable");
}

} // namespace

int main() {
    static_assert(kPerTable == 2048, "1024-byte entries fill a 2MB table at 2048 keys");

    testOversizedRejected();
    testOneFullTable();
    testTwoFrozenTablesOnState();
    testTwoFrozenTablesOnInner();
    testNewestValueHidesFrozenValue();
    testNewestTombstoneHidesFrozenValue();
    testConcurrentGetDuringFreeze();
    testConcurrentFreeze();

    if (gFailures != 0) {
        std::cerr << gFailures << " assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "freeze tests passed\n";
    return EXIT_SUCCESS;
}
