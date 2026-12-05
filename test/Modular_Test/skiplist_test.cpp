#include "skiplist.cpp"

#include <cstdlib>
#include <iostream>
#include <optional>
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

void testDefaultList() {
    SkipList<int, int> list;
    expect(list.empty(), "default list is empty");
    expect(list.size() == 0, "default size is 0");
    expect(!list.contains(0), "default list does not contain the sentinel key");
    expect(!list.get(1).has_value(), "get on an empty list is empty");
    expect(!list.erase(1), "erase of a missing key returns false");
    expect(list.scan(0, 10).empty(), "scan of an empty list is empty");
    expect(list.scan(5, 1).empty(), "inverted scan is empty");
}

void testConstructWithOnePair() {
    SkipList<int, int> list(10, 20);
    expect(!list.empty(), "constructed list is not empty");
    expect(list.size() == 1, "constructed list has one element");
    expect(list.contains(10), "constructed key exists");
    expect(list.get(10) == std::optional<int>(20), "constructed value matches");
    expect(!list.contains(0), "unrelated key is absent");
}

void testInsertUpdateAndOrder() {
    SkipList<int, int> list;
    list.insert(5, 50);
    list.insert(1, 10);
    list.insert(4, 40);
    list.insert(2, 20);
    expect(list.size() == 4, "four distinct keys");
    expect(list.get(1) == std::optional<int>(10), "get 1");
    expect(list.get(2) == std::optional<int>(20), "get 2");
    expect(list.get(4) == std::optional<int>(40), "get 4");
    expect(list.get(5) == std::optional<int>(50), "get 5");
    expect(!list.get(3).has_value(), "missing key has no value");

    list.insert(4, 41);
    expect(list.size() == 4, "update does not change size");
    expect(list.get(4) == std::optional<int>(41), "update replaces the value");

    const std::vector<std::pair<int, int>> expected{{1, 10}, {2, 20}, {4, 41}, {5, 50}};
    expect(list.scan(1, 5) == expected, "full scan is ordered and inclusive");
    expect(list.scan(2, 4) == std::vector<std::pair<int, int>>{{2, 20}, {4, 41}},
           "partial scan is inclusive");
    expect(list.scan(4, 4) == std::vector<std::pair<int, int>>{{4, 41}}, "single-key scan");
    expect(list.scan(3, 3).empty(), "scan of a missing key is empty");
}

void testErase() {
    SkipList<int, int> list;
    list.insert(1, 10);
    list.insert(2, 20);
    list.insert(3, 30);
    expect(!list.erase(9), "erase of a missing key returns false");
    expect(list.erase(2), "erase of an existing key returns true");
    expect(list.size() == 2, "size decreases after erase");
    expect(!list.contains(2), "erased key is gone");
    expect(list.get(1) == std::optional<int>(10), "left neighbor remains");
    expect(list.get(3) == std::optional<int>(30), "right neighbor remains");
    expect(list.scan(1, 3) == std::vector<std::pair<int, int>>{{1, 10}, {3, 30}},
           "scan skips the erased key");
    expect(list.erase(1), "erase the first key");
    expect(list.erase(3), "erase the last key");
    expect(list.empty(), "list is empty after erasing every key");
    expect(!list.erase(1), "erase on an empty list returns false");
}

void testDefaultKeyAndStrings() {
    SkipList<int, int> numbers;
    numbers.insert(0, 42);
    expect(numbers.contains(0), "zero is a real key");
    expect(numbers.get(0) == std::optional<int>(42), "zero maps to its value");
    expect(numbers.scan(0, 0) == std::vector<std::pair<int, int>>{{0, 42}}, "scan includes zero");

    SkipList<std::string, int> words;
    words.insert("b", 2);
    words.insert("a", 1);
    words.insert("", 0);
    words.insert("c", 3);
    expect(words.size() == 4, "string list size");
    expect(words.get("") == std::optional<int>(0), "empty string is a real key");
    const std::vector<std::pair<std::string, int>> expected{{"", 0}, {"a", 1}, {"b", 2}, {"c", 3}};
    expect(words.scan("", "c") == expected, "string scan is ordered");
}

void testClearAndReuse() {
    SkipList<int, int> list;
    list.insert(1, 10);
    list.insert(2, 20);
    list.clear();
    expect(list.empty(), "cleared list is empty");
    expect(list.size() == 0, "cleared size is 0");
    expect(!list.contains(1), "cleared key is gone");
    expect(list.scan(1, 2).empty(), "scan after clear is empty");
    list.insert(7, 70);
    expect(list.size() == 1, "insert works after clear");
    expect(list.get(7) == std::optional<int>(70), "value inserted after clear");
}

void testManyUpdates() {
    SkipList<int, int> list;
    constexpr int count = 200;
    for (int key = 0; key < count; ++key) {
        list.insert(key, key);
    }
    expect(list.size() == static_cast<std::size_t>(count), "bulk insert size");
    for (int key = 0; key < count; ++key) {
        list.insert(key, key + 1);
    }
    expect(list.size() == static_cast<std::size_t>(count), "bulk update keeps size");

    for (int key = 0; key < count; key += 2) {
        expect(list.erase(key), "bulk erase even key");
    }
    expect(list.size() == static_cast<std::size_t>(count / 2), "half of the keys remain");

    const auto scanned = list.scan(0, count - 1);
    expect(scanned.size() == static_cast<std::size_t>(count / 2),
           "scan returns the remaining keys");
    int previous = -1;
    for (const auto& entry : scanned) {
        expect(entry.first > previous, "remaining keys stay ordered");
        expect(entry.first % 2 == 1, "only odd keys remain");
        expect(entry.second == entry.first + 1, "updated value is kept");
        previous = entry.first;
    }

    list.clear();
    expect(list.empty(), "bulk list is empty after clear");
}

} // namespace

int main() {
    testDefaultList();
    testConstructWithOnePair();
    testInsertUpdateAndOrder();
    testErase();
    testDefaultKeyAndStrings();
    testClearAndReuse();
    testManyUpdates();

    if (gFailures != 0) {
        std::cerr << gFailures << " assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "skiplist modular tests passed\n";
    return EXIT_SUCCESS;
}
