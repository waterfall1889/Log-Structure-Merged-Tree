#include "skiplist.cpp"
#include "memTable/memTable.cpp"
#include "mergeIterator/mergeIterator.cpp"

#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

struct MergeIteratorIndex {
    template <typename KeyTemplate, typename ValueTemplate>
    static std::size_t get(const MergeIterator<KeyTemplate, ValueTemplate>& iter) {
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

void putMultiples(MemTable<int, std::string>& table, int step, const std::string& value) {
    for (int key = step; key <= 600; key += step) {
        table.put(key, value);
    }
}

void removeMultiples(MemTable<int, std::string>& table, int step) {
    for (int key = step; key <= 600; key += step) {
        table.remove(key);
    }
}

void testMergeFourTables() {
    MemTable<int, std::string> oldest;
    MemTable<int, std::string> newer;
    MemTable<int, std::string> newerStill;
    MemTable<int, std::string> newest;
    putMultiples(oldest, 1, "AAA");
    putMultiples(newer, 2, "BBB");
    putMultiples(newerStill, 3, "CCC");
    removeMultiples(newest, 5);

    // 调用顺序是从新到旧。A 最旧，放在最后。
    std::vector<MemTableIterator<int, std::string>> iterators;
    iterators.push_back(MemTableIterator<int, std::string>(1, 600, newest));
    iterators.push_back(MemTableIterator<int, std::string>(1, 600, newerStill));
    iterators.push_back(MemTableIterator<int, std::string>(1, 600, newer));
    iterators.push_back(MemTableIterator<int, std::string>(1, 600, oldest));

    MergeIterator<int, std::string> merged(std::move(iterators));
    int aaa = 0;
    int bbb = 0;
    int ccc = 0;
    int tombstones = 0;
    for (int key = 1; key <= 600; ++key) {
        expect(merged.isValid(), "the merged iterator still has this key");
        if (!merged.isValid()) {
            return;
        }
        const auto& current = merged.getCurrent();
        expect(current.first == key, "merged keys stay ordered from 1 to 600");
        if (key % 5 == 0) {
            expect(current.second.isTombstone, "a multiple of 5 is a tombstone");
            ++tombstones;
        } else if (key % 3 == 0) {
            expect(!current.second.isTombstone && current.second.value == "CCC",
                   "a multiple of 3 keeps CCC");
            ++ccc;
        } else if (key % 2 == 0) {
            expect(!current.second.isTombstone && current.second.value == "BBB",
                   "a multiple of 2 keeps BBB");
            ++bbb;
        } else {
            expect(!current.second.isTombstone && current.second.value == "AAA",
                   "a remaining key keeps AAA");
            ++aaa;
        }
        merged.next();
    }

    expect(!merged.isValid(), "the merge ends after 600");
    const std::size_t endIndex = MergeIteratorIndex::get(merged);
    bool threw = false;
    try {
        (void)merged.getCurrent();
    } catch (const std::out_of_range&) {
        threw = true;
    }
    expect(threw, "getCurrent at the end throws");
    merged.next();
    expect(MergeIteratorIndex::get(merged) == endIndex,
           "next at the end leaves the index unchanged");
    expect(!merged.isValid(), "next at the end stays invalid");
    expect(aaa == 160, "AAA count is 160");
    expect(bbb == 160, "BBB count is 160");
    expect(ccc == 160, "CCC count is 160");
    expect(tombstones == 120, "tombstone count is 120");
}

} // namespace

int main() {
    testMergeFourTables();

    if (gFailures != 0) {
        std::cerr << gFailures << " assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "merge iterator tests passed\n";
    return EXIT_SUCCESS;
}
