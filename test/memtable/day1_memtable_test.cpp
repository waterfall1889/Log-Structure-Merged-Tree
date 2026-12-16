#include "lsmStorageEngine/lsmStorageInner.h"
#include "memTable/memTable.h"
#include "sst/sst.h"
#include "sst/sstBuilder.h"
#include "sst/sstIterator.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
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

std::vector<uint8_t> bytes(std::string_view text) {
    return std::vector<uint8_t>(text.begin(), text.end());
}

std::vector<uint8_t> keyOf(uint32_t value) {
    return {static_cast<uint8_t>(value >> 24), static_cast<uint8_t>(value >> 16),
            static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)};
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

template <typename Fn> void expectInvalid(Fn&& fn) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    } catch (const std::exception& ex) {
        throw std::runtime_error(std::string("unexpected exception: ") + ex.what());
    }
    throw std::runtime_error("expected invalid_argument");
}

void testMemTableBasic() {
    auto table = MemTable::create(3);
    CHECK(table->id() == 3);
    CHECK(table->isEmpty());
    CHECK(table->approximateSize() == 0);
    CHECK(!table->get(bytes("missing")).has_value());

    const std::vector<uint8_t> key{1, 2, 3};
    const std::vector<uint8_t> first{4, 5};
    const std::vector<uint8_t> second{6};
    table->put(key, first);
    CHECK(!table->isEmpty());
    CHECK(table->approximateSize() == key.size() + first.size());
    auto found = table->get(key);
    CHECK(found.has_value());
    CHECK(*found == first);

    table->put(key, second);
    CHECK(table->approximateSize() == key.size() + first.size() + key.size() + second.size());
    found = table->get(key);
    CHECK(found.has_value());
    CHECK(*found == second);

    const std::size_t sizeBefore = table->approximateSize();
    expectInvalid([&] { table->put({}, bytes("x")); });
    CHECK(table->approximateSize() == sizeBefore);

    table->put(bytes("tomb"), {});
    auto tomb = table->get(bytes("tomb"));
    CHECK(tomb.has_value());
    CHECK(tomb->empty());
}

void testFlush() {
    auto table = MemTable::create(7);
    table->put(bytes("a"), bytes("apple"));
    table->put(bytes("b"), {});
    table->put(bytes("c"), bytes("cat"));

    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "mini-lsm-day1-flush.sst";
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
    } guard(path);

    SSTBuilder builder(4096);
    table->flush(builder);
    {
        SSTable built = builder.build(path.string(), table->id());
        CHECK(built.sstId() == 7);
    }
    auto opened = std::make_shared<SSTable>(SSTable::open(path.string(), 7));
    CHECK(opened->sstId() == 7);
    auto iter = SSTableIterator::createAndSeekToFirst(opened);

    std::vector<std::pair<std::vector<uint8_t>, std::vector<uint8_t>>> rows;
    while (iter.isValid()) {
        rows.emplace_back(std::vector<uint8_t>(iter.key().begin(), iter.key().end()),
                          std::vector<uint8_t>(iter.value().begin(), iter.value().end()));
        iter.next();
    }
    CHECK(rows.size() == 3);
    CHECK(rows[0].first == bytes("a"));
    CHECK(rows[0].second == bytes("apple"));
    CHECK(rows[1].first == bytes("b"));
    CHECK(rows[1].second.empty());
    CHECK(rows[2].first == bytes("c"));
    CHECK(rows[2].second == bytes("cat"));
}

void testEngineBasic() {
    TempDir dir("day1-basic");
    auto storage = LsmStorageInner::open(dir.path, LsmStorageOptions::defaultForWeek1Test());
    expectInvalid([&] { storage->put({}, bytes("v")); });
    expectInvalid([&] { storage->put(bytes("k"), {}); });
    expectInvalid([&] { storage->del({}); });
    CHECK(!storage->get({}).has_value());

    storage->put(bytes("k"), bytes("v1"));
    auto found = storage->get(bytes("k"));
    CHECK(found.has_value());
    CHECK(*found == bytes("v1"));
    CHECK(!storage->get(bytes("missing")).has_value());

    storage->del(bytes("k"));
    CHECK(!storage->get(bytes("k")).has_value());
    storage->put(bytes("k"), bytes("v2"));
    found = storage->get(bytes("k"));
    CHECK(found.has_value());
    CHECK(*found == bytes("v2"));
}

void testCrossTableTombstone() {
    TempDir dir("day1-tombstone");
    auto storage = LsmStorageInner::open(dir.path, LsmStorageOptions::defaultForWeek1Test());
    storage->put(bytes("k"), bytes("v1"));
    {
        std::unique_lock lock(storage->globalLock());
        storage->forceFreezeMemtable(lock);
    }
    storage->del(bytes("k"));
    CHECK(!storage->get(bytes("k")).has_value());
    storage->put(bytes("k"), bytes("v2"));
    auto found = storage->get(bytes("k"));
    CHECK(found.has_value());
    CHECK(*found == bytes("v2"));
}

void testManualFreeze() {
    TempDir dir("day1-manual");
    auto storage = LsmStorageInner::open(dir.path, LsmStorageOptions::defaultForWeek1Test());
    {
        std::mutex other;
        std::unique_lock wrong(other);
        expectInvalid([&] { storage->forceFreezeMemtable(wrong); });
    }
    {
        std::unique_lock unlocked(storage->globalLock(), std::defer_lock);
        expectInvalid([&] { storage->forceFreezeMemtable(unlocked); });
    }

    storage->put(bytes("old"), bytes("1"));
    storage->put(bytes("mid"), bytes("1"));
    {
        std::unique_lock lock(storage->globalLock());
        storage->forceFreezeMemtable(lock);
    }
    auto snapshot = storage->stateSnapshot();
    CHECK(snapshot->memtable->id() == 1);
    CHECK(snapshot->imm_memtables.size() == 1);
    CHECK(snapshot->imm_memtables[0]->id() == 0);
    CHECK(snapshot->l0_sstables.empty());
    CHECK(snapshot->levels.empty());
    CHECK(snapshot->sstables.empty());

    storage->put(bytes("mid"), bytes("2"));
    storage->put(bytes("new"), bytes("3"));
    {
        std::unique_lock lock(storage->globalLock());
        storage->forceFreezeMemtable(lock);
    }
    snapshot = storage->stateSnapshot();
    CHECK(snapshot->memtable->id() == 2);
    CHECK(snapshot->imm_memtables.size() == 2);
    CHECK(snapshot->imm_memtables[0]->id() == 1);
    CHECK(snapshot->imm_memtables[1]->id() == 0);

    CHECK(*storage->get(bytes("old")) == bytes("1"));
    CHECK(*storage->get(bytes("mid")) == bytes("2"));
    CHECK(*storage->get(bytes("new")) == bytes("3"));
}

void testAutoFreeze() {
    TempDir dir("day1-auto");
    LsmStorageOptions options = LsmStorageOptions::defaultForWeek1Test();
    options.target_sst_size = 1024;
    auto storage = LsmStorageInner::open(dir.path, options);
    const std::vector<uint8_t> value(124, static_cast<uint8_t>('x'));
    for (uint32_t index = 1; index <= 24; ++index) {
        storage->put(keyOf(index), value);
    }
    auto snapshot = storage->stateSnapshot();
    CHECK(snapshot->memtable->id() == 3);
    CHECK(snapshot->memtable->approximateSize() == 0);
    CHECK(snapshot->imm_memtables.size() == 3);
    CHECK(snapshot->imm_memtables[0]->id() == 2);
    CHECK(snapshot->imm_memtables[1]->id() == 1);
    CHECK(snapshot->imm_memtables[2]->id() == 0);
    CHECK(snapshot->imm_memtables[0]->approximateSize() == 1024);
    CHECK(snapshot->imm_memtables[1]->approximateSize() == 1024);
    CHECK(snapshot->imm_memtables[2]->approximateSize() == 1024);
    for (uint32_t index = 1; index <= 24; ++index) {
        auto found = storage->get(keyOf(index));
        CHECK(found.has_value());
        CHECK(*found == value);
    }
}

void testConcurrent() {
    TempDir dir("day1-concurrent");
    LsmStorageOptions options = LsmStorageOptions::defaultForWeek1Test();
    options.target_sst_size = 64;
    auto storage = LsmStorageInner::open(dir.path, options);
    constexpr int kWriters = 4;
    constexpr int kReaders = 4;
    constexpr int kOps = 20;
    std::atomic<bool> go{false};
    std::atomic<int> errors{0};
    std::vector<std::thread> threads;
    threads.reserve(static_cast<std::size_t>(kWriters + kReaders));

    for (int writer = 0; writer < kWriters; ++writer) {
        threads.emplace_back([&, writer] {
            while (!go.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            try {
                for (int op = 0; op < kOps; ++op) {
                    const auto key = keyOf(static_cast<uint32_t>(writer * kOps + op + 1));
                    const std::vector<uint8_t> value{static_cast<uint8_t>(writer),
                                                     static_cast<uint8_t>(op)};
                    storage->put(key, value);
                    if (op % 4 == 0) {
                        storage->del(key);
                        storage->put(key, value);
                    }
                }
            } catch (const std::exception&) {
                errors.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    for (int reader = 0; reader < kReaders; ++reader) {
        threads.emplace_back([&, reader] {
            while (!go.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            try {
                for (int op = 0; op < kOps * 2; ++op) {
                    const auto key =
                        keyOf(static_cast<uint32_t>((reader + op) % (kWriters * kOps) + 1));
                    (void)storage->get(key);
                    (void)storage->get(bytes("missing"));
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
    for (int writer = 0; writer < kWriters; ++writer) {
        for (int op = 0; op < kOps; ++op) {
            const auto key = keyOf(static_cast<uint32_t>(writer * kOps + op + 1));
            const std::vector<uint8_t> value{static_cast<uint8_t>(writer),
                                             static_cast<uint8_t>(op)};
            auto found = storage->get(key);
            CHECK(found.has_value());
            CHECK(*found == value);
        }
    }
    auto snapshot = storage->stateSnapshot();
    CHECK(!snapshot->imm_memtables.empty());
    uint32_t previous = snapshot->memtable->id();
    for (const auto& table : snapshot->imm_memtables) {
        CHECK(table->id() < previous);
        previous = table->id();
    }
}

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

void testAddL0Sstable() {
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

    TempDir dir("prep-l0");
    auto storage = LsmStorageInner::open(dir.path, LsmStorageOptions::defaultForWeek1Test());
    const auto before = storage->stateSnapshot();
    expectThrow<std::invalid_argument>([&] { storage->addL0Sstable(nullptr); });
    CHECK(storage->stateSnapshot().get() == before.get());
    CHECK(before->l0_sstables.empty());

    const auto root = std::filesystem::temp_directory_path();
    RemoveFile firstFile(root / "mini-lsm-prep-l0-1.sst");
    RemoveFile secondFile(root / "mini-lsm-prep-l0-2.sst");
    RemoveFile thirdFile(root / "mini-lsm-prep-l0-3.sst");
    RemoveFile duplicateFile(root / "mini-lsm-prep-l0-dup.sst");
    auto cache = storage->blockCache();

    auto build = [&](const std::filesystem::path& path, uint32_t id, std::string_view key) {
        SSTBuilder builder(4096);
        CHECK(builder.add(bytes(key), bytes("value")));
        return std::make_shared<const SSTable>(builder.build(path.string(), id, cache));
    };

    const uint32_t firstId = storage->nextSstId();
    const uint32_t secondId = storage->nextSstId();
    const uint32_t thirdId = storage->nextSstId();
    storage->addL0Sstable(build(firstFile.path, firstId, "a"));
    storage->addL0Sstable(build(secondFile.path, secondId, "b"));
    storage->addL0Sstable(build(thirdFile.path, thirdId, "c"));

    const auto mounted = storage->stateSnapshot();
    CHECK(before->l0_sstables.empty());
    CHECK(before->sstables.empty());
    CHECK(before.get() != mounted.get());
    CHECK(mounted->l0_sstables.size() == 3);
    CHECK(mounted->l0_sstables[0] == thirdId);
    CHECK(mounted->l0_sstables[1] == secondId);
    CHECK(mounted->l0_sstables[2] == firstId);
    CHECK(mounted->sstables.at(firstId)->sstId() == firstId);
    CHECK(mounted->sstables.at(secondId)->sstId() == secondId);
    CHECK(mounted->sstables.at(thirdId)->sstId() == thirdId);
    CHECK(std::vector<uint8_t>(mounted->sstables.at(firstId)->firstKey().begin(),
                               mounted->sstables.at(firstId)->firstKey().end()) == bytes("a"));

    const auto l0BeforeDuplicate = mounted->l0_sstables;
    expectThrow<std::invalid_argument>(
        [&] { storage->addL0Sstable(build(duplicateFile.path, secondId, "z")); });
    const auto afterDuplicate = storage->stateSnapshot();
    CHECK(afterDuplicate.get() == mounted.get());
    CHECK(afterDuplicate->l0_sstables == l0BeforeDuplicate);
    CHECK(afterDuplicate->sstables.size() == 3);

    TempDir busyDir("prep-l0-busy");
    LsmStorageOptions options = LsmStorageOptions::defaultForWeek1Test();
    options.target_sst_size = 1;
    auto busy = LsmStorageInner::open(busyDir.path, options);
    struct RemoveList {
        std::mutex mutex;
        std::vector<std::filesystem::path> paths;
        ~RemoveList() {
            for (const std::filesystem::path& path : paths) {
                std::error_code error;
                std::filesystem::remove(path, error);
            }
        }
    } files;
    std::atomic<int> errors{0};
    std::atomic<bool> go{false};
    std::vector<std::thread> threads;
    for (int writer = 0; writer < 2; ++writer) {
        threads.emplace_back([&, writer] {
            while (!go.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            try {
                for (int step = 0; step < 3; ++step) {
                    const auto path = root / ("mini-lsm-prep-l0-busy-" + std::to_string(writer) +
                                              "-" + std::to_string(step) + ".sst");
                    {
                        std::lock_guard lock(files.mutex);
                        files.paths.push_back(path);
                    }
                    const uint32_t id = busy->nextSstId();
                    SSTBuilder builder(4096);
                    const auto key = keyOf(static_cast<uint32_t>(writer * 10 + step + 1));
                    if (!builder.add(key, bytes("v"))) {
                        errors.fetch_add(1, std::memory_order_relaxed);
                        return;
                    }
                    busy->addL0Sstable(std::make_shared<const SSTable>(
                        builder.build(path.string(), id, busy->blockCache())));
                    (void)busy->stateSnapshot();
                }
            } catch (const std::exception&) {
                errors.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    for (int writer = 0; writer < 2; ++writer) {
        threads.emplace_back([&, writer] {
            while (!go.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            try {
                for (int step = 0; step < 8; ++step) {
                    const auto key = keyOf(static_cast<uint32_t>(1000 + writer * 20 + step));
                    busy->put(key, bytes("p"));
                    (void)busy->get(key);
                    (void)busy->stateSnapshot();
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
    const auto busyState = busy->stateSnapshot();
    CHECK(busyState->l0_sstables.size() == 6);
    CHECK(busyState->sstables.size() == 6);
    for (uint32_t id : busyState->l0_sstables) {
        CHECK(busyState->sstables.contains(id));
        CHECK(busyState->sstables.at(id)->sstId() == id);
    }
    CHECK(!busyState->imm_memtables.empty());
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
    run("memtable basic", testMemTableBasic);
    run("flush", testFlush);
    run("engine basic", testEngineBasic);
    run("cross-table tombstone", testCrossTableTombstone);
    run("manual freeze", testManualFreeze);
    run("auto freeze", testAutoFreeze);
    run("concurrent", testConcurrent);
    run("l0 mount", testAddL0Sstable);
    return gFailed == 0 ? 0 : 1;
}
