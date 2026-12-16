#include "lsmStorageEngine/lsmStorageInner.h"
#include "lsmStorageEngine/miniLsm.h"
#include "sst/sst.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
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

template <typename Exception, typename Fn> void expectThrow(Fn&& fn) {
    try {
        fn();
    } catch (const Exception&) {
        return;
    } catch (const std::exception& ex) {
        throw std::runtime_error(std::string("unexpected exception: ") + ex.what());
    }
    throw std::runtime_error("expected exception was not thrown");
}

template <typename Iter> std::vector<Row> collect(Iter iter) {
    std::vector<Row> rows;
    while (iter.isValid()) {
        rows.emplace_back(std::vector<uint8_t>(iter.key().begin(), iter.key().end()),
                          std::vector<uint8_t>(iter.value().begin(), iter.value().end()));
        iter.next();
    }
    return rows;
}

void freeze(LsmStorageInner& storage) {
    std::unique_lock lock(storage.globalLock());
    storage.forceFreezeMemtable(lock);
}

void sync(LsmStorageInner& storage) {
    freeze(storage);
    storage.forceFlushNextImmMemtable();
}

void testOpenDirAndEmptyFlush() {
    TempDir dir("day6-open-empty");
    const auto nested = dir.path / "nested" / "db";
    CHECK(!std::filesystem::exists(nested));

    expectThrow<std::invalid_argument>(
        [] { (void)LsmStorageInner::open({}, LsmStorageOptions::defaultForWeek1Test()); });

    auto storage = LsmStorageInner::open(nested, LsmStorageOptions::defaultForWeek1Test());
    CHECK(std::filesystem::exists(nested));
    CHECK(std::filesystem::is_directory(nested));

    storage->forceFlushNextImmMemtable();
    const auto snapshot = storage->stateSnapshot();
    CHECK(snapshot->imm_memtables.empty());
    CHECK(snapshot->l0_sstables.empty());
    CHECK(snapshot->sstables.empty());

    const auto regularFile = dir.path / "not-a-dir";
    {
        std::ofstream out(regularFile, std::ios::binary);
        out << "x";
    }
    expectThrow<std::runtime_error>([&] {
        (void)LsmStorageInner::open(regularFile, LsmStorageOptions::defaultForWeek1Test());
    });
}

void testFlushOrderAndStateTransition() {
    TempDir dir("day6-flush-order");
    auto storage = LsmStorageInner::open(dir.path, LsmStorageOptions::defaultForWeek1Test());

    CHECK(LsmStorageInner::pathOfSstStatic(dir.path, 0) == dir.path / "00000.sst");
    CHECK(storage->pathOfSst(7) == dir.path / "00007.sst");
    CHECK(storage->pathOfSst(123456) == dir.path / "123456.sst");

    storage->put(bytes("k0"), bytes("v0"));
    storage->put(bytes("shared"), bytes("from-0"));
    freeze(*storage);

    storage->put(bytes("k1"), bytes("v1"));
    storage->put(bytes("shared"), bytes("from-1"));
    freeze(*storage);

    storage->put(bytes("k2"), bytes("v2"));
    storage->put(bytes("shared"), bytes("from-2"));
    freeze(*storage);

    const auto beforeFlush = storage->stateSnapshot();
    CHECK(beforeFlush->memtable->id() == 3);
    CHECK(beforeFlush->imm_memtables.size() == 3);
    CHECK(beforeFlush->imm_memtables[0]->id() == 2);
    CHECK(beforeFlush->imm_memtables[1]->id() == 1);
    CHECK(beforeFlush->imm_memtables[2]->id() == 0);
    CHECK(beforeFlush->l0_sstables.empty());

    auto liveScan = storage->scan(Bound::unbounded(), Bound::unbounded());
    const std::vector<Row> expectedRows{
        row("k0", "v0"),
        row("k1", "v1"),
        row("k2", "v2"),
        row("shared", "from-2"),
    };

    storage->forceFlushNextImmMemtable();
    auto s1 = storage->stateSnapshot();
    CHECK(s1->memtable->id() == 3);
    CHECK(s1->imm_memtables.size() == 2);
    CHECK(s1->imm_memtables[0]->id() == 2);
    CHECK(s1->imm_memtables[1]->id() == 1);
    CHECK(s1->l0_sstables == (std::vector<uint32_t>{0}));
    CHECK(s1->sstables.size() == 1);
    CHECK(s1->sstables.contains(0));
    CHECK(std::filesystem::exists(storage->pathOfSst(0)));
    CHECK(collect(storage->scan(Bound::unbounded(), Bound::unbounded())) == expectedRows);

    storage->forceFlushNextImmMemtable();
    auto s2 = storage->stateSnapshot();
    CHECK(s2->imm_memtables.size() == 1);
    CHECK(s2->imm_memtables[0]->id() == 2);
    CHECK(s2->l0_sstables == (std::vector<uint32_t>{1, 0}));
    CHECK(s2->sstables.size() == 2);
    CHECK(std::filesystem::exists(storage->pathOfSst(1)));
    CHECK(collect(storage->scan(Bound::unbounded(), Bound::unbounded())) == expectedRows);

    storage->forceFlushNextImmMemtable();
    auto s3 = storage->stateSnapshot();
    CHECK(s3->imm_memtables.empty());
    CHECK(s3->l0_sstables == (std::vector<uint32_t>{2, 1, 0}));
    CHECK(s3->sstables.size() == 3);
    CHECK(std::filesystem::exists(storage->pathOfSst(2)));
    CHECK(collect(storage->scan(Bound::unbounded(), Bound::unbounded())) == expectedRows);
    CHECK(storage->get(bytes("k0")) == bytes("v0"));
    CHECK(storage->get(bytes("k1")) == bytes("v1"));
    CHECK(storage->get(bytes("k2")) == bytes("v2"));
    CHECK(storage->get(bytes("shared")) == bytes("from-2"));

    // Verify snapshot isolation: scan created before all flushes still sees the full dataset.
    CHECK(collect(std::move(liveScan)) == expectedRows);
    CHECK(beforeFlush->imm_memtables.size() == 3);
    CHECK(beforeFlush->l0_sstables.empty());

    // Verify SST file on disk can be independently reopened.
    auto reopened = SSTable::open(storage->pathOfSst(0).string(), 0, nullptr);
    CHECK(reopened.sstId() == 0);
    CHECK(reopened.numOfBlocks() >= 1);
}

void testTask1StorageScan() {
    TempDir dir("day6-task1-scan");
    auto storage = LsmStorageInner::open(dir.path, LsmStorageOptions::defaultForWeek1Test());

    storage->put(bytes("0"), bytes("2333333"));
    storage->put(bytes("00"), bytes("2333333"));
    storage->put(bytes("4"), bytes("23"));
    sync(*storage);

    storage->del(bytes("4"));
    sync(*storage);

    storage->put(bytes("1"), bytes("233"));
    storage->put(bytes("2"), bytes("2333"));
    freeze(*storage);

    storage->put(bytes("00"), bytes("2333"));
    freeze(*storage);

    storage->put(bytes("3"), bytes("23333"));
    storage->del(bytes("1"));

    {
        const auto snapshot = storage->stateSnapshot();
        CHECK(snapshot->l0_sstables.size() == 2);
        CHECK(snapshot->imm_memtables.size() == 2);
    }

    CHECK(collect(storage->scan(Bound::unbounded(), Bound::unbounded())) == (std::vector<Row>{
                                                                                row("0", "2333333"),
                                                                                row("00", "2333"),
                                                                                row("2", "2333"),
                                                                                row("3", "23333"),
                                                                            }));
    CHECK(collect(storage->scan(Bound::included(bytes("1")), Bound::included(bytes("2")))) ==
          (std::vector<Row>{row("2", "2333")}));
    CHECK(collect(storage->scan(Bound::excluded(bytes("1")), Bound::excluded(bytes("3")))) ==
          (std::vector<Row>{row("2", "2333")}));
}

void testTask1StorageGet() {
    TempDir dir("day6-task1-get");
    auto storage = LsmStorageInner::open(dir.path, LsmStorageOptions::defaultForWeek1Test());

    storage->put(bytes("0"), bytes("2333333"));
    storage->put(bytes("00"), bytes("2333333"));
    storage->put(bytes("4"), bytes("23"));
    sync(*storage);

    storage->del(bytes("4"));
    sync(*storage);

    storage->put(bytes("1"), bytes("233"));
    storage->put(bytes("2"), bytes("2333"));
    freeze(*storage);

    storage->put(bytes("00"), bytes("2333"));
    freeze(*storage);

    storage->put(bytes("3"), bytes("23333"));
    storage->del(bytes("1"));

    {
        const auto snapshot = storage->stateSnapshot();
        CHECK(snapshot->l0_sstables.size() == 2);
        CHECK(snapshot->imm_memtables.size() == 2);
    }

    CHECK(storage->get(bytes("0")) == bytes("2333333"));
    CHECK(storage->get(bytes("00")) == bytes("2333"));
    CHECK(!storage->get(bytes("1")).has_value());
    CHECK(storage->get(bytes("2")) == bytes("2333"));
    CHECK(storage->get(bytes("3")) == bytes("23333"));
    CHECK(!storage->get(bytes("4")).has_value());
    CHECK(!storage->get(bytes("--")).has_value());
    CHECK(!storage->get(bytes("555")).has_value());
}

void testFlushEmptyFrozenMemtable() {
    TempDir dir("day6-empty-frozen");
    auto storage = LsmStorageInner::open(dir.path, LsmStorageOptions::defaultForWeek1Test());

    freeze(*storage);
    storage->put(bytes("alive"), bytes("yes"));
    freeze(*storage);

    storage->forceFlushNextImmMemtable();
    auto s1 = storage->stateSnapshot();
    CHECK(s1->imm_memtables.size() == 1);
    CHECK(s1->imm_memtables[0]->id() == 1);
    CHECK(s1->l0_sstables.empty());
    CHECK(!std::filesystem::exists(storage->pathOfSst(0)));

    storage->forceFlushNextImmMemtable();
    auto s2 = storage->stateSnapshot();
    CHECK(s2->imm_memtables.empty());
    CHECK(s2->l0_sstables == (std::vector<uint32_t>{1}));
    CHECK(std::filesystem::exists(storage->pathOfSst(1)));
    CHECK(storage->get(bytes("alive")) == bytes("yes"));
}

void testConcurrentFlushFreezeAndReadWrite() {
    TempDir dir("day6-concurrent-flush");
    LsmStorageOptions options = LsmStorageOptions::defaultForWeek1Test();
    options.block_size = 64;
    options.target_sst_size = 128;
    auto storage = LsmStorageInner::open(dir.path, options);

    constexpr int kWriters = 2;
    constexpr int kKeysPerWriter = 30;
    std::atomic<bool> go{false};
    std::atomic<int> writersDone{0};
    std::atomic<int> errors{0};

    std::vector<std::thread> threads;
    for (int writer = 0; writer < kWriters; ++writer) {
        threads.emplace_back([&, writer] {
            while (!go.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            try {
                for (int idx = 0; idx < kKeysPerWriter; ++idx) {
                    const std::string key =
                        "w" + std::to_string(writer) + "-k" + std::to_string(idx);
                    const std::string val =
                        "v-" + std::to_string(writer) + "-" + std::to_string(idx);
                    storage->put(bytes(key), bytes(val));
                    if (idx % 5 == 0) {
                        storage->del(bytes(key));
                        storage->put(bytes(key), bytes(val + "-rev"));
                    }
                }
            } catch (const std::exception&) {
                errors.fetch_add(1, std::memory_order_relaxed);
            }
            writersDone.fetch_add(1, std::memory_order_release);
        });
    }

    for (int flusher = 0; flusher < 2; ++flusher) {
        threads.emplace_back([&] {
            while (!go.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            try {
                while (writersDone.load(std::memory_order_acquire) < kWriters) {
                    storage->forceFlushNextImmMemtable();
                    std::this_thread::yield();
                }
            } catch (const std::exception&) {
                errors.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }

    for (int reader = 0; reader < 2; ++reader) {
        threads.emplace_back([&, reader] {
            while (!go.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            try {
                while (writersDone.load(std::memory_order_acquire) < kWriters) {
                    const std::string key =
                        "w" + std::to_string(reader % kWriters) + "-k" + std::to_string(reader * 3);
                    (void)storage->get(bytes(key));
                    auto iter = storage->scan(Bound::unbounded(), Bound::unbounded());
                    std::size_t count = 0;
                    while (iter.isValid() && count < 10) {
                        iter.next();
                        ++count;
                    }
                }
            } catch (const std::exception&) {
                errors.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }

    go.store(true, std::memory_order_release);
    for (std::thread& thread : threads) {
        thread.join();
    }
    CHECK(errors.load() == 0);

    // Flush everything remaining to L0 and verify all keys.
    freeze(*storage);
    while (!storage->stateSnapshot()->imm_memtables.empty()) {
        storage->forceFlushNextImmMemtable();
    }

    const auto finalState = storage->stateSnapshot();
    CHECK(!finalState->l0_sstables.empty());
    CHECK(finalState->imm_memtables.empty());
    for (int writer = 0; writer < kWriters; ++writer) {
        for (int idx = 0; idx < kKeysPerWriter; ++idx) {
            const std::string key = "w" + std::to_string(writer) + "-k" + std::to_string(idx);
            std::string expected = "v-" + std::to_string(writer) + "-" + std::to_string(idx);
            if (idx % 5 == 0) {
                expected += "-rev";
            }
            const auto found = storage->get(bytes(key));
            CHECK(found.has_value());
            CHECK(*found == bytes(expected));
        }
    }
}

void testTriggerFlushThreshold() {
    TempDir dir("day6-trigger-flush");
    LsmStorageOptions options = LsmStorageOptions::defaultForWeek1Day6Test();
    CHECK(options.num_memtable_limit == 2);
    auto storage = LsmStorageInner::open(dir.path, options);

    storage->put(bytes("k0"), bytes("v0"));
    freeze(*storage);
    storage->triggerFlush();
    auto s1 = storage->stateSnapshot();
    CHECK(s1->imm_memtables.size() == 1);
    CHECK(s1->l0_sstables.empty());

    storage->put(bytes("k1"), bytes("v1"));
    freeze(*storage);
    storage->triggerFlush();
    auto s2 = storage->stateSnapshot();
    CHECK(s2->imm_memtables.size() == 1);
    CHECK(s2->imm_memtables[0]->id() == 1);
    CHECK(s2->l0_sstables == (std::vector<uint32_t>{0}));

    // Below threshold again: triggerFlush should be a no-op.
    storage->triggerFlush();
    auto s3 = storage->stateSnapshot();
    CHECK(s3->imm_memtables.size() == 1);
    CHECK(s3->l0_sstables == (std::vector<uint32_t>{0}));
    CHECK(storage->get(bytes("k0")) == bytes("v0"));
    CHECK(storage->get(bytes("k1")) == bytes("v1"));
}

void testTask2AutoFlush() {
    TempDir dir("day6-task2-auto-flush");
    auto storage = MiniLsm::open(dir.path, LsmStorageOptions::defaultForWeek1Day6Test());

    const std::vector<uint8_t> value(1024, static_cast<uint8_t>('1'));
    for (int i = 0; i < 6000; ++i) {
        storage->put(bytes(std::to_string(i)), value);
    }

    bool flushed = false;
    for (int attempt = 0; attempt < 120; ++attempt) {
        if (!storage->inner()->stateSnapshot()->l0_sstables.empty()) {
            flushed = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    CHECK(flushed);

    const auto snapshot = storage->inner()->stateSnapshot();
    CHECK(!snapshot->l0_sstables.empty());
    CHECK(storage->get(bytes("0")) == value);
    CHECK(storage->get(bytes("2999")) == value);
    CHECK(storage->get(bytes("5999")) == value);

    storage->close();
}

void testMiniLsmGracefulClose() {
    expectThrow<std::invalid_argument>([] {
        MiniLsm invalid(nullptr);
        (void)invalid;
    });

    TempDir dir1("day6-close-explicit");
    auto storage = MiniLsm::open(dir1.path, LsmStorageOptions::defaultForWeek1Day6Test());
    storage->put(bytes("a"), bytes("1"));
    CHECK(storage->get(bytes("a")) == bytes("1"));
    storage->del(bytes("a"));
    CHECK(!storage->get(bytes("a")).has_value());

    // Concurrent and repeated close calls must be safe and idempotent.
    std::thread closer([&] { storage->close(); });
    storage->close();
    closer.join();
    storage->close();

    // RAII destructor without explicit close() must cleanly stop and join the flush thread.
    TempDir dir2("day6-close-raii");
    {
        auto scoped = MiniLsm::open(dir2.path, LsmStorageOptions::defaultForWeek1Day6Test());
        scoped->put(bytes("k"), bytes("v"));
        CHECK(collect(scoped->scan(Bound::unbounded(), Bound::unbounded())) ==
              (std::vector<Row>{row("k", "v")}));
    }
}

std::vector<uint8_t> keyOfFiveDigits(int value) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%05d", value);
    return bytes(buf);
}

void testTask3SstFilter() {
    TempDir dir("day6-task3-sst-filter");
    auto storage = LsmStorageInner::open(dir.path, LsmStorageOptions::defaultForWeek1Test());

    for (int i = 1; i <= 10000; ++i) {
        if (i % 1000 == 0) {
            sync(*storage);
        }
        storage->put(keyOfFiveDigits(i), bytes("2333333"));
    }

    auto fullIter = storage->scan(Bound::unbounded(), Bound::unbounded());
    CHECK(fullIter.numActiveIterators() >= 10);
    const std::size_t maxNum = fullIter.numActiveIterators();

    auto afterLast = storage->scan(Bound::excluded(keyOfFiveDigits(10000)), Bound::unbounded());
    CHECK(afterLast.numActiveIterators() < maxNum);
    const std::size_t minNum = afterLast.numActiveIterators();
    CHECK(!afterLast.isValid());

    auto beforeFirstExcluded =
        storage->scan(Bound::unbounded(), Bound::excluded(keyOfFiveDigits(1)));
    CHECK(beforeFirstExcluded.numActiveIterators() == minNum);
    CHECK(!beforeFirstExcluded.isValid());

    auto beforeFirstIncluded =
        storage->scan(Bound::unbounded(), Bound::included(keyOfFiveDigits(0)));
    CHECK(beforeFirstIncluded.numActiveIterators() == minNum);
    CHECK(!beforeFirstIncluded.isValid());

    auto afterLastIncluded =
        storage->scan(Bound::included(keyOfFiveDigits(10001)), Bound::unbounded());
    CHECK(afterLastIncluded.numActiveIterators() == minNum);
    CHECK(!afterLastIncluded.isValid());

    auto midIter = storage->scan(Bound::included(keyOfFiveDigits(5000)),
                                 Bound::excluded(keyOfFiveDigits(6000)));
    CHECK(minNum <= midIter.numActiveIterators() && midIter.numActiveIterators() < maxNum);
    CHECK(midIter.numActiveIterators() == 1);
    const auto midRows = collect(std::move(midIter));
    CHECK(midRows.size() == 1000);
    CHECK(midRows.front().first == keyOfFiveDigits(5000));
    CHECK(midRows.back().first == keyOfFiveDigits(5999));
}

void testTask3GetFilterAndBoundaries() {
    TempDir dir("day6-task3-get-filter");
    auto storage = LsmStorageInner::open(dir.path, LsmStorageOptions::defaultForWeek1Test());

    storage->put(bytes("a0"), bytes("va0"));
    storage->put(bytes("a9"), bytes("va9"));
    sync(*storage);

    storage->put(bytes("m0"), bytes("vm0"));
    storage->put(bytes("m9"), bytes("vm9"));
    sync(*storage);

    storage->put(bytes("z0"), bytes("vz0"));
    storage->put(bytes("z9"), bytes("vz9"));
    sync(*storage);

    storage->blockCache()->clear();
    const std::size_t missesStart = storage->blockCache()->missCount();

    // Keys outside every SST range must skip all SSTs with zero block reads.
    CHECK(!storage->get(bytes("00")).has_value());
    CHECK(!storage->get(bytes("g5")).has_value());
    CHECK(!storage->get(bytes("zz")).has_value());
    CHECK(storage->blockCache()->missCount() == missesStart);

    // Key inside only the middle SST triggers exactly one block miss.
    CHECK(storage->get(bytes("m0")) == bytes("vm0"));
    CHECK(storage->blockCache()->missCount() == missesStart + 1);
    CHECK(storage->get(bytes("m9")) == bytes("vm9"));
    CHECK(!storage->get(bytes("m5")).has_value());
    CHECK(storage->blockCache()->missCount() == missesStart + 1);

    // Exact endpoint scan bounds and empty/inverted ranges.
    auto hitFirst = storage->scan(Bound::unbounded(), Bound::included(bytes("a0")));
    CHECK(hitFirst.numActiveIterators() == 1);
    CHECK(collect(std::move(hitFirst)) == (std::vector<Row>{row("a0", "va0")}));

    auto skipFirst = storage->scan(Bound::unbounded(), Bound::excluded(bytes("a0")));
    CHECK(skipFirst.numActiveIterators() == 0);
    CHECK(!skipFirst.isValid());

    auto hitLast = storage->scan(Bound::included(bytes("z9")), Bound::unbounded());
    CHECK(hitLast.numActiveIterators() == 1);
    CHECK(collect(std::move(hitLast)) == (std::vector<Row>{row("z9", "vz9")}));

    auto skipLast = storage->scan(Bound::excluded(bytes("z9")), Bound::unbounded());
    CHECK(skipLast.numActiveIterators() == 0);
    CHECK(!skipLast.isValid());

    auto inverted = storage->scan(Bound::included(bytes("z0")), Bound::included(bytes("a0")));
    CHECK(inverted.numActiveIterators() == 0);
    CHECK(!inverted.isValid());

    auto emptySame = storage->scan(Bound::included(bytes("m0")), Bound::excluded(bytes("m0")));
    CHECK(emptySame.numActiveIterators() == 0);
    CHECK(!emptySame.isValid());

    // Dynamic active iterator decay as non-overlapping SSTs finish during a full scan.
    auto decaying = storage->scan(Bound::unbounded(), Bound::unbounded());
    CHECK(decaying.numActiveIterators() == 3);
    decaying.next(); // a0 -> a9
    CHECK(decaying.numActiveIterators() == 3);
    decaying.next(); // a9 -> m0 (SST 0 exhausted)
    CHECK(decaying.numActiveIterators() == 2);
    decaying.next(); // m0 -> m9
    decaying.next(); // m9 -> z0 (SST 1 exhausted)
    CHECK(decaying.numActiveIterators() == 1);
    decaying.next(); // z0 -> z9
    decaying.next(); // exhausted
    CHECK(!decaying.isValid());
    CHECK(decaying.numActiveIterators() == 0);
}

void run(const char* name, void (*fn)()) {
    try {
        fn();
        std::cout << "PASS " << name << '\n';
    } catch (const std::exception& ex) {
        std::cerr << "FAIL " << name << ": " << ex.what() << '\n';
        ++gFailed;
    }
}

} // namespace

int main() {
    run("open dir and empty flush", testOpenDirAndEmptyFlush);
    run("flush order and state transition", testFlushOrderAndStateTransition);
    run("task1 storage scan", testTask1StorageScan);
    run("task1 storage get", testTask1StorageGet);
    run("flush empty frozen memtable", testFlushEmptyFrozenMemtable);
    run("concurrent flush freeze and read write", testConcurrentFlushFreezeAndReadWrite);
    run("trigger flush threshold", testTriggerFlushThreshold);
    run("task2 auto flush", testTask2AutoFlush);
    run("mini lsm graceful close", testMiniLsmGracefulClose);
    run("task3 sst filter", testTask3SstFilter);
    run("task3 get filter and boundaries", testTask3GetFilterAndBoundaries);
    return gFailed == 0 ? 0 : 1;
}
