#include "skiplist.cpp"
#include "memTable/memTable.cpp"
#include "lsmIterator/lsmIterator.cpp"
#include "lsmStorageEngine/lsmStorageInner.cpp"

#include <atomic>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

int gFailures = 0;

constexpr int kLastKey = 3000;

void expect(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++gFailures;
    }
}

std::string fourDigits(int key) {
    std::ostringstream out;
    out << std::setw(4) << std::setfill('0') << key;
    return out.str();
}

// 键 4 字节，值 2044 字节。1024 条正好 2MB，冻结边界是 1024 和 2048。
// 末四位是键，所以字母 a 是 2040 个。
std::string originalValue(int key) {
    return std::string(2040, 'a') + fourDigits(key);
}

std::string testValue(int key) {
    return "Test" + fourDigits(key);
}

void freezeIfFull(LsmStorageState<int, std::string>& state) {
    if (state.mutableMemtable().approximate_size() >= MemTable<int, std::string>::MAX_SIZE) {
        state.freezeAndBuildNewMutableMemtable(std::make_unique<MemTable<int, std::string>>());
    }
}

void putOnState(LsmStorageState<int, std::string>& state, int key, const std::string& value) {
    state.mutableMemtable().put(key, value);
    freezeIfFull(state);
}

void removeOnState(LsmStorageState<int, std::string>& state, int key) {
    state.mutableMemtable().remove(key);
    freezeIfFull(state);
}

std::vector<std::pair<int, MemTableEntry<std::string>>>
readTable(MemTable<int, std::string>& table) {
    std::vector<std::pair<int, MemTableEntry<std::string>>> entries;
    MemTableIterator<int, std::string> iter(1, kLastKey, table);
    while (iter.isValid()) {
        entries.push_back(iter.getCurrent());
        iter.next();
    }
    return entries;
}

void expectOriginalRange(const std::vector<std::pair<int, MemTableEntry<std::string>>>& entries,
                         int first, int last, const char* message) {
    expect(static_cast<int>(entries.size()) == last - first + 1, message);
    if (static_cast<int>(entries.size()) != last - first + 1) {
        return;
    }
    for (int key = first; key <= last; ++key) {
        const auto& entry = entries[static_cast<std::size_t>(key - first)];
        if (entry.first != key || entry.second.isTombstone ||
            entry.second.value != originalValue(key)) {
            expect(false, message);
            return;
        }
    }
}

void expectMerged(const std::pair<int, MemTableEntry<std::string>>& entry, const char* message) {
    const int key = entry.first;
    if (key % 100 == 0) {
        expect(!entry.second.isTombstone && entry.second.value == testValue(key), message);
    } else if (key % 10 == 0) {
        expect(entry.second.isTombstone, message);
    } else {
        expect(!entry.second.isTombstone && entry.second.value == originalValue(key), message);
    }
}

void expectLive(const std::pair<int, MemTableEntry<std::string>>& entry, const char* message) {
    const int key = entry.first;
    expect(key % 10 != 0 || key % 100 == 0, message);
    if (key % 100 == 0) {
        expect(!entry.second.isTombstone && entry.second.value == testValue(key), message);
    } else {
        expect(!entry.second.isTombstone && entry.second.value == originalValue(key), message);
    }
}

void checkLiveSequence(const std::vector<std::pair<int, MemTableEntry<std::string>>>& entries,
                       const char* orderMessage, const char* valueMessage, const char* endMessage,
                       const char* countMessage) {
    int liveKey = 1;
    int liveCount = 0;
    for (const auto& entry : entries) {
        while (liveKey <= kLastKey && liveKey % 10 == 0 && liveKey % 100 != 0) {
            ++liveKey;
        }
        expect(entry.first == liveKey, orderMessage);
        expectLive(entry, valueMessage);
        ++liveKey;
        ++liveCount;
    }
    expect(liveKey == kLastKey + 1, endMessage);
    expect(liveCount == 2730, countMessage);
}

void testFourCheckpoints() {
    LsmStorageState<int, std::string> state;
    for (int key = 1; key <= kLastKey; ++key) {
        putOnState(state, key, originalValue(key));
    }

    {
        auto& frozen = state.getImmutableMemtables();
        expect(frozen.size() == 2, "two tables are frozen");
        if (frozen.size() == 2) {
            expectOriginalRange(readTable(*frozen[0]), 1025, 2048,
                                "newest frozen table is 1025-2048");
            expectOriginalRange(readTable(*frozen[1]), 1, 1024, "older frozen table is 1-1024");
        }
        expectOriginalRange(readTable(state.mutableMemtable()), 2049, kLastKey,
                            "mutable table is 2049-3000");
    }

    for (int key = 10; key <= kLastKey; key += 10) {
        removeOnState(state, key);
    }
    for (int key = 100; key <= kLastKey; key += 100) {
        putOnState(state, key, testValue(key));
    }
    expect(state.getImmutableMemtables().size() == 2, "later writes stay on the mutable table");

    {
        std::vector<MemTableIterator<int, std::string>> mergeInputs;
        mergeInputs.push_back(
            MemTableIterator<int, std::string>(1, kLastKey, state.mutableMemtable()));
        mergeInputs.push_back(
            MemTableIterator<int, std::string>(1, kLastKey, *state.getImmutableMemtables()[0]));
        mergeInputs.push_back(
            MemTableIterator<int, std::string>(1, kLastKey, *state.getImmutableMemtables()[1]));
        MergeIterator<int, std::string> merged(std::move(mergeInputs));
        for (int key = 1; key <= kLastKey; ++key) {
            expect(merged.isValid(), "merge still has this key");
            if (!merged.isValid()) {
                return;
            }
            expect(merged.getCurrent().first == key, "merge keeps every key in order");
            expectMerged(merged.getCurrent(), "merge keeps the newest record");
            merged.next();
        }
        expect(!merged.isValid(), "merge ends after 3000");
    }

    {
        std::vector<MemTableIterator<int, std::string>> lsmInputs;
        lsmInputs.push_back(
            MemTableIterator<int, std::string>(1, kLastKey, state.mutableMemtable()));
        lsmInputs.push_back(
            MemTableIterator<int, std::string>(1, kLastKey, *state.getImmutableMemtables()[0]));
        lsmInputs.push_back(
            MemTableIterator<int, std::string>(1, kLastKey, *state.getImmutableMemtables()[1]));
        LsmIterator<int, std::string> visible(
            MergeIterator<int, std::string>(std::move(lsmInputs)));
        std::vector<std::pair<int, MemTableEntry<std::string>>> visibleEntries;
        while (visible.isValid()) {
            visibleEntries.push_back(visible.getCurrent());
            visible.next();
        }
        checkLiveSequence(visibleEntries, "lsm iterator skips tombstones in order",
                          "lsm iterator keeps live values", "lsm iterator reaches 3000",
                          "lsm iterator hides the 270 tombstones");
    }

    // Inner 的表在私有状态里。同一串写入会再冻出同样的三张表，然后走 scan。
    LsmStorageInner<int, std::string> inner;
    for (int key = 1; key <= kLastKey; ++key) {
        inner.put(key, originalValue(key));
    }
    for (int key = 10; key <= kLastKey; key += 10) {
        inner.remove(key);
    }
    for (int key = 100; key <= kLastKey; key += 100) {
        inner.put(key, testValue(key));
    }
    std::vector<std::pair<int, MemTableEntry<std::string>>> results{
        {0, MemTableEntry<std::string>("stale", true)}};
    inner.scan(1, kLastKey, results);
    checkLiveSequence(results, "storage scan skips tombstones in order",
                      "storage scan keeps live values", "storage scan reaches 3000",
                      "storage scan hides the 270 tombstones");
}

void testScanDoesNotDeadlockWithWriters() {
    LsmStorageInner<int, std::string> inner;
    const std::string value(1020, 'a');
    constexpr int threadCount = 2;
    constexpr int perThread = 1200;
    std::atomic<int> badScans{0};

    std::vector<std::thread> writers;
    writers.reserve(threadCount);
    for (int threadId = 0; threadId < threadCount; ++threadId) {
        writers.emplace_back([&inner, &value, threadId] {
            for (int offset = 0; offset < perThread; ++offset) {
                inner.put(threadId * perThread + offset + 1, value);
            }
        });
    }

    std::vector<std::thread> scanners;
    scanners.reserve(threadCount);
    for (int scannerId = 0; scannerId < threadCount; ++scannerId) {
        scanners.emplace_back([&inner, &badScans] {
            for (int repeat = 0; repeat < 20; ++repeat) {
                std::vector<std::pair<int, MemTableEntry<std::string>>> results;
                inner.scan(1, threadCount * perThread, results);
                for (std::size_t index = 0; index < results.size(); ++index) {
                    if (results[index].second.isTombstone || results[index].first < 1 ||
                        results[index].first > threadCount * perThread) {
                        badScans.fetch_add(1, std::memory_order_relaxed);
                        return;
                    }
                    if (index > 0 && !(results[index - 1].first < results[index].first)) {
                        badScans.fetch_add(1, std::memory_order_relaxed);
                        return;
                    }
                }
            }
        });
    }

    for (auto& writer : writers) {
        writer.join();
    }
    for (auto& scanner : scanners) {
        scanner.join();
    }
    expect(badScans.load(std::memory_order_relaxed) == 0,
           "scans stay ordered while writers fill and freeze a table");
}

} // namespace

int main() {
    testFourCheckpoints();
    testScanDoesNotDeadlockWithWriters();

    if (gFailures != 0) {
        std::cerr << gFailures << " assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "scan tests passed\n";
    return EXIT_SUCCESS;
}
