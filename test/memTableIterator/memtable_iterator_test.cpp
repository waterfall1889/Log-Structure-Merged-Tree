#include "skiplist.cpp"
#include "memTable/memTable.cpp"

#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

struct MemTableIteratorIndex {
    template <typename KeyTemplate, typename ValueTemplate>
    static std::size_t get(const MemTableIterator<KeyTemplate, ValueTemplate>& iter) {
        return iter.current_index;
    }
};

namespace {

int gFailures = 0;

void expect(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++gFailures;
    }
}

void fillApples(MemTable<int, std::string>& table) {
    for (int key = 1; key <= 200; ++key) {
        table.put(key, "apple");
    }
}

void testScanAllApplesThenDeleteOddKeys() {
    MemTable<int, std::string> table;
    fillApples(table);

    MemTableIterator<int, std::string> all(1, 200, table);
    for (int key = 1; key <= 200; ++key) {
        expect(all.isValid(), "the first scan still has this key");
        if (!all.isValid()) {
            return;
        }
        const auto& current = all.getCurrent();
        expect(current.first == key, "the first scan is ordered from 1 to 200");
        expect(current.second.value == "apple", "the first scan keeps apple");
        expect(!current.second.isTombstone, "the first scan has no tombstone");
        all.next();
    }
    expect(!all.isValid(), "the first scan ends after 200");
    all.next();
    expect(!all.isValid(), "next after the end stays finished");
    bool threw = false;
    try {
        (void)all.getCurrent();
    } catch (const std::out_of_range&) {
        threw = true;
    }
    expect(threw, "getCurrent after the end throws");

    for (int key = 1; key <= 200; key += 2) {
        table.remove(key);
    }

    MemTableIterator<int, std::string> ranged(101, 200, table);
    int count = 0;
    for (int key = 101; key <= 200; ++key) {
        expect(ranged.isValid(), "scan 101-200 still has this key");
        if (!ranged.isValid()) {
            return;
        }
        const auto& current = ranged.getCurrent();
        expect(current.first == key, "scan 101-200 is ordered and inclusive");
        if (key % 2 == 0) {
            expect(!current.second.isTombstone, "an even key stays live");
            expect(current.second.value == "apple", "an even key keeps apple");
        } else {
            expect(current.second.isTombstone, "an odd key is a tombstone");
        }
        ranged.next();
        ++count;
    }
    expect(count == 100, "scan 101-200 returns 100 entries");
    expect(!ranged.isValid(), "scan 101-200 ends after 200");
}

void testFinishedIteratorStaysPut() {
    MemTable<int, std::string> table;
    table.put(1, "apple");
    table.put(2, "apple");

    MemTableIterator<int, std::string> iter(1, 2, table);
    iter.next();
    iter.next();
    const std::size_t endIndex = MemTableIteratorIndex::get(iter);
    expect(!iter.isValid(), "the iterator is invalid at the end");
    expect(endIndex == 2, "the end index is one past the last entry");

    bool threw = false;
    try {
        (void)iter.getCurrent();
    } catch (const std::out_of_range&) {
        threw = true;
    }
    expect(threw, "getCurrent at the end throws");

    iter.next();
    expect(MemTableIteratorIndex::get(iter) == endIndex,
           "next at the end leaves the index unchanged");
    expect(!iter.isValid(), "next at the end stays invalid");
    threw = false;
    try {
        (void)iter.getCurrent();
    } catch (const std::out_of_range&) {
        threw = true;
    }
    expect(threw, "getCurrent still throws after next at the end");
}

void testConcurrentIteratorSnapshots() {
    MemTable<int, std::string> table;
    fillApples(table);

    std::atomic<bool> stop{false};
    std::atomic<int> badSnapshots{0};
    std::thread writer([&table, &stop] {
        while (!stop.load(std::memory_order_relaxed)) {
            for (int key = 1; key <= 200; key += 2) {
                table.remove(key);
                table.put(key, "apple");
            }
        }
    });

    std::vector<std::thread> readers;
    readers.reserve(3);
    for (int readerId = 0; readerId < 3; ++readerId) {
        readers.emplace_back([&table, &badSnapshots] {
            for (int repeat = 0; repeat < 20; ++repeat) {
                MemTableIterator<int, std::string> iter(101, 200, table);
                int count = 0;
                for (int key = 101; key <= 200; ++key) {
                    if (!iter.isValid()) {
                        badSnapshots.fetch_add(1, std::memory_order_relaxed);
                        return;
                    }
                    const auto& current = iter.getCurrent();
                    if (current.first != key) {
                        badSnapshots.fetch_add(1, std::memory_order_relaxed);
                        return;
                    }
                    if (key % 2 == 0) {
                        if (current.second.isTombstone || current.second.value != "apple") {
                            badSnapshots.fetch_add(1, std::memory_order_relaxed);
                            return;
                        }
                    } else if (!current.second.isTombstone && current.second.value != "apple") {
                        badSnapshots.fetch_add(1, std::memory_order_relaxed);
                        return;
                    }
                    iter.next();
                    ++count;
                }
                if (count != 100 || iter.isValid()) {
                    badSnapshots.fetch_add(1, std::memory_order_relaxed);
                    return;
                }
            }
        });
    }

    for (auto& reader : readers) {
        reader.join();
    }
    stop.store(true, std::memory_order_relaxed);
    writer.join();
    expect(badSnapshots.load(std::memory_order_relaxed) == 0,
           "iterator snapshots stay ordered while odd keys are removed and written");
}

} // namespace

int main() {
    testScanAllApplesThenDeleteOddKeys();
    testFinishedIteratorStaysPut();
    testConcurrentIteratorSnapshots();

    if (gFailures != 0) {
        std::cerr << gFailures << " assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "memtable iterator tests passed\n";
    return EXIT_SUCCESS;
}
