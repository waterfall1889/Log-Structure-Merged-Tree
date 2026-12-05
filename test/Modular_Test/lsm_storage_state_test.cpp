#include "skiplist.cpp"
#include "memTable/memTable.cpp"
#include "lsmStorageEngine/lsmStorageState.h"

#include <cstdlib>
#include <iostream>
#include <string>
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

void testFreshState() {
    LsmStorageState<int, int> state;
    expect(state.id() == 0, "a new state owns memtable 0");

    MemTable<int, int>& table = state.mutableMemtable();
    expect(&state.mutableMemtable() == &table, "the state keeps one memtable");
    expect(!table.get(0).has_value(), "the initial memtable is empty");

    std::vector<std::pair<int, MemTableEntry<int>>> results{{1, MemTableEntry<int>(1, false)}};
    table.scan(0, 10, results);
    expect(results.empty(), "scan of the initial memtable clears stale results");
    expect(state.id() == 0, "reading the memtable does not change its id");
}

void testOwnedMemtable() {
    LsmStorageState<int, int> state;
    MemTable<int, int>& table = state.mutableMemtable();
    table.put(1, 10);
    table.put(2, 20);
    table.put(2, 21);
    table.remove(1);

    const auto missing = state.mutableMemtable().get(3);
    const auto live = state.mutableMemtable().get(2);
    const auto tombstone = state.mutableMemtable().get(1);
    expect(!missing.has_value(), "a key never written is absent");
    expect(live.has_value() && !live->isTombstone && live->value == 21,
           "put updates the owned table");
    expect(tombstone.has_value() && tombstone->isTombstone,
           "remove writes a tombstone into the owned table");

    std::vector<std::pair<int, MemTableEntry<int>>> results;
    state.mutableMemtable().scan(1, 2, results);
    expect(results.size() == 2, "scan reads the same owned table");
    expect(results[0].first == 1 && results[0].second.isTombstone, "scan keeps the tombstone");
    expect(results[1].first == 2 && results[1].second.value == 21 && !results[1].second.isTombstone,
           "scan keeps the live value");
    expect(state.id() == 0, "updates do not change the memtable id");
}

void testStatesAreIndependent() {
    LsmStorageState<int, int> first;
    LsmStorageState<int, int> second;
    first.mutableMemtable().put(1, 10);
    second.mutableMemtable().put(1, 20);
    second.mutableMemtable().remove(2);

    expect(first.id() == 0 && second.id() == 0, "each state starts at memtable 0");
    expect(&first.mutableMemtable() != &second.mutableMemtable(), "each state owns its own table");
    const auto firstValue = first.mutableMemtable().get(1);
    const auto secondValue = second.mutableMemtable().get(1);
    expect(firstValue.has_value() && firstValue->value == 10, "the first table keeps its value");
    expect(secondValue.has_value() && secondValue->value == 20, "the second table keeps its value");
    expect(!first.mutableMemtable().get(2).has_value(), "a tombstone stays in its own state");
    expect(second.mutableMemtable().get(2).has_value() &&
               second.mutableMemtable().get(2)->isTombstone,
           "the second state records its own tombstone");
}

void testStringStateAndReuse() {
    LsmStorageState<std::string, int> state;
    expect(state.id() == 0, "string state owns memtable 0");
    state.mutableMemtable().put("", 0);
    state.mutableMemtable().put("a", 1);
    state.mutableMemtable().remove("");

    std::vector<std::pair<std::string, MemTableEntry<int>>> results;
    state.mutableMemtable().scan("", "a", results);
    expect(results.size() == 2, "string scan returns both entries");
    expect(results[0].first.empty() && results[0].second.isTombstone,
           "empty string can be a tombstone");
    expect(results[1].first == "a" && results[1].second.value == 1 &&
               !results[1].second.isTombstone,
           "string value stays in the owned table");

    {
        LsmStorageState<int, int> temporary;
        for (int key = 0; key < 100; ++key) {
            temporary.mutableMemtable().put(key, key);
        }
        expect(temporary.id() == 0, "bulk updates keep memtable 0");
        expect(temporary.mutableMemtable().get(99).has_value(),
               "the owned table retains the last key");
    }
}

} // namespace

int main() {
    testFreshState();
    testOwnedMemtable();
    testStatesAreIndependent();
    testStringStateAndReuse();

    if (gFailures != 0) {
        std::cerr << gFailures << " assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "lsm storage state modular tests passed\n";
    return EXIT_SUCCESS;
}
