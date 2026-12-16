#include "iterators/fusedIterator.h"
#include "iterators/mergeIterator.h"
#include "lsmStorageEngine/lsmStorageInner.h"
#include "memTable/memTable.h"
#include "sst/blockCache.h"
#include "sst/sst.h"
#include "sst/sstBuilder.h"
#include "sst/sstIterator.h"

#include <atomic>
#include <filesystem>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace {

int gFailed = 0;

using Row = std::pair<std::vector<uint8_t>, std::vector<uint8_t>>;

std::vector<uint8_t> bytes(std::string_view text) {
    return std::vector<uint8_t>(text.begin(), text.end());
}

Row row(std::string_view key, std::string_view value) {
    return {bytes(key), bytes(value)};
}

void check(bool condition, const char* expression, int line) {
    if (!condition) {
        throw std::runtime_error(std::string(expression) + " failed at line " +
                                 std::to_string(line));
    }
}

#define CHECK(condition) check(static_cast<bool>(condition), #condition, __LINE__)

struct TempDir {
    std::filesystem::path path;
    explicit TempDir(std::string_view name)
        : path(std::filesystem::temp_directory_path() / ("mini-lsm-" + std::string(name))) {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    TempDir(TempDir&&) = delete;
    TempDir& operator=(TempDir&&) = delete;
    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
};

template <typename Iter> std::vector<Row> collect(Iter iter) {
    std::vector<Row> rows;
    while (iter.isValid()) {
        rows.emplace_back(std::vector<uint8_t>(iter.key().begin(), iter.key().end()),
                          std::vector<uint8_t>(iter.value().begin(), iter.value().end()));
        iter.next();
    }
    return rows;
}

void expectKeys(const std::vector<Row>& rows, std::initializer_list<const char*> keys) {
    CHECK(rows.size() == keys.size());
    std::size_t index = 0;
    for (const char* key : keys) {
        CHECK(rows[index].first == bytes(key));
        CHECK(rows[index].second == bytes(key));
        ++index;
    }
}

class MockIterator {
  public:
    MockIterator(std::vector<Row> entries, int* nextCalls, int throwOnCall)
        : entries_(std::move(entries)), nextCalls_(nextCalls), throwOnCall_(throwOnCall) {}

    bool isValid() const noexcept {
        return idx_ < entries_.size();
    }

    std::span<const uint8_t> key() const {
        if (!isValid()) {
            throw std::out_of_range("MockIterator is invalid");
        }
        return entries_[idx_].first;
    }

    std::span<const uint8_t> value() const {
        if (!isValid()) {
            throw std::out_of_range("MockIterator is invalid");
        }
        return entries_[idx_].second;
    }

    void next() {
        if (!isValid()) {
            return;
        }
        if (nextCalls_ != nullptr) {
            ++(*nextCalls_);
            if (throwOnCall_ > 0 && *nextCalls_ == throwOnCall_) {
                throw std::runtime_error("mock next failed");
            }
        }
        ++idx_;
    }

    std::size_t numActiveIterators() const noexcept {
        return 1;
    }

  private:
    std::vector<Row> entries_;
    std::size_t idx_{0};
    int* nextCalls_{nullptr};
    int throwOnCall_{-1};
};

void freeze(LsmStorageInner& storage) {
    std::unique_lock lock(storage.globalLock());
    storage.forceFreezeMemtable(lock);
}

void testMemTableBounds() {
    auto table = MemTable::create(1);
    for (const char* key : {"a", "b", "c", "d", "e"}) {
        table->put(bytes(key), bytes(key));
    }

    const Bound lowerUnbounded = Bound::unbounded();
    const Bound lowerIncluded = Bound::included(bytes("b"));
    const Bound lowerExcluded = Bound::excluded(bytes("b"));
    const Bound upperUnbounded = Bound::unbounded();
    const Bound upperIncluded = Bound::included(bytes("d"));
    const Bound upperExcluded = Bound::excluded(bytes("d"));

    expectKeys(collect(table->scan(lowerUnbounded, upperUnbounded)), {"a", "b", "c", "d", "e"});
    expectKeys(collect(table->scan(lowerUnbounded, upperIncluded)), {"a", "b", "c", "d"});
    expectKeys(collect(table->scan(lowerUnbounded, upperExcluded)), {"a", "b", "c"});
    expectKeys(collect(table->scan(lowerIncluded, upperUnbounded)), {"b", "c", "d", "e"});
    expectKeys(collect(table->scan(lowerIncluded, upperIncluded)), {"b", "c", "d"});
    expectKeys(collect(table->scan(lowerIncluded, upperExcluded)), {"b", "c"});
    expectKeys(collect(table->scan(lowerExcluded, upperUnbounded)), {"c", "d", "e"});
    expectKeys(collect(table->scan(lowerExcluded, upperIncluded)), {"c", "d"});
    expectKeys(collect(table->scan(lowerExcluded, upperExcluded)), {"c"});

    CHECK(collect(table->scan(Bound::included(bytes("b")), Bound::included(bytes("a")))).empty());
    CHECK(collect(table->scan(Bound::included(bytes("a")), Bound::excluded(bytes("a")))).empty());
    CHECK(collect(table->scan(Bound::excluded(bytes("a")), Bound::included(bytes("a")))).empty());
    CHECK(collect(table->scan(Bound::excluded(bytes("a")), Bound::excluded(bytes("a")))).empty());

    table->put(bytes("b"), {});
    auto withTombstone = collect(table->scan(Bound::unbounded(), Bound::unbounded()));
    CHECK(withTombstone.size() == 5);
    CHECK(withTombstone[1].first == bytes("b"));
    CHECK(withTombstone[1].second.empty());

    auto iter = table->scan(Bound::unbounded(), Bound::unbounded());
    CHECK(iter.numActiveIterators() == 1);
    while (iter.isValid()) {
        iter.next();
    }
    CHECK(!iter.isValid());
    CHECK(iter.numActiveIterators() == 1);
    iter.next();
    bool threw = false;
    try {
        (void)iter.key();
    } catch (const std::out_of_range&) {
        threw = true;
    }
    CHECK(threw);

    auto source = table->scan(Bound::included(bytes("c")), Bound::unbounded());
    CHECK(source.isValid());
    MemTableIterator moved(std::move(source));
    CHECK(!source.isValid());
    CHECK(moved.isValid());
    CHECK(std::vector<uint8_t>(moved.key().begin(), moved.key().end()) == bytes("c"));
    MemTableIterator assigned(std::vector<Row>{});
    CHECK(!assigned.isValid());
    CHECK(assigned.numActiveIterators() == 1);
    assigned = std::move(moved);
    CHECK(!moved.isValid());
    CHECK(assigned.isValid());
    CHECK(std::vector<uint8_t>(assigned.key().begin(), assigned.key().end()) == bytes("c"));
}

void testMergeLazyAndPriority() {
    int calls0 = 0;
    int calls1 = 0;
    std::vector<std::unique_ptr<MockIterator>> iters;
    iters.push_back(std::make_unique<MockIterator>(std::vector<Row>{row("b", "B0"), row("d", "D0")},
                                                   &calls0, -1));
    iters.push_back(std::make_unique<MockIterator>(
        std::vector<Row>{row("a", "A1"), row("b", "B1"), row("c", "C1")}, &calls1, -1));
    auto merged = MergeIterator<MockIterator>::create(std::move(iters));
    CHECK(calls0 == 0);
    CHECK(calls1 == 0);
    CHECK(std::vector<uint8_t>(merged.key().begin(), merged.key().end()) == bytes("a"));
    CHECK(std::vector<uint8_t>(merged.value().begin(), merged.value().end()) == bytes("A1"));

    merged.next();
    CHECK(calls0 == 0);
    CHECK(calls1 == 1);
    CHECK(std::vector<uint8_t>(merged.value().begin(), merged.value().end()) == bytes("B0"));

    merged.next();
    CHECK(calls0 == 1);
    CHECK(calls1 == 2);
    CHECK(std::vector<uint8_t>(merged.value().begin(), merged.value().end()) == bytes("C1"));

    merged.next();
    CHECK(calls0 == 1);
    CHECK(calls1 == 3);
    CHECK(std::vector<uint8_t>(merged.value().begin(), merged.value().end()) == bytes("D0"));

    merged.next();
    CHECK(!merged.isValid());
    CHECK(calls0 == 2);
    CHECK(calls1 == 3);

    int priority0 = 0;
    int priority1 = 0;
    int priority2 = 0;
    std::vector<std::unique_ptr<MockIterator>> priority;
    priority.push_back(std::make_unique<MockIterator>(
        std::vector<Row>{row("a", "1"), row("b", "1")}, &priority0, -1));
    priority.push_back(std::make_unique<MockIterator>(
        std::vector<Row>{row("a", "2"), row("b", "2")}, &priority1, -1));
    priority.push_back(
        std::make_unique<MockIterator>(std::vector<Row>{row("b", "3")}, &priority2, -1));
    auto chosen = collect(MergeIterator<MockIterator>::create(std::move(priority)));
    CHECK(chosen.size() == 2);
    CHECK(chosen[0] == row("a", "1"));
    CHECK(chosen[1] == row("b", "1"));

    auto newer = MemTable::create(1);
    auto older = MemTable::create(2);
    newer->put(bytes("a"), bytes("new"));
    newer->put(bytes("c"), bytes("new"));
    older->put(bytes("b"), bytes("old"));
    older->put(bytes("c"), bytes("old"));
    std::vector<std::unique_ptr<MemTableIterator>> tables;
    tables.push_back(
        std::make_unique<MemTableIterator>(newer->scan(Bound::unbounded(), Bound::unbounded())));
    tables.push_back(
        std::make_unique<MemTableIterator>(older->scan(Bound::unbounded(), Bound::unbounded())));
    auto fromTables = collect(MergeIterator<MemTableIterator>::create(std::move(tables)));
    CHECK(fromTables.size() == 3);
    CHECK(fromTables[0] == row("a", "new"));
    CHECK(fromTables[1] == row("b", "old"));
    CHECK(fromTables[2] == row("c", "new"));
}

void testMergeEmptyAndErrors() {
    auto empty = MergeIterator<MockIterator>::create({});
    CHECK(!empty.isValid());
    CHECK(empty.numActiveIterators() == 0);
    empty.next();
    bool threw = false;
    try {
        (void)empty.key();
    } catch (const std::out_of_range&) {
        threw = true;
    }
    CHECK(threw);

    int unusedCalls = 0;
    int liveCalls = 0;
    std::vector<std::unique_ptr<MockIterator>> partial;
    partial.push_back(std::make_unique<MockIterator>(std::vector<Row>{}, &unusedCalls, -1));
    partial.push_back(
        std::make_unique<MockIterator>(std::vector<Row>{row("a", "a")}, &liveCalls, -1));
    auto one = MergeIterator<MockIterator>::create(std::move(partial));
    CHECK(unusedCalls == 0);
    CHECK(liveCalls == 0);
    CHECK(one.numActiveIterators() == 1);
    CHECK(collect(std::move(one)).size() == 1);

    int callA = 0;
    int callB = 0;
    int callC = 0;
    std::vector<std::unique_ptr<MockIterator>> three;
    three.push_back(std::make_unique<MockIterator>(std::vector<Row>{row("a", "a")}, &callA, -1));
    three.push_back(std::make_unique<MockIterator>(std::vector<Row>{row("b", "b")}, &callB, -1));
    three.push_back(std::make_unique<MockIterator>(std::vector<Row>{row("c", "c")}, &callC, -1));
    auto active = MergeIterator<MockIterator>::create(std::move(three));
    CHECK(active.numActiveIterators() == 3);
    active.next();
    CHECK(active.numActiveIterators() == 2);
    active.next();
    CHECK(active.numActiveIterators() == 1);
    active.next();
    CHECK(!active.isValid());
    CHECK(active.numActiveIterators() == 0);

    int boom = 0;
    std::vector<std::unique_ptr<MockIterator>> failing;
    failing.push_back(std::make_unique<MockIterator>(std::vector<Row>{row("a", "a")}, &boom, 1));
    auto currentThrows = MergeIterator<MockIterator>::create(std::move(failing));
    threw = false;
    try {
        currentThrows.next();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);

    int newerCalls = 0;
    int olderCalls = 0;
    std::vector<std::unique_ptr<MockIterator>> dedupThrow;
    dedupThrow.push_back(
        std::make_unique<MockIterator>(std::vector<Row>{row("a", "new")}, &newerCalls, -1));
    dedupThrow.push_back(
        std::make_unique<MockIterator>(std::vector<Row>{row("a", "old")}, &olderCalls, 1));
    auto heapThrows = MergeIterator<MockIterator>::create(std::move(dedupThrow));
    threw = false;
    try {
        heapThrows.next();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
    CHECK(olderCalls == 1);
}

void testFused() {
    int calls = 0;
    FusedIterator<MockIterator> fused(
        MockIterator(std::vector<Row>{row("a", "a"), row("b", "b")}, &calls, -1));
    CHECK(fused.numActiveIterators() == 1);
    fused.next();
    fused.next();
    CHECK(!fused.isValid());
    fused.next();
    fused.next();
    CHECK(!fused.isValid());
    bool threw = false;
    try {
        (void)fused.key();
    } catch (const std::out_of_range&) {
        threw = true;
    }
    CHECK(threw);
    threw = false;
    try {
        (void)fused.value();
    } catch (const std::out_of_range&) {
        threw = true;
    }
    CHECK(threw);

    int errors = 0;
    FusedIterator<MockIterator> tainted(MockIterator(std::vector<Row>{row("a", "a")}, &errors, 1));
    threw = false;
    try {
        tainted.next();
    } catch (const std::runtime_error& ex) {
        threw = std::string(ex.what()).find("mock next failed") != std::string::npos;
    }
    CHECK(threw);
    CHECK(!tainted.isValid());
    CHECK(errors == 1);
    threw = false;
    try {
        tainted.next();
    } catch (const std::runtime_error& ex) {
        threw = std::string(ex.what()).find("the iterator is tainted") != std::string::npos;
    }
    CHECK(threw);
    CHECK(errors == 1);
    threw = false;
    try {
        (void)tainted.key();
    } catch (const std::out_of_range&) {
        threw = true;
    }
    CHECK(threw);
}

void testEngineScan() {
    TempDir scanDir("day2-scan");
    auto storage = LsmStorageInner::open(scanDir.path, LsmStorageOptions::defaultForWeek1Test());
    storage->put(bytes("a"), bytes("a"));
    storage->put(bytes("b"), bytes("b"));
    storage->put(bytes("c"), bytes("c"));
    freeze(*storage);
    storage->put(bytes("d"), bytes("d"));
    storage->put(bytes("e"), bytes("e"));

    expectKeys(collect(storage->scan(Bound::unbounded(), Bound::unbounded())),
               {"a", "b", "c", "d", "e"});
    expectKeys(collect(storage->scan(Bound::unbounded(), Bound::included(bytes("d")))),
               {"a", "b", "c", "d"});
    expectKeys(collect(storage->scan(Bound::unbounded(), Bound::excluded(bytes("d")))),
               {"a", "b", "c"});
    expectKeys(collect(storage->scan(Bound::included(bytes("b")), Bound::unbounded())),
               {"b", "c", "d", "e"});
    expectKeys(collect(storage->scan(Bound::included(bytes("b")), Bound::included(bytes("d")))),
               {"b", "c", "d"});
    expectKeys(collect(storage->scan(Bound::included(bytes("b")), Bound::excluded(bytes("d")))),
               {"b", "c"});
    expectKeys(collect(storage->scan(Bound::excluded(bytes("b")), Bound::unbounded())),
               {"c", "d", "e"});
    expectKeys(collect(storage->scan(Bound::excluded(bytes("b")), Bound::included(bytes("d")))),
               {"c", "d"});
    expectKeys(collect(storage->scan(Bound::excluded(bytes("b")), Bound::excluded(bytes("d")))),
               {"c"});

    TempDir leadingDir("day2-leading");
    auto leading = LsmStorageInner::open(leadingDir.path, LsmStorageOptions::defaultForWeek1Test());
    leading->put(bytes("a"), bytes("a"));
    leading->put(bytes("b"), bytes("b"));
    leading->put(bytes("c"), bytes("c"));
    leading->del(bytes("a"));
    expectKeys(collect(leading->scan(Bound::unbounded(), Bound::unbounded())), {"b", "c"});

    TempDir middleDir("day2-middle");
    auto middle = LsmStorageInner::open(middleDir.path, LsmStorageOptions::defaultForWeek1Test());
    middle->put(bytes("a"), bytes("a"));
    middle->put(bytes("b"), bytes("b"));
    middle->put(bytes("c"), bytes("c"));
    middle->del(bytes("b"));
    expectKeys(collect(middle->scan(Bound::unbounded(), Bound::unbounded())), {"a", "c"});

    TempDir consecutiveDir("day2-consecutive");
    auto consecutive =
        LsmStorageInner::open(consecutiveDir.path, LsmStorageOptions::defaultForWeek1Test());
    consecutive->put(bytes("a"), bytes("a"));
    consecutive->put(bytes("b"), bytes("b"));
    consecutive->put(bytes("c"), bytes("c"));
    consecutive->put(bytes("d"), bytes("d"));
    consecutive->del(bytes("b"));
    consecutive->del(bytes("c"));
    expectKeys(collect(consecutive->scan(Bound::unbounded(), Bound::unbounded())), {"a", "d"});

    TempDir trailingDir("day2-trailing");
    auto trailing =
        LsmStorageInner::open(trailingDir.path, LsmStorageOptions::defaultForWeek1Test());
    trailing->put(bytes("a"), bytes("a"));
    trailing->put(bytes("b"), bytes("b"));
    trailing->put(bytes("c"), bytes("c"));
    trailing->del(bytes("c"));
    expectKeys(collect(trailing->scan(Bound::unbounded(), Bound::unbounded())), {"a", "b"});

    TempDir allTombstonesDir("day2-all-tombstones");
    auto allTombstones =
        LsmStorageInner::open(allTombstonesDir.path, LsmStorageOptions::defaultForWeek1Test());
    allTombstones->put(bytes("a"), bytes("a"));
    allTombstones->put(bytes("b"), bytes("b"));
    allTombstones->del(bytes("a"));
    allTombstones->del(bytes("b"));
    auto hidden = allTombstones->scan(Bound::unbounded(), Bound::unbounded());
    CHECK(!hidden.isValid());
    hidden.next();
    bool threw = false;
    try {
        (void)hidden.key();
    } catch (const std::out_of_range&) {
        threw = true;
    }
    CHECK(threw);

    TempDir layeredDir("day2-layered");
    auto layered = LsmStorageInner::open(layeredDir.path, LsmStorageOptions::defaultForWeek1Test());
    layered->put(bytes("a"), bytes("old"));
    layered->put(bytes("b"), bytes("old"));
    freeze(*layered);
    layered->del(bytes("a"));
    layered->put(bytes("b"), bytes("new"));
    auto layeredRows = collect(layered->scan(Bound::unbounded(), Bound::unbounded()));
    CHECK(layeredRows.size() == 1);
    CHECK(layeredRows[0] == row("b", "new"));
}

void testSnapshotIsolation() {
    TempDir dir("day2-snapshot");
    auto storage = LsmStorageInner::open(dir.path, LsmStorageOptions::defaultForWeek1Test());
    storage->put(bytes("a"), bytes("a"));
    storage->put(bytes("b"), bytes("b"));
    storage->put(bytes("c"), bytes("c"));
    auto expected = collect(storage->scan(Bound::unbounded(), Bound::unbounded()));
    auto live = storage->scan(Bound::unbounded(), Bound::unbounded());

    std::atomic<int> mutations{0};
    std::thread worker([&] {
        for (int index = 0; index < 40; ++index) {
            storage->put(bytes("z"), bytes("zz"));
            storage->del(bytes("z"));
            std::unique_lock lock(storage->globalLock());
            storage->forceFreezeMemtable(lock);
            mutations.fetch_add(1, std::memory_order_relaxed);
        }
    });
    while (mutations.load(std::memory_order_relaxed) == 0) {
        std::this_thread::yield();
    }
    auto actual = collect(std::move(live));
    worker.join();
    CHECK(actual == expected);
}

void testSstMergeContract() {
    struct RemoveFile {
        std::filesystem::path path;
        explicit RemoveFile(std::filesystem::path file) : path(std::move(file)) {}
        RemoveFile(const RemoveFile&) = delete;
        RemoveFile& operator=(const RemoveFile&) = delete;
        RemoveFile(RemoveFile&&) = delete;
        RemoveFile& operator=(RemoveFile&&) = delete;
        ~RemoveFile() {
            std::error_code error;
            std::filesystem::remove(path, error);
        }
    };
    const auto root = std::filesystem::temp_directory_path();
    RemoveFile newestFile(root / "mini-lsm-prep-merge-new.sst");
    RemoveFile middleFile(root / "mini-lsm-prep-merge-mid.sst");
    RemoveFile oldestFile(root / "mini-lsm-prep-merge-old.sst");
    auto cache = std::make_shared<BlockCache>(8);

    auto build = [&](const std::filesystem::path& path, uint32_t id,
                     std::initializer_list<std::pair<std::string_view, std::string_view>> rows) {
        SSTBuilder builder(4096);
        for (const auto& [key, value] : rows) {
            CHECK(builder.add(bytes(key), bytes(value)));
        }
        return std::make_shared<SSTable>(builder.build(path.string(), id, cache));
    };
    auto newest = build(newestFile.path, 1, {{"a", "new"}, {"b", ""}, {"d", "from0"}});
    auto middle = build(middleFile.path, 2, {{"a", "old"}, {"b", "from1"}, {"c", "from1"}});
    auto oldest = build(oldestFile.path, 3, {{"b", "older"}, {"c", "older"}, {"e", "from2"}});

    {
        auto iter = SSTableIterator::createAndSeekToFirst(newest);
        CHECK(iter.isValid());
        CHECK(iter.numActiveIterators() == 1);
        SSTableIterator moved = std::move(iter);
        CHECK(moved.isValid());
        CHECK(!iter.isValid());
        CHECK(iter.numActiveIterators() == 0);
        iter.next();
        SSTableIterator assigned = SSTableIterator::createAndSeekToFirst(middle);
        assigned = std::move(moved);
        CHECK(!moved.isValid());
        CHECK(moved.numActiveIterators() == 0);
        moved.next();
        CHECK(assigned.isValid());
    }

    auto makeIter = [](const std::shared_ptr<SSTable>& table) {
        return std::make_unique<SSTableIterator>(SSTableIterator::createAndSeekToFirst(table));
    };
    {
        std::vector<std::unique_ptr<SSTableIterator>> iters;
        iters.push_back(makeIter(newest));
        auto merged = MergeIterator<SSTableIterator>::create(std::move(iters));
        MergeIterator<SSTableIterator> moved = std::move(merged);
        CHECK(moved.isValid());
        CHECK(!merged.isValid());
        CHECK(merged.numActiveIterators() == 0);
        merged.next();
        MergeIterator<SSTableIterator> assigned = MergeIterator<SSTableIterator>::create({});
        assigned = std::move(moved);
        CHECK(!moved.isValid());
        CHECK(moved.numActiveIterators() == 0);
        moved.next();
        CHECK(assigned.isValid());
    }

    std::vector<std::unique_ptr<SSTableIterator>> iters;
    iters.push_back(makeIter(newest));
    iters.push_back(makeIter(middle));
    iters.push_back(makeIter(oldest));
    auto merged = MergeIterator<SSTableIterator>::create(std::move(iters));
    CHECK(merged.numActiveIterators() == 3);

    std::vector<Row> rows;
    std::vector<std::size_t> active{merged.numActiveIterators()};
    while (merged.isValid()) {
        rows.emplace_back(std::vector<uint8_t>(merged.key().begin(), merged.key().end()),
                          std::vector<uint8_t>(merged.value().begin(), merged.value().end()));
        merged.next();
        active.push_back(merged.numActiveIterators());
    }
    CHECK(rows.size() == 5);
    CHECK(rows[0] == row("a", "new"));
    CHECK(rows[1] == row("b", ""));
    CHECK(rows[2] == row("c", "from1"));
    CHECK(rows[3] == row("d", "from0"));
    CHECK(rows[4] == row("e", "from2"));
    CHECK(active.front() == 3);
    CHECK(active.back() == 0);
    bool decreased = false;
    for (std::size_t index = 1; index < active.size(); ++index) {
        CHECK(active[index] <= active[index - 1]);
        if (active[index] < active[index - 1]) {
            decreased = true;
        }
    }
    CHECK(decreased);
    CHECK(!merged.isValid());
    merged.next();
}

void run(const char* name, void (*fn)()) {
    try {
        fn();
        std::cout << "PASS " << name << "\n";
    } catch (const std::exception& ex) {
        std::cerr << "FAIL " << name << ": " << ex.what() << "\n";
        ++gFailed;
    }
}

} // namespace

int main() {
    run("memtable bounds", testMemTableBounds);
    run("merge lazy and priority", testMergeLazyAndPriority);
    run("merge empty and errors", testMergeEmptyAndErrors);
    run("fused", testFused);
    run("engine scan", testEngineScan);
    run("snapshot isolation", testSnapshotIsolation);
    run("sst merge contract", testSstMergeContract);
    return gFailed == 0 ? 0 : 1;
}
