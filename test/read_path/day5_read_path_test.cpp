#include "iterators/fusedIterator.h"
#include "iterators/mergeIterator.h"
#include "iterators/twoMergeIterator.h"
#include "lsmStorageEngine/lsmStorageInner.h"
#include "memTable/memTable.h"
#include "memTable/memTableIterator.h"
#include "sst/blockCache.h"
#include "sst/sst.h"
#include "sst/sstBuilder.h"
#include "sst/sstIterator.h"

#include <atomic>
#include <cstdint>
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

template <typename Iter> std::vector<Row> collect(Iter iter) {
    std::vector<Row> rows;
    while (iter.isValid()) {
        rows.emplace_back(std::vector<uint8_t>(iter.key().begin(), iter.key().end()),
                          std::vector<uint8_t>(iter.value().begin(), iter.value().end()));
        iter.next();
    }
    return rows;
}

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

class MockIterator {
  public:
    MockIterator(std::vector<Row> entries, int* nextCalls = nullptr, int throwOnCall = -1)
        : entries_(std::move(entries)), next_calls_(nextCalls), throw_on_call_(throwOnCall) {}

    ~MockIterator() = default;
    MockIterator(const MockIterator&) = delete;
    MockIterator& operator=(const MockIterator&) = delete;
    MockIterator(MockIterator&& other) noexcept
        : entries_(std::move(other.entries_)), idx_(other.idx_), next_calls_(other.next_calls_),
          throw_on_call_(other.throw_on_call_) {
        other.entries_.clear();
        other.idx_ = 0;
    }
    MockIterator& operator=(MockIterator&& other) noexcept {
        if (this != &other) {
            entries_ = std::move(other.entries_);
            idx_ = other.idx_;
            next_calls_ = other.next_calls_;
            throw_on_call_ = other.throw_on_call_;
            other.entries_.clear();
            other.idx_ = 0;
        }
        return *this;
    }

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
        if (next_calls_ != nullptr) {
            ++(*next_calls_);
            if (throw_on_call_ > 0 && *next_calls_ == throw_on_call_) {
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
    int* next_calls_{nullptr};
    int throw_on_call_{-1};
};

void testTwoMergePriority() {
    auto iter1 = TwoMergeIterator<MockIterator, MockIterator>::create(
        MockIterator({row("a", "1.1"), row("b", "2.1"), row("c", "3.1")}),
        MockIterator({row("a", "1.2"), row("b", "2.2"), row("c", "3.2"), row("d", "4.2")}));
    CHECK(iter1.numActiveIterators() == 2);
    const auto rows1 = collect(std::move(iter1));
    CHECK(rows1 ==
          (std::vector<Row>{row("a", "1.1"), row("b", "2.1"), row("c", "3.1"), row("d", "4.2")}));

    auto iter2 = TwoMergeIterator<MockIterator, MockIterator>::create(
        MockIterator({row("a", "1.2"), row("b", "2.2"), row("c", "3.2"), row("d", "4.2")}),
        MockIterator({row("a", "1.1"), row("b", "2.1"), row("c", "3.1")}));
    const auto rows2 = collect(std::move(iter2));
    CHECK(rows2 ==
          (std::vector<Row>{row("a", "1.2"), row("b", "2.2"), row("c", "3.2"), row("d", "4.2")}));
}

void testTwoMergeInterleaved() {
    auto iter = TwoMergeIterator<MockIterator, MockIterator>::create(
        MockIterator({row("b", "2.2"), row("c", "3.2"), row("d", "4.2")}),
        MockIterator({row("a", "1.1"), row("b", "2.1"), row("c", "3.1")}));
    const auto rows = collect(std::move(iter));
    CHECK(rows ==
          (std::vector<Row>{row("a", "1.1"), row("b", "2.2"), row("c", "3.2"), row("d", "4.2")}));
}

void testTwoMergeEmpty() {
    auto leftOnly = TwoMergeIterator<MockIterator, MockIterator>::create(
        MockIterator({row("b", "2.2"), row("c", "3.2"), row("d", "4.2")}), MockIterator({}));
    CHECK(collect(std::move(leftOnly)) ==
          (std::vector<Row>{row("b", "2.2"), row("c", "3.2"), row("d", "4.2")}));

    auto rightOnly = TwoMergeIterator<MockIterator, MockIterator>::create(
        MockIterator({}), MockIterator({row("b", "2.2"), row("c", "3.2"), row("d", "4.2")}));
    CHECK(collect(std::move(rightOnly)) ==
          (std::vector<Row>{row("b", "2.2"), row("c", "3.2"), row("d", "4.2")}));

    auto bothEmpty =
        TwoMergeIterator<MockIterator, MockIterator>::create(MockIterator({}), MockIterator({}));
    CHECK(!bothEmpty.isValid());
    bothEmpty.next();
    CHECK(!bothEmpty.isValid());
    bool threwKey = false;
    try {
        (void)bothEmpty.key();
    } catch (const std::out_of_range&) {
        threwKey = true;
    }
    CHECK(threwKey);
    bool threwValue = false;
    try {
        (void)bothEmpty.value();
    } catch (const std::out_of_range&) {
        threwValue = true;
    }
    CHECK(threwValue);
}

void testTwoMergeCrossTypeMemtableAndSst() {
    const auto root = std::filesystem::temp_directory_path();
    RemoveFile sstFile1(root / "mini-lsm-day5-task1-sst1.sst");
    RemoveFile sstFile2(root / "mini-lsm-day5-task1-sst2.sst");
    auto cache = std::make_shared<BlockCache>(16);

    auto buildSst = [&](const std::filesystem::path& path, uint32_t id,
                        std::initializer_list<Row> entries) {
        SSTBuilder builder(64);
        for (const auto& [k, v] : entries) {
            CHECK(builder.add(k, v));
        }
        return std::make_shared<const SSTable>(builder.build(path.string(), id, cache));
    };

    const std::vector<uint8_t> highKey1{0x80};
    const std::vector<uint8_t> highKey2{0xff};

    auto sstNew = buildSst(
        sstFile1.path, 1,
        {row("a", "sst-new"), row("c", ""), row("e", "sst-new"), {highKey1, bytes("sst-80")}});
    auto sstOld = buildSst(sstFile2.path, 2,
                           {row("a", "sst-old"),
                            row("b", "sst-old"),
                            row("c", "sst-old"),
                            row("d", "sst-old"),
                            {highKey2, bytes("sst-ff")}});

    auto memNew = MemTable::create(3);
    auto memOld = MemTable::create(4);
    memNew->put(bytes("b"), {});
    memNew->put(bytes("c"), bytes("mem-revived"));
    memNew->put(highKey1, bytes("mem-80"));
    memOld->put(bytes("a"), bytes("mem-old"));
    memOld->put(bytes("b"), bytes("mem-old"));

    auto makeMerged = [&]() {
        std::vector<std::unique_ptr<MemTableIterator>> memIters;
        memIters.push_back(std::make_unique<MemTableIterator>(
            memNew->scan(Bound::unbounded(), Bound::unbounded())));
        memIters.push_back(std::make_unique<MemTableIterator>(
            memOld->scan(Bound::unbounded(), Bound::unbounded())));
        auto memMerged = MergeIterator<MemTableIterator>::create(std::move(memIters));

        std::vector<std::unique_ptr<SSTableIterator>> sstIters;
        sstIters.push_back(
            std::make_unique<SSTableIterator>(SSTableIterator::createAndSeekToFirst(sstNew)));
        sstIters.push_back(
            std::make_unique<SSTableIterator>(SSTableIterator::createAndSeekToFirst(sstOld)));
        auto sstMerged = MergeIterator<SSTableIterator>::create(std::move(sstIters));

        return TwoMergeIterator<MergeIterator<MemTableIterator>,
                                MergeIterator<SSTableIterator>>::create(std::move(memMerged),
                                                                        std::move(sstMerged));
    };

    auto iter = makeMerged();
    CHECK(iter.numActiveIterators() == 4);
    const std::vector<Row> expected{
        row("a", "mem-old"),         row("b", ""),        row("c", "mem-revived"),
        row("d", "sst-old"),         row("e", "sst-new"), {highKey1, bytes("mem-80")},
        {highKey2, bytes("sst-ff")},
    };
    std::vector<Row> actual;
    while (iter.isValid()) {
        actual.emplace_back(std::vector<uint8_t>(iter.key().begin(), iter.key().end()),
                            std::vector<uint8_t>(iter.value().begin(), iter.value().end()));
        iter.next();
    }
    CHECK(actual == expected);
    CHECK(!iter.isValid());
    CHECK(iter.numActiveIterators() == 0);
    iter.next();

    std::vector<std::thread> workers;
    workers.reserve(4);
    for (int workerId = 0; workerId < 4; ++workerId) {
        workers.emplace_back([&] {
            for (int round = 0; round < 16; ++round) {
                auto threadIter = makeMerged();
                const auto rows = collect(std::move(threadIter));
                CHECK(rows == expected);
            }
        });
    }
    for (std::thread& worker : workers) {
        worker.join();
    }
}

void testTwoMergeMoveAndErrors() {
    auto source = TwoMergeIterator<MockIterator, MockIterator>::create(
        MockIterator({row("a", "1"), row("c", "3")}), MockIterator({row("b", "2")}));
    CHECK(source.isValid());
    auto moved = std::move(source);
    CHECK(!source.isValid());
    source.next();
    CHECK(moved.isValid());
    CHECK(std::vector<uint8_t>(moved.key().begin(), moved.key().end()) == bytes("a"));

    auto target =
        TwoMergeIterator<MockIterator, MockIterator>::create(MockIterator({}), MockIterator({}));
    target = std::move(moved);
    CHECK(!moved.isValid());
    moved.next();
    CHECK(collect(std::move(target)) ==
          (std::vector<Row>{row("a", "1"), row("b", "2"), row("c", "3")}));

    int skipCalls = 0;
    bool threwCreate = false;
    try {
        auto failingCreate = TwoMergeIterator<MockIterator, MockIterator>::create(
            MockIterator({row("a", "1")}), MockIterator({row("a", "2")}, &skipCalls, 1));
        (void)failingCreate;
    } catch (const std::runtime_error&) {
        threwCreate = true;
    }
    CHECK(threwCreate);
    CHECK(skipCalls == 1);

    int nextCalls = 0;
    auto inner = TwoMergeIterator<MockIterator, MockIterator>::create(
        MockIterator({row("a", "1"), row("c", "3")}, &nextCalls, 1), MockIterator({row("b", "2")}));
    FusedIterator<TwoMergeIterator<MockIterator, MockIterator>> fused(std::move(inner));
    CHECK(fused.isValid());
    bool threwFirst = false;
    try {
        fused.next();
    } catch (const std::runtime_error& ex) {
        threwFirst = std::string(ex.what()).find("mock next failed") != std::string::npos;
    }
    CHECK(threwFirst);
    CHECK(!fused.isValid());
    bool threwTainted = false;
    try {
        fused.next();
    } catch (const std::runtime_error& ex) {
        threwTainted = std::string(ex.what()).find("the iterator is tainted") != std::string::npos;
    }
    CHECK(threwTainted);
}

void testStorageScanAcrossMemtableAndL0() {
    const auto root = std::filesystem::temp_directory_path();
    RemoveFile sstFile1(root / "mini-lsm-day5-task2-10.sst");
    RemoveFile sstFile2(root / "mini-lsm-day5-task2-11.sst");

    auto storage =
        LsmStorageInner::open(root / "day5-task2-scan", LsmStorageOptions::defaultForWeek1Test());
    storage->put(bytes("1"), bytes("233"));
    storage->put(bytes("2"), bytes("2333"));
    storage->put(bytes("00"), bytes("2333"));
    {
        std::unique_lock lock(storage->globalLock());
        storage->forceFreezeMemtable(lock);
    }
    storage->put(bytes("3"), bytes("23333"));
    storage->del(bytes("1"));

    auto buildSst = [&](const std::filesystem::path& path, uint32_t id,
                        std::initializer_list<Row> entries) {
        SSTBuilder builder(4096);
        for (const auto& [k, v] : entries) {
            CHECK(builder.add(k, v));
        }
        return std::make_shared<const SSTable>(
            builder.build(path.string(), id, storage->blockCache()));
    };

    auto sst1 =
        buildSst(sstFile1.path, 10, {row("0", "2333333"), row("00", "2333333"), row("4", "23")});
    auto sst2 = buildSst(sstFile2.path, 11, {row("4", "")});
    storage->addL0Sstable(sst1);
    storage->addL0Sstable(sst2);

    const std::vector<Row> fullExpected{
        row("0", "2333333"),
        row("00", "2333"),
        row("2", "2333"),
        row("3", "23333"),
    };
    CHECK(collect(storage->scan(Bound::unbounded(), Bound::unbounded())) == fullExpected);
    const std::size_t hitsAfterFirst = storage->blockCache()->hitCount();
    CHECK(collect(storage->scan(Bound::unbounded(), Bound::unbounded())) == fullExpected);
    CHECK(storage->blockCache()->hitCount() > hitsAfterFirst);

    CHECK(collect(storage->scan(Bound::included(bytes("1")), Bound::included(bytes("2")))) ==
          (std::vector<Row>{row("2", "2333")}));
    CHECK(collect(storage->scan(Bound::excluded(bytes("1")), Bound::excluded(bytes("3")))) ==
          (std::vector<Row>{row("2", "2333")}));
    CHECK(collect(storage->scan(Bound::included(bytes("0")), Bound::included(bytes("1")))) ==
          (std::vector<Row>{row("0", "2333333"), row("00", "2333")}));
    CHECK(collect(storage->scan(Bound::excluded(bytes("0")), Bound::included(bytes("1")))) ==
          (std::vector<Row>{row("00", "2333")}));
    CHECK(collect(storage->scan(Bound::unbounded(), Bound::excluded(bytes("2")))) ==
          (std::vector<Row>{row("0", "2333333"), row("00", "2333")}));
    CHECK(collect(storage->scan(Bound::excluded(bytes("2")), Bound::unbounded())) ==
          (std::vector<Row>{row("3", "23333")}));

    CHECK(collect(storage->scan(Bound::included(bytes("3")), Bound::included(bytes("1")))).empty());
    CHECK(collect(storage->scan(Bound::included(bytes("2")), Bound::excluded(bytes("2")))).empty());
    CHECK(collect(storage->scan(Bound::excluded(bytes("2")), Bound::included(bytes("2")))).empty());
    CHECK(collect(storage->scan(Bound::excluded(bytes("2")), Bound::excluded(bytes("2")))).empty());

    storage->del(bytes("0"));
    storage->put(bytes("4"), bytes("revived"));
    CHECK(collect(storage->scan(Bound::unbounded(), Bound::unbounded())) ==
          (std::vector<Row>{row("00", "2333"), row("2", "2333"), row("3", "23333"),
                            row("4", "revived")}));
}

void testStorageScanEndBoundAtSeekPosition() {
    const auto root = std::filesystem::temp_directory_path();
    RemoveFile sstFile(root / "mini-lsm-day5-task2-seek-bound.sst");
    RemoveFile multiBlockFile(root / "mini-lsm-day5-task2-multi-block.sst");

    auto storage = LsmStorageInner::open(root / "day5-task2-seek-bound",
                                         LsmStorageOptions::defaultForWeek1Test());
    {
        SSTBuilder builder(4096);
        CHECK(builder.add(bytes("key00"), bytes("233")));
        CHECK(builder.add(bytes("key11"), bytes("2333")));
        auto sst = std::make_shared<const SSTable>(
            builder.build(sstFile.path.string(), 10, storage->blockCache()));
        storage->addL0Sstable(sst);
    }

    CHECK(collect(storage->scan(Bound::included(bytes("key01")), Bound::included(bytes("key01"))))
              .empty());
    CHECK(collect(storage->scan(Bound::included(bytes("key01")), Bound::excluded(bytes("key11"))))
              .empty());
    CHECK(
        collect(storage->scan(Bound::included(bytes("key01")), Bound::included(bytes("key11")))) ==
        (std::vector<Row>{row("key11", "2333")}));

    auto multiStorage = LsmStorageInner::open(root / "day5-task2-multi-block",
                                              LsmStorageOptions::defaultForWeek1Test());
    {
        SSTBuilder builder(32);
        CHECK(builder.add(bytes("k01"), bytes("value-01-padding")));
        CHECK(builder.add(bytes("k02"), bytes("value-02-padding")));
        CHECK(builder.add(bytes("k03"), bytes("value-03-padding")));
        auto sst = std::make_shared<const SSTable>(
            builder.build(multiBlockFile.path.string(), 20, multiStorage->blockCache()));
        CHECK(sst->numOfBlocks() >= 2);
        multiStorage->addL0Sstable(sst);
    }
    CHECK(
        collect(multiStorage->scan(Bound::excluded(bytes("k01")), Bound::included(bytes("k02")))) ==
        (std::vector<Row>{row("k02", "value-02-padding")}));
    CHECK(collect(multiStorage->scan(Bound::excluded(bytes("k03")), Bound::unbounded())).empty());
}

void testStorageScanSnapshotIsolationWithL0() {
    const auto root = std::filesystem::temp_directory_path();
    RemoveFile baseFile(root / "mini-lsm-day5-task2-snap-base.sst");
    RemoveFile extraFile1(root / "mini-lsm-day5-task2-snap-extra1.sst");
    RemoveFile extraFile2(root / "mini-lsm-day5-task2-snap-extra2.sst");

    auto storage = LsmStorageInner::open(root / "day5-task2-snapshot",
                                         LsmStorageOptions::defaultForWeek1Test());
    {
        SSTBuilder builder(64);
        CHECK(builder.add(bytes("a"), bytes("sst-a")));
        CHECK(builder.add(bytes("b"), bytes("sst-b")));
        CHECK(builder.add(bytes("c"), bytes("sst-c")));
        auto base = std::make_shared<const SSTable>(
            builder.build(baseFile.path.string(), storage->nextSstId(), storage->blockCache()));
        storage->addL0Sstable(base);
    }
    storage->put(bytes("b"), bytes("mem-b"));

    const std::vector<Row> expectedSnapshot{
        row("a", "sst-a"),
        row("b", "mem-b"),
        row("c", "sst-c"),
    };
    auto live = storage->scan(Bound::unbounded(), Bound::unbounded());

    std::atomic<bool> mounted{false};
    std::thread writer([&] {
        SSTBuilder builder1(64);
        CHECK(builder1.add(bytes("a"), bytes("")));
        CHECK(builder1.add(bytes("d"), bytes("new-d")));
        auto extra1 = std::make_shared<const SSTable>(
            builder1.build(extraFile1.path.string(), storage->nextSstId(), storage->blockCache()));
        storage->addL0Sstable(extra1);

        SSTBuilder builder2(64);
        CHECK(builder2.add(bytes("c"), bytes("override-c")));
        auto extra2 = std::make_shared<const SSTable>(
            builder2.build(extraFile2.path.string(), storage->nextSstId(), storage->blockCache()));
        storage->addL0Sstable(extra2);

        storage->del(bytes("b"));
        storage->put(bytes("e"), bytes("mem-e"));
        {
            std::unique_lock lock(storage->globalLock());
            storage->forceFreezeMemtable(lock);
        }
        mounted.store(true, std::memory_order_release);
    });

    while (!mounted.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    CHECK(collect(std::move(live)) == expectedSnapshot);
    writer.join();

    CHECK(collect(storage->scan(Bound::unbounded(), Bound::unbounded())) ==
          (std::vector<Row>{row("c", "override-c"), row("d", "new-d"), row("e", "mem-e")}));
}

void testStorageGetAcrossMemtableAndL0() {
    const auto root = std::filesystem::temp_directory_path();
    RemoveFile sstFile1(root / "mini-lsm-day5-task3-10.sst");
    RemoveFile sstFile2(root / "mini-lsm-day5-task3-11.sst");
    RemoveFile shortCircuitOld(root / "mini-lsm-day5-task3-sc-old.sst");
    RemoveFile shortCircuitNew(root / "mini-lsm-day5-task3-sc-new.sst");

    auto storage =
        LsmStorageInner::open(root / "day5-task3-get", LsmStorageOptions::defaultForWeek1Test());
    storage->put(bytes("1"), bytes("233"));
    storage->put(bytes("2"), bytes("2333"));
    storage->put(bytes("00"), bytes("2333"));
    {
        std::unique_lock lock(storage->globalLock());
        storage->forceFreezeMemtable(lock);
    }
    storage->put(bytes("3"), bytes("23333"));
    storage->del(bytes("1"));

    auto buildSst = [&](const std::filesystem::path& path, uint32_t id,
                        std::initializer_list<Row> entries,
                        const std::shared_ptr<BlockCache>& cache) {
        SSTBuilder builder(4096);
        for (const auto& [k, v] : entries) {
            CHECK(builder.add(k, v));
        }
        return std::make_shared<const SSTable>(builder.build(path.string(), id, cache));
    };

    auto sst1 =
        buildSst(sstFile1.path, 10,
                 {row("0", "2333333"), row("00", "2333333"), row("10", "test"), row("4", "23")},
                 storage->blockCache());
    auto sst2 = buildSst(sstFile2.path, 11, {row("4", "")}, storage->blockCache());
    storage->addL0Sstable(sst1);
    storage->addL0Sstable(sst2);

    auto expectGet = [&](std::string_view key, std::string_view expectedValue) {
        const auto found = storage->get(bytes(key));
        CHECK(found.has_value());
        CHECK(*found == bytes(expectedValue));
    };

    expectGet("0", "2333333");
    expectGet("00", "2333");
    CHECK(!storage->get(bytes("1")).has_value());
    expectGet("2", "2333");
    expectGet("3", "23333");
    expectGet("10", "test");
    CHECK(!storage->get(bytes("4")).has_value());
    CHECK(!storage->get(bytes("--")).has_value());
    CHECK(!storage->get(bytes("01")).has_value());
    CHECK(!storage->get(bytes("555")).has_value());
    CHECK(!storage->get({}).has_value());

    const std::size_t hitsBefore = storage->blockCache()->hitCount();
    expectGet("10", "test");
    CHECK(storage->blockCache()->hitCount() > hitsBefore);

    storage->del(bytes("0"));
    CHECK(!storage->get(bytes("0")).has_value());
    storage->put(bytes("4"), bytes("revived"));
    expectGet("4", "revived");

    auto scStorage = LsmStorageInner::open(root / "day5-task3-short-circuit",
                                           LsmStorageOptions::defaultForWeek1Test());
    auto oldTable = buildSst(shortCircuitOld.path, 1, {row("a", "old"), row("b", "old")},
                             scStorage->blockCache());
    auto newTable =
        buildSst(shortCircuitNew.path, 2, {row("a", "new"), row("b", "")}, scStorage->blockCache());
    scStorage->addL0Sstable(oldTable);
    scStorage->addL0Sstable(newTable);

    const std::size_t missesBefore = scStorage->blockCache()->missCount();
    const auto hitNew = scStorage->get(bytes("a"));
    CHECK(hitNew.has_value() && *hitNew == bytes("new"));
    CHECK(scStorage->blockCache()->missCount() == missesBefore + 1);
    CHECK(!scStorage->get(bytes("b")).has_value());
    CHECK(scStorage->blockCache()->missCount() == missesBefore + 1);
}

void testStorageGetMultiBlockAndConcurrent() {
    const auto root = std::filesystem::temp_directory_path();
    RemoveFile multiFile(root / "mini-lsm-day5-task3-multi.sst");
    RemoveFile concFile(root / "mini-lsm-day5-task3-conc.sst");

    auto storage =
        LsmStorageInner::open(root / "day5-task3-multi", LsmStorageOptions::defaultForWeek1Test());
    {
        SSTBuilder builder(32);
        CHECK(builder.add(bytes("k01"), bytes("val-01-padding-data")));
        CHECK(builder.add(bytes("k03"), bytes("val-03-padding-data")));
        CHECK(builder.add(bytes("k05"), bytes("val-05-padding-data")));
        CHECK(builder.add(bytes("k07"), bytes("")));
        CHECK(builder.add(bytes("k09"), bytes("val-09-padding-data")));
        auto sst = std::make_shared<const SSTable>(
            builder.build(multiFile.path.string(), storage->nextSstId(), storage->blockCache()));
        CHECK(sst->numOfBlocks() >= 3);
        storage->addL0Sstable(sst);
    }

    CHECK(storage->get(bytes("k01")) == bytes("val-01-padding-data"));
    CHECK(storage->get(bytes("k03")) == bytes("val-03-padding-data"));
    CHECK(storage->get(bytes("k05")) == bytes("val-05-padding-data"));
    CHECK(!storage->get(bytes("k07")).has_value());
    CHECK(storage->get(bytes("k09")) == bytes("val-09-padding-data"));
    CHECK(!storage->get(bytes("k00")).has_value());
    CHECK(!storage->get(bytes("k02")).has_value());
    CHECK(!storage->get(bytes("k04")).has_value());
    CHECK(!storage->get(bytes("k06")).has_value());
    CHECK(!storage->get(bytes("k08")).has_value());
    CHECK(!storage->get(bytes("k10")).has_value());

    std::atomic<bool> done{false};
    std::thread writer([&] {
        SSTBuilder builder(32);
        CHECK(builder.add(bytes("k03"), bytes("val-03-newer-sst")));
        CHECK(builder.add(bytes("k05"), bytes("")));
        auto newer = std::make_shared<const SSTable>(
            builder.build(concFile.path.string(), storage->nextSstId(), storage->blockCache()));
        storage->addL0Sstable(newer);
        for (int index = 0; index < 20; ++index) {
            storage->put(bytes("hot"), bytes("v" + std::to_string(index)));
            if (index == 10) {
                std::unique_lock lock(storage->globalLock());
                storage->forceFreezeMemtable(lock);
            }
        }
        done.store(true, std::memory_order_release);
    });

    std::vector<std::thread> readers;
    readers.reserve(3);
    for (int readerId = 0; readerId < 3; ++readerId) {
        readers.emplace_back([&] {
            while (!done.load(std::memory_order_acquire)) {
                CHECK(storage->get(bytes("k01")) == bytes("val-01-padding-data"));
                const auto v3 = storage->get(bytes("k03"));
                CHECK(v3 == bytes("val-03-padding-data") || v3 == bytes("val-03-newer-sst"));
                const auto v5 = storage->get(bytes("k05"));
                CHECK(!v5.has_value() || v5 == bytes("val-05-padding-data"));
                CHECK(!storage->get(bytes("k07")).has_value());
                CHECK(storage->get(bytes("k09")) == bytes("val-09-padding-data"));
                (void)storage->get(bytes("hot"));
            }
        });
    }

    writer.join();
    for (std::thread& reader : readers) {
        reader.join();
    }

    CHECK(storage->get(bytes("k03")) == bytes("val-03-newer-sst"));
    CHECK(!storage->get(bytes("k05")).has_value());
    CHECK(storage->get(bytes("hot")) == bytes("v19"));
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
    run("two merge priority", testTwoMergePriority);
    run("two merge interleaved", testTwoMergeInterleaved);
    run("two merge empty", testTwoMergeEmpty);
    run("two merge cross type memtable and sst", testTwoMergeCrossTypeMemtableAndSst);
    run("two merge move and errors", testTwoMergeMoveAndErrors);
    run("storage scan across memtable and l0", testStorageScanAcrossMemtableAndL0);
    run("storage scan end bound at seek position", testStorageScanEndBoundAtSeekPosition);
    run("storage scan snapshot isolation with l0", testStorageScanSnapshotIsolationWithL0);
    run("storage get across memtable and l0", testStorageGetAcrossMemtableAndL0);
    run("storage get multiblock and concurrent", testStorageGetMultiBlockAndConcurrent);
    return gFailed == 0 ? 0 : 1;
}
