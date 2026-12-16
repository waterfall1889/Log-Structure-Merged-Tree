#include "lsmStorageEngine/lsmStorageInner.h"
#include "sst/bloom.h"
#include "sst/sst.h"
#include "sst/sstBuilder.h"
#include "sst/sstIterator.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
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

std::vector<uint8_t> keyOf(std::size_t idx) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "key_%010zu", idx * 5);
    return bytes(buf);
}

std::vector<uint8_t> valueOf(std::size_t idx) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "value_%010zu", idx);
    return bytes(buf);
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

void writeBytes(const std::filesystem::path& path, const std::vector<uint8_t>& data) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error("failed to write test file");
    }
    out.write(reinterpret_cast<const char*>(data.data()),
              static_cast<std::streamsize>(data.size()));
    out.close();
}

void freezeAndFlush(LsmStorageInner& storage) {
    {
        std::unique_lock lock(storage.globalLock());
        storage.forceFreezeMemtable(lock);
    }
    storage.forceFlushNextImmMemtable();
}

void testTask1BloomFilter() {
    constexpr std::size_t kNumKeys = 100;
    std::vector<uint32_t> keyHashes;
    keyHashes.reserve(kNumKeys);
    for (std::size_t idx = 0; idx < kNumKeys; ++idx) {
        keyHashes.push_back(Bloom::hashKey(keyOf(idx)));
    }

    const std::size_t bitsPerKey = Bloom::bloomBitsPerKey(keyHashes.size(), 0.01);
    CHECK(bitsPerKey == 10);
    const Bloom bloom = Bloom::buildFromKeyHashes(keyHashes, bitsPerKey);
    CHECK(bloom.numProbes() < 30);
    CHECK(bloom.numProbes() == 6);

    // Zero false negatives for all inserted keys.
    for (std::size_t idx = 0; idx < kNumKeys; ++idx) {
        CHECK(bloom.mayContain(Bloom::hashKey(keyOf(idx))));
    }

    // Absent keys should mostly be rejected, with a small non-zero false positive rate around 1%.
    std::size_t falsePositives = 0;
    std::size_t totalAbsent = 0;
    for (std::size_t idx = kNumKeys; idx < kNumKeys * 10; ++idx) {
        if (bloom.mayContain(Bloom::hashKey(keyOf(idx)))) {
            ++falsePositives;
        }
        ++totalAbsent;
    }
    CHECK(falsePositives < totalAbsent);
    CHECK(falsePositives < 40);

    // Encode/decode round-trip.
    const std::vector<uint8_t> encoded = bloom.encode();
    const Bloom decoded = Bloom::decode(encoded);
    CHECK(decoded.numProbes() == bloom.numProbes());
    CHECK(decoded.filter() == bloom.filter());
    for (std::size_t idx = 0; idx < kNumKeys; ++idx) {
        CHECK(decoded.mayContain(Bloom::hashKey(keyOf(idx))));
    }

    // Invalid parameters and malformed encodings.
    expectThrow<std::invalid_argument>([] { (void)Bloom::bloomBitsPerKey(100, 0.0); });
    expectThrow<std::invalid_argument>([] { (void)Bloom::bloomBitsPerKey(100, 1.0); });
    expectThrow<std::invalid_argument>([] { (void)Bloom::bloomBitsPerKey(100, -0.5); });
    expectThrow<std::invalid_argument>([] { (void)Bloom::decode({}); });
    expectThrow<std::invalid_argument>([] {
        const std::vector<uint8_t> oneByte{6};
        (void)Bloom::decode(oneByte);
    });
    expectThrow<std::invalid_argument>([] {
        Bloom empty({}, 6);
        (void)empty;
    });

    // Future encoding guard: k > 30 conservatively returns true.
    Bloom futureFilter({0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, 31);
    CHECK(futureFilter.mayContain(Bloom::hashKey(bytes("anything"))));
}

void testTask2SstBloomDecode() {
    TempDir dir("day7-sst-bloom-decode");
    std::filesystem::create_directories(dir.path);
    const auto sstPath = dir.path / "1.sst";

    constexpr std::size_t kNumKeys = 100;
    SSTBuilder builder(128);
    for (std::size_t idx = 0; idx < kNumKeys; ++idx) {
        CHECK(builder.add(keyOf(idx), valueOf(idx)));
    }
    const SSTable sst1 = builder.build(sstPath.string(), 1);
    const SSTable sst2 = SSTable::open(sstPath.string(), 1);

    CHECK(sst1.bloom().numProbes() == sst2.bloom().numProbes());
    CHECK(sst1.bloom().filter() == sst2.bloom().filter());
    for (std::size_t idx = 0; idx < kNumKeys; ++idx) {
        CHECK(sst2.mayContain(keyOf(idx)));
    }

    // Reject truncated or invalid bloom offset SST files.
    const auto badShort = dir.path / "short.sst";
    writeBytes(badShort, {0, 0, 0, 0, 0, 0, 0});
    expectThrow<std::invalid_argument>([&] { (void)SSTable::open(badShort.string(), 2); });

    const auto badBloomOffset = dir.path / "bad_bloom_offset.sst";
    writeBytes(badBloomOffset, {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2});
    expectThrow<std::invalid_argument>([&] { (void)SSTable::open(badBloomOffset.string(), 3); });
}

void testTask2GetPathBloomSkipping() {
    TempDir dir("day7-get-bloom-skip");
    auto storage = LsmStorageInner::open(dir.path, LsmStorageOptions::defaultForWeek1Test());

    // Build 10 overlapping L0 SSTs: every SST spans ["key_00000", "key_99999"],
    // so keyWithin() passes for every interior probe key on all 10 SSTs.
    constexpr int kNumSsts = 10;
    constexpr int kKeysPerSst = 20;
    for (int sstIdx = 0; sstIdx < kNumSsts; ++sstIdx) {
        storage->put(bytes("key_00000"), bytes("edge-low-" + std::to_string(sstIdx)));
        for (int j = 0; j < kKeysPerSst; ++j) {
            char keyBuf[32];
            std::snprintf(keyBuf, sizeof(keyBuf), "key_%02d_%03d", sstIdx + 1, j * 2);
            storage->put(bytes(keyBuf),
                         bytes("val-" + std::to_string(sstIdx) + "-" + std::to_string(j)));
        }
        storage->put(bytes("key_99999"), bytes("edge-high-" + std::to_string(sstIdx)));
        freezeAndFlush(*storage);
    }

    CHECK(storage->stateSnapshot()->l0_sstables.size() == kNumSsts);

    // Every present key across all 10 SSTs must be found accurately.
    CHECK(storage->get(bytes("key_00000")) == bytes("edge-low-9"));
    CHECK(storage->get(bytes("key_99999")) == bytes("edge-high-9"));
    for (int sstIdx = 0; sstIdx < kNumSsts; ++sstIdx) {
        for (int j = 0; j < kKeysPerSst; ++j) {
            char keyBuf[32];
            std::snprintf(keyBuf, sizeof(keyBuf), "key_%02d_%03d", sstIdx + 1, j * 2);
            const auto found = storage->get(bytes(keyBuf));
            CHECK(found.has_value());
            CHECK(*found == bytes("val-" + std::to_string(sstIdx) + "-" + std::to_string(j)));
        }
    }

    // Probe 50 absent interior keys while clearing BlockCache before each probe.
    // Without Bloom filters, 50 * 10 = 500 block cache misses would occur.
    // With 1% FPR Bloom filters, expected misses is ~5.
    constexpr int kAbsentProbes = 50;
    std::size_t totalBlockReads = 0;
    for (int probe = 0; probe < kAbsentProbes; ++probe) {
        storage->blockCache()->clear();
        const std::size_t before = storage->blockCache()->missCount();
        char keyBuf[32];
        std::snprintf(keyBuf, sizeof(keyBuf), "key_55_absent_%04d", probe);
        CHECK(!storage->get(bytes(keyBuf)).has_value());
        totalBlockReads += storage->blockCache()->missCount() - before;
    }
    CHECK(totalBlockReads < 40);
}

void testTask2ConcurrentGetWithBloom() {
    TempDir dir("day7-concurrent-bloom");
    LsmStorageOptions options = LsmStorageOptions::defaultForWeek1Test();
    options.block_size = 64;
    options.target_sst_size = 256;
    auto storage = LsmStorageInner::open(dir.path, options);

    for (int i = 0; i < 40; ++i) {
        storage->put(keyOf(static_cast<std::size_t>(i)), valueOf(static_cast<std::size_t>(i)));
    }
    freezeAndFlush(*storage);

    std::atomic<bool> go{false};
    std::atomic<bool> done{false};
    std::atomic<int> errors{0};

    std::thread writer([&] {
        while (!go.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        try {
            for (int i = 40; i < 80; ++i) {
                storage->put(keyOf(static_cast<std::size_t>(i)),
                             valueOf(static_cast<std::size_t>(i)));
                if (i % 10 == 0) {
                    storage->forceFlushNextImmMemtable();
                }
            }
            freezeAndFlush(*storage);
        } catch (const std::exception&) {
            errors.fetch_add(1, std::memory_order_relaxed);
        }
        done.store(true, std::memory_order_release);
    });

    std::vector<std::thread> readers;
    for (int r = 0; r < 3; ++r) {
        readers.emplace_back([&, r] {
            while (!go.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            try {
                while (!done.load(std::memory_order_acquire)) {
                    const std::size_t presentIdx = static_cast<std::size_t>(r * 7 % 40);
                    const auto found = storage->get(keyOf(presentIdx));
                    if (!found.has_value() || *found != valueOf(presentIdx)) {
                        errors.fetch_add(1, std::memory_order_relaxed);
                        return;
                    }
                    if (storage->get(keyOf(999 + static_cast<std::size_t>(r))).has_value()) {
                        errors.fetch_add(1, std::memory_order_relaxed);
                        return;
                    }
                    std::this_thread::yield();
                }
            } catch (const std::exception&) {
                errors.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }

    go.store(true, std::memory_order_release);
    writer.join();
    for (std::thread& t : readers) {
        t.join();
    }
    CHECK(errors.load() == 0);
    for (std::size_t i = 0; i < 80; ++i) {
        CHECK(storage->get(keyOf(i)) == valueOf(i));
    }
}

void testTask3BlockKeyCompression() {
    TempDir dir("day7-task3-key-compression");
    std::filesystem::create_directories(dir.path);
    const auto sstPath = dir.path / "1.sst";

    constexpr std::size_t kNumKeys = 100;
    SSTBuilder builder(128);
    for (std::size_t idx = 0; idx < kNumKeys; ++idx) {
        CHECK(builder.add(keyOf(idx), valueOf(idx)));
    }
    auto sst = std::make_shared<const SSTable>(builder.build(sstPath.string(), 1));
    CHECK(sst->numOfBlocks() <= 25);

    // Reopen from disk and verify full scan reconstructs every original key and value.
    auto reopened = std::make_shared<const SSTable>(SSTable::open(sstPath.string(), 1));
    CHECK(reopened->numOfBlocks() == sst->numOfBlocks());
    auto iter = SSTableIterator::createAndSeekToFirst(reopened);
    for (std::size_t idx = 0; idx < kNumKeys; ++idx) {
        CHECK(iter.isValid());
        CHECK(std::vector<uint8_t>(iter.key().begin(), iter.key().end()) == keyOf(idx));
        CHECK(std::vector<uint8_t>(iter.value().begin(), iter.value().end()) == valueOf(idx));
        iter.next();
    }
    CHECK(!iter.isValid());

    // Verify binary search over prefix-compressed keys, including short prefixes and between-keys.
    auto seekShort = SSTableIterator::createAndSeekToKey(reopened, bytes("key_"));
    CHECK(seekShort.isValid());
    CHECK(std::vector<uint8_t>(seekShort.key().begin(), seekShort.key().end()) == keyOf(0));

    auto seekExact = SSTableIterator::createAndSeekToKey(reopened, keyOf(53));
    CHECK(seekExact.isValid());
    CHECK(std::vector<uint8_t>(seekExact.key().begin(), seekExact.key().end()) == keyOf(53));
    CHECK(std::vector<uint8_t>(seekExact.value().begin(), seekExact.value().end()) == valueOf(53));

    auto seekBetween = SSTableIterator::createAndSeekToKey(reopened, bytes("key_0000000012"));
    CHECK(seekBetween.isValid());
    CHECK(std::vector<uint8_t>(seekBetween.key().begin(), seekBetween.key().end()) == keyOf(3));

    auto seekPast = SSTableIterator::createAndSeekToKey(reopened, bytes("key_z"));
    CHECK(!seekPast.isValid());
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
    run("task1 bloom filter", testTask1BloomFilter);
    run("task2 sst bloom decode", testTask2SstBloomDecode);
    run("task2 get path bloom skipping", testTask2GetPathBloomSkipping);
    run("task2 concurrent get with bloom", testTask2ConcurrentGetWithBloom);
    run("task3 block key compression", testTask3BlockKeyCompression);
    return gFailed == 0 ? 0 : 1;
}
