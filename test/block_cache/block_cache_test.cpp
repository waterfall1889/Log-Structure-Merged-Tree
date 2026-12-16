#include "block/blockIterator.h"
#include "lsmStorageEngine/lsmStorageInner.h"
#include "sst/blockCache.h"
#include "sst/sst.h"
#include "sst/sstBuilder.h"
#include "sst/sstIterator.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <future>
#include <iostream>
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

void check(bool condition, const char* expression, int line) {
    if (!condition) {
        throw std::runtime_error(std::string(expression) + " failed at line " +
                                 std::to_string(line));
    }
}

#define CHECK(condition) check(static_cast<bool>(condition), #condition, __LINE__)

struct TempFile {
    std::filesystem::path path;
    explicit TempFile(std::filesystem::path file) : path(std::move(file)) {}
    TempFile(const TempFile&) = delete;
    TempFile& operator=(const TempFile&) = delete;
    TempFile(TempFile&&) = delete;
    TempFile& operator=(TempFile&&) = delete;
    ~TempFile() {
        std::error_code error;
        std::filesystem::remove(path, error);
    }
};

std::shared_ptr<const Block> emptyBlock() {
    return std::make_shared<const Block>();
}

std::vector<uint8_t> firstKey(const Block& block) {
    BlockIterator iter(&block);
    CHECK(iter.isValid());
    return std::vector<uint8_t>(iter.key().begin(), iter.key().end());
}

using Rows = std::vector<std::pair<std::vector<uint8_t>, std::vector<uint8_t>>>;

Rows scanTable(const std::shared_ptr<const SSTable>& table) {
    auto iter = SSTableIterator::createAndSeekToFirst(table);
    Rows rows;
    while (iter.isValid()) {
        rows.emplace_back(std::vector<uint8_t>(iter.key().begin(), iter.key().end()),
                          std::vector<uint8_t>(iter.value().begin(), iter.value().end()));
        iter.next();
    }
    return rows;
}

std::shared_ptr<SSTable> buildTable(const std::filesystem::path& path, uint32_t id,
                                    const std::shared_ptr<BlockCache>& cache,
                                    const std::vector<std::pair<std::string, std::string>>& rows) {
    SSTBuilder builder(1);
    for (const auto& row : rows) {
        CHECK(builder.add(bytes(row.first), bytes(row.second)));
    }
    return std::make_shared<SSTable>(builder.build(path.string(), id, cache));
}

void testLruHitMissAndEvict() {
    BlockCache cache(2);
    const auto first = emptyBlock();
    const auto second = emptyBlock();
    const auto third = emptyBlock();
    const auto replacement = emptyBlock();

    CHECK(!cache.get(1, 0));
    CHECK(cache.missCount() == 1);
    CHECK(cache.hitCount() == 0);
    CHECK(cache.capacity() == 2);
    CHECK(cache.size() == 0);

    cache.put(1, 0, first);
    cache.put(1, 1, second);
    CHECK(cache.size() == 2);
    CHECK(cache.get(1, 0).get() == first.get());
    CHECK(cache.hitCount() == 1);
    CHECK(cache.missCount() == 1);

    cache.put(1, 2, third);
    CHECK(cache.size() == 2);
    CHECK(!cache.get(1, 1));
    CHECK(cache.get(1, 0).get() == first.get());
    CHECK(cache.get(1, 2).get() == third.get());

    cache.put(1, 0, replacement);
    CHECK(cache.size() == 2);
    CHECK(cache.get(1, 0).get() == replacement.get());

    cache.put(3, 0, nullptr);
    CHECK(cache.size() == 2);
    cache.clear();
    CHECK(cache.size() == 0);
    CHECK(!cache.get(1, 0));
}

void testCapacityZero() {
    BlockCache cache(0);
    const auto block = emptyBlock();
    cache.put(1, 0, block);
    CHECK(cache.size() == 0);
    CHECK(!cache.get(1, 0));

    int loads = 0;
    auto first = cache.getOrInsert(1, 0, [&]() {
        ++loads;
        return block;
    });
    auto second = cache.getOrInsert(1, 0, [&]() {
        ++loads;
        return block;
    });
    CHECK(first.get() == block.get());
    CHECK(second.get() == block.get());
    CHECK(loads == 2);
    CHECK(cache.size() == 0);
    CHECK(cache.hitCount() == 0);
    CHECK(cache.missCount() == 3);
    CHECK(!cache.get(1, 0));
}

void testLoaderExceptionAndNull() {
    BlockCache cache(2);
    bool threw = false;
    try {
        (void)cache.getOrInsert(1, 0, []() -> std::shared_ptr<const Block> {
            throw std::runtime_error("load failed");
        });
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
    CHECK(cache.size() == 0);

    const auto block = emptyBlock();
    auto stored = cache.getOrInsert(1, 0, [&]() { return block; });
    CHECK(stored.get() == block.get());
    CHECK(cache.size() == 1);
    CHECK(cache.get(1, 0).get() == block.get());

    auto empty = cache.getOrInsert(2, 0, []() -> std::shared_ptr<const Block> { return nullptr; });
    CHECK(!empty);
    CHECK(cache.size() == 1);
    CHECK(!cache.get(2, 0));
    CHECK(cache.get(1, 0).get() == block.get());
}

void testLoaderDoesNotHoldLock() {
    BlockCache cache(4);
    const auto planted = emptyBlock();
    cache.put(9, 0, planted);

    std::promise<void> entered;
    std::promise<void> release;
    auto enteredFuture = entered.get_future();
    auto releaseFuture = release.get_future();

    std::thread worker([&] {
        (void)cache.getOrInsert(1, 0, [&]() -> std::shared_ptr<const Block> {
            entered.set_value();
            releaseFuture.wait();
            return emptyBlock();
        });
    });

    CHECK(enteredFuture.wait_for(std::chrono::seconds(2)) == std::future_status::ready);
    auto getter = std::async(std::launch::async, [&] { return cache.get(9, 0); });
    const auto status = getter.wait_for(std::chrono::seconds(2));
    release.set_value();
    worker.join();
    const auto hit = getter.get();
    CHECK(status == std::future_status::ready);
    CHECK(hit.get() == planted.get());
}

void testDoubleCheckKeepsWinner() {
    BlockCache cache(4);
    std::atomic<int> entered{0};
    auto load = [&]() -> std::shared_ptr<const Block> {
        entered.fetch_add(1, std::memory_order_acq_rel);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (entered.load(std::memory_order_acquire) < 2) {
            if (std::chrono::steady_clock::now() > deadline) {
                break;
            }
            std::this_thread::yield();
        }
        return emptyBlock();
    };

    std::shared_ptr<const Block> left;
    std::shared_ptr<const Block> right;
    std::thread first([&] { left = cache.getOrInsert(4, 1, load); });
    std::thread second([&] { right = cache.getOrInsert(4, 1, load); });
    first.join();
    second.join();

    CHECK(entered.load() == 2);
    CHECK(left);
    CHECK(right);
    CHECK(left.get() == right.get());
    CHECK(cache.size() == 1);
    CHECK(cache.get(4, 1).get() == left.get());
}

void testSameTableSharesBlock() {
    TempFile file(std::filesystem::temp_directory_path() / "mini-lsm-day4-same.sst");
    auto cache = std::make_shared<BlockCache>(8);
    auto table = buildTable(file.path, 1, cache, {{"a", "va"}, {"b", "vb"}});
    CHECK(table->numOfBlocks() == 2);

    auto first = table->readBlockCached(0);
    auto second = table->readBlockCached(0);
    CHECK(first.get() == second.get());
    CHECK(cache->missCount() == 1);
    CHECK(cache->hitCount() == 1);
    CHECK(firstKey(*first) == bytes("a"));
}

void testIteratorSecondPassHits() {
    TempFile file(std::filesystem::temp_directory_path() / "mini-lsm-day4-scan.sst");
    auto cache = std::make_shared<BlockCache>(8);
    const std::vector<std::pair<std::string, std::string>> input = {
        {"a", "va"}, {"b", "vb"}, {"c", "vc"}, {"d", "vd"}};
    auto table = buildTable(file.path, 3, cache, input);
    CHECK(table->numOfBlocks() == input.size());

    const Rows firstPass = scanTable(table);
    CHECK(firstPass.size() == input.size());
    for (std::size_t index = 0; index < input.size(); ++index) {
        CHECK(firstPass[index].first == bytes(input[index].first));
        CHECK(firstPass[index].second == bytes(input[index].second));
    }
    CHECK(cache->missCount() == table->numOfBlocks());
    CHECK(cache->hitCount() == 0);

    const Rows secondPass = scanTable(table);
    CHECK(secondPass == firstPass);
    CHECK(cache->missCount() == table->numOfBlocks());
    CHECK(cache->hitCount() == table->numOfBlocks());
}

void testCrossTableIsolation() {
    TempFile leftFile(std::filesystem::temp_directory_path() / "mini-lsm-day4-left.sst");
    TempFile rightFile(std::filesystem::temp_directory_path() / "mini-lsm-day4-right.sst");
    auto cache = std::make_shared<BlockCache>(8);
    auto left = buildTable(leftFile.path, 1, cache, {{"a", "left"}});
    auto right = buildTable(rightFile.path, 2, cache, {{"m", "right"}});

    auto leftBlock = left->readBlockCached(0);
    auto rightBlock = right->readBlockCached(0);
    CHECK(leftBlock.get() != rightBlock.get());
    CHECK(firstKey(*leftBlock) == bytes("a"));
    CHECK(firstKey(*rightBlock) == bytes("m"));
    CHECK(cache->missCount() == 2);
    CHECK(cache->size() == 2);
}

void testNullCacheAndOutOfRange() {
    TempFile file(std::filesystem::temp_directory_path() / "mini-lsm-day4-direct.sst");
    auto table = buildTable(file.path, 5, nullptr, {{"a", "va"}, {"b", "vb"}});
    auto direct = table->readBlockCached(0);
    auto again = table->readBlockCached(0);
    CHECK(direct);
    CHECK(again);
    CHECK(firstKey(*direct) == bytes("a"));
    CHECK(firstKey(*again) == bytes("a"));

    TempFile cachedFile(std::filesystem::temp_directory_path() / "mini-lsm-day4-oob.sst");
    auto cache = std::make_shared<BlockCache>(4);
    auto cached = buildTable(cachedFile.path, 6, cache, {{"a", "va"}});
    auto kept = cached->readBlockCached(0);
    const std::size_t sizeBefore = cache->size();
    bool threw = false;
    try {
        (void)cached->readBlockCached(999);
    } catch (const std::out_of_range&) {
        threw = true;
    }
    CHECK(threw);
    CHECK(cache->size() == sizeBefore);
    CHECK(cache->get(6, 0).get() == kept.get());
    CHECK(!cache->get(6, 999));
}

void testEngineOwnsCache() {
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
    TempDir defaultDir("block-cache-default");
    auto defaults =
        LsmStorageInner::open(defaultDir.path, LsmStorageOptions::defaultForWeek1Test());
    CHECK(defaults->blockCache());
    CHECK(defaults->blockCache()->capacity() == 1024);

    TempDir customDir("block-cache-custom");
    LsmStorageOptions options = LsmStorageOptions::defaultForWeek1Test();
    options.block_cache_capacity = 8;
    auto custom = LsmStorageInner::open(customDir.path, options);
    CHECK(custom->blockCache());
    CHECK(custom->blockCache()->capacity() == 8);
    CHECK(custom->blockCache()->size() == 0);
}

void testConcurrentStress() {
    TempFile leftFile(std::filesystem::temp_directory_path() / "mini-lsm-day4-stress-left.sst");
    TempFile rightFile(std::filesystem::temp_directory_path() / "mini-lsm-day4-stress-right.sst");
    auto cache = std::make_shared<BlockCache>(2);
    auto left =
        buildTable(leftFile.path, 1, cache, {{"a", "va"}, {"b", "vb"}, {"c", "vc"}, {"d", "vd"}});
    auto right =
        buildTable(rightFile.path, 2, cache, {{"m", "vm"}, {"n", "vn"}, {"o", "vo"}, {"p", "vp"}});
    const Rows leftRows = scanTable(left);
    const Rows rightRows = scanTable(right);
    cache->clear();

    struct Work {
        std::shared_ptr<SSTable> table;
        Rows rows;
    };
    const Work works[] = {{left, leftRows}, {right, rightRows}};

    std::atomic<int> errors{0};
    std::atomic<bool> go{false};
    std::vector<std::thread> threads;
    for (int threadId = 0; threadId < 4; ++threadId) {
        threads.emplace_back([&, threadId] {
            while (!go.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            try {
                for (int round = 0; round < 40; ++round) {
                    const Work& work = works[(threadId + round) % 2];
                    auto iter = SSTableIterator::createAndSeekToFirst(work.table);
                    std::size_t index = 0;
                    while (iter.isValid()) {
                        const std::vector<uint8_t> key(iter.key().begin(), iter.key().end());
                        const std::vector<uint8_t> value(iter.value().begin(), iter.value().end());
                        if (index >= work.rows.size() || key != work.rows[index].first ||
                            value != work.rows[index].second) {
                            errors.fetch_add(1, std::memory_order_relaxed);
                            return;
                        }
                        ++index;
                        iter.next();
                    }
                    if (index != work.rows.size()) {
                        errors.fetch_add(1, std::memory_order_relaxed);
                        return;
                    }
                    const auto block =
                        work.table->readBlockCached(static_cast<uint32_t>(round % 4));
                    if (!block ||
                        firstKey(*block) != work.rows[static_cast<std::size_t>(round % 4)].first) {
                        errors.fetch_add(1, std::memory_order_relaxed);
                        return;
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
    CHECK(cache->size() <= cache->capacity());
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
    run("block cache lru", testLruHitMissAndEvict);
    run("block cache capacity zero", testCapacityZero);
    run("block cache loader failure", testLoaderExceptionAndNull);
    run("block cache loader lock", testLoaderDoesNotHoldLock);
    run("block cache double check", testDoubleCheckKeepsWinner);
    run("block cache same table", testSameTableSharesBlock);
    run("block cache iterator hits", testIteratorSecondPassHits);
    run("block cache cross table", testCrossTableIsolation);
    run("block cache direct and oob", testNullCacheAndOutOfRange);
    run("block cache engine", testEngineOwnsCache);
    run("block cache stress", testConcurrentStress);
    return gFailed == 0 ? 0 : 1;
}
