#include "block/blockIterator.h"
#include "sst/blockCache.h"
#include "sst/sst.h"
#include "sst/sstBuilder.h"
#include "sst/sstIterator.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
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

std::vector<uint8_t> bytes(std::string_view text) {
    return std::vector<uint8_t>(text.begin(), text.end());
}

std::vector<uint8_t> copySpan(std::span<const uint8_t> view) {
    return std::vector<uint8_t>(view.begin(), view.end());
}

void check(bool condition, const char* expression, int line) {
    if (!condition) {
        throw std::runtime_error(std::string(expression) + " failed at line " +
                                 std::to_string(line));
    }
}

#define CHECK(condition) check(static_cast<bool>(condition), #condition, __LINE__)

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

void writeBytes(const std::filesystem::path& path, const std::vector<uint8_t>& data) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    CHECK(static_cast<bool>(output));
    output.write(reinterpret_cast<const char*>(data.data()),
                 static_cast<std::streamsize>(data.size()));
    output.close();
    CHECK(static_cast<bool>(output));
}

using Rows = std::vector<std::pair<std::vector<uint8_t>, std::vector<uint8_t>>>;

Rows scan(const std::shared_ptr<const SSTable>& table) {
    auto iter = SSTableIterator::createAndSeekToFirst(table);
    Rows rows;
    while (iter.isValid()) {
        rows.emplace_back(copySpan(iter.key()), copySpan(iter.value()));
        iter.next();
    }
    return rows;
}

std::shared_ptr<SSTable> buildTable(const std::filesystem::path& path, std::size_t blockSize,
                                    uint32_t id,
                                    const std::vector<std::pair<std::string, std::string>>& rows) {
    SSTBuilder builder(blockSize);
    for (const auto& row : rows) {
        CHECK(builder.add(bytes(row.first), bytes(row.second)));
    }
    return std::make_shared<SSTable>(builder.build(path.string(), id));
}

void testBuildScanAndReopen() {
    TempFile file(std::filesystem::temp_directory_path() / "mini-lsm-day4-scan.sst");
    SSTBuilder builder(1);
    CHECK(builder.estimatedSize() == 0);
    CHECK(builder.add(bytes("a"), bytes("va")));
    CHECK(builder.estimatedSize() == 0);
    CHECK(builder.add(bytes("c"), {}));
    CHECK(builder.estimatedSize() > 0);
    CHECK(builder.add(bytes("e"), bytes("ve")));
    CHECK(!builder.add(bytes("e"), bytes("again")));
    CHECK(!builder.add(bytes("b"), bytes("late")));
    CHECK(!builder.add({}, bytes("empty-key")));

    SSTable built = builder.build(file.path.string(), 7);
    CHECK(built.sstId() == 7);
    CHECK(built.numOfBlocks() == 3);
    CHECK(copySpan(built.firstKey()) == bytes("a"));
    CHECK(copySpan(built.lastKey()) == bytes("e"));
    CHECK(built.fileSize() == std::filesystem::file_size(file.path));
    expectThrow<std::logic_error>([&] { (void)builder.add(bytes("z"), bytes("zz")); });
    expectThrow<std::logic_error>([&] { (void)builder.build(file.path.string(), 8); });

    auto opened = std::make_shared<SSTable>(SSTable::open(file.path.string(), 9));
    CHECK(opened->sstId() == 9);
    CHECK(opened->numOfBlocks() == 3);
    const Rows rows = scan(opened);
    CHECK(rows.size() == 3);
    CHECK(rows[0] == std::make_pair(bytes("a"), bytes("va")));
    CHECK(rows[1] == std::make_pair(bytes("c"), std::vector<uint8_t>{}));
    CHECK(rows[2] == std::make_pair(bytes("e"), bytes("ve")));

    auto direct = opened->readBlock(0);
    auto again = opened->readBlock(0);
    CHECK(direct.get() != again.get());
    BlockIterator iter(direct.get());
    CHECK(copySpan(iter.key()) == bytes("a"));
    expectThrow<std::out_of_range>([&] { (void)opened->readBlock(3); });
}

void testSeekAndFindBlock() {
    TempFile file(std::filesystem::temp_directory_path() / "mini-lsm-day4-seek.sst");
    auto table = buildTable(file.path, 1, 1, {{"a", "va"}, {"c", "vc"}, {"e", "ve"}});
    CHECK(table->findBlockIdx(bytes("a")) == 0);
    CHECK(table->findBlockIdx(std::vector<uint8_t>{0x00}) == 0);
    CHECK(table->findBlockIdx(bytes("b")) == 0);
    CHECK(table->findBlockIdx(bytes("c")) == 1);
    CHECK(table->findBlockIdx(bytes("d")) == 1);
    CHECK(table->findBlockIdx(bytes("e")) == 2);
    CHECK(table->findBlockIdx(bytes("z")) == 2);

    auto exact = SSTableIterator::createAndSeekToKey(table, bytes("c"));
    CHECK(copySpan(exact.key()) == bytes("c"));
    CHECK(copySpan(exact.value()) == bytes("vc"));

    auto between = SSTableIterator::createAndSeekToKey(table, bytes("b"));
    CHECK(copySpan(between.key()) == bytes("c"));
    auto later = SSTableIterator::createAndSeekToKey(table, bytes("d"));
    CHECK(copySpan(later.key()) == bytes("e"));
    auto missing = SSTableIterator::createAndSeekToKey(table, bytes("z"));
    CHECK(!missing.isValid());
    missing.next();
    CHECK(!missing.isValid());
    expectThrow<std::out_of_range>([&] { (void)missing.key(); });
    expectThrow<std::out_of_range>([&] { (void)missing.value(); });
    expectThrow<std::invalid_argument>([] { SSTableIterator::createAndSeekToFirst(nullptr); });
}

void testSingleBlockAndCacheHook() {
    TempFile file(std::filesystem::temp_directory_path() / "mini-lsm-day4-one-block.sst");
    auto table = buildTable(file.path, 4096, 0, {{"a", "va"}, {"b", "vb"}, {"c", "vc"}});
    CHECK(table->numOfBlocks() == 1);
    CHECK(table->sstId() == 0);
    const Rows rows = scan(table);
    CHECK(rows.size() == 3);
    CHECK(rows[1].first == bytes("b"));

    auto cache = std::make_shared<BlockCache>(4);
    auto cached = std::make_shared<SSTable>(SSTable::open(file.path.string(), 3, cache));
    auto first = cached->readBlockCached(0);
    auto second = cached->readBlockCached(0);
    CHECK(first.get() == second.get());
    CHECK(cache->missCount() == 1);
    CHECK(cache->hitCount() == 1);
}

void testMetaCodec() {
    const std::vector<SSTableMeta> metas = {SSTableMeta{0, bytes("a"), bytes("b")},
                                            SSTableMeta{40, bytes("c"), bytes("d")}};
    const std::vector<uint8_t> encoded = SSTable::encode(metas);
    const std::vector<uint8_t> expected = {0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00,
                                           0x00, 0x01, 'a',  0x00, 0x01, 'b',  0x00, 0x00,
                                           0x00, 0x28, 0x00, 0x01, 'c',  0x00, 0x01, 'd'};
    CHECK(encoded == expected);
    const std::vector<SSTableMeta> decoded = SSTable::decode(encoded);
    CHECK(decoded.size() == 2);
    CHECK(decoded[0].offset == 0);
    CHECK(decoded[0].first_key == bytes("a"));
    CHECK(decoded[0].last_key == bytes("b"));
    CHECK(decoded[1].offset == 40);
    CHECK(decoded[1].first_key == bytes("c"));
    CHECK(decoded[1].last_key == bytes("d"));

    expectThrow<std::invalid_argument>(
        [&] { (void)SSTable::encode({SSTableMeta{0, {}, bytes("a")}}); });
    expectThrow<std::invalid_argument>(
        [&] { (void)SSTable::decode(SSTable::encode({SSTableMeta{0, bytes("c"), bytes("a")}})); });
    expectThrow<std::invalid_argument>([&] {
        (void)SSTable::decode(SSTable::encode(
            {SSTableMeta{0, bytes("a"), bytes("c")}, SSTableMeta{10, bytes("c"), bytes("d")}}));
    });
    expectThrow<std::invalid_argument>([&] {
        (void)SSTable::decode(SSTable::encode(
            {SSTableMeta{0, bytes("a"), bytes("b")}, SSTableMeta{0, bytes("c"), bytes("d")}}));
    });
    std::vector<uint8_t> trailing = encoded;
    trailing.push_back(0);
    expectThrow<std::invalid_argument>([&] { (void)SSTable::decode(trailing); });
    expectThrow<std::invalid_argument>([] { (void)SSTable::decode({0x00, 0x00, 0x00, 0x10}); });
    expectThrow<std::invalid_argument>([&] {
        std::vector<uint8_t> shortMeta = encoded;
        shortMeta.pop_back();
        (void)SSTable::decode(shortMeta);
    });
}

void testOpenRejects() {
    expectThrow<std::logic_error>([] {
        SSTBuilder builder(4096);
        TempFile file(std::filesystem::temp_directory_path() / "mini-lsm-day4-empty.sst");
        (void)builder.build(file.path.string(), 1);
    });

    TempFile missing(std::filesystem::temp_directory_path() / "mini-lsm-day4-missing.sst");
    std::filesystem::remove(missing.path);
    expectThrow<std::runtime_error>([&] { (void)SSTable::open(missing.path.string(), 1); });
    expectThrow<std::runtime_error>([&] { (void)FileObject::open(missing.path.string()); });

    TempFile truncated(std::filesystem::temp_directory_path() / "mini-lsm-day4-truncated.sst");
    writeBytes(truncated.path, {0x01, 0x02, 0x03});
    expectThrow<std::invalid_argument>([&] { (void)SSTable::open(truncated.path.string(), 1); });

    TempFile badOffset(std::filesystem::temp_directory_path() / "mini-lsm-day4-bad-offset.sst");
    writeBytes(badOffset.path, {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff});
    expectThrow<std::invalid_argument>([&] { (void)SSTable::open(badOffset.path.string(), 1); });

    TempFile shifted(std::filesystem::temp_directory_path() / "mini-lsm-day4-shifted.sst");
    const std::vector<uint8_t> meta = SSTable::encode({SSTableMeta{5, bytes("a"), bytes("a")}});
    std::vector<uint8_t> file(5, 0);
    file.insert(file.end(), meta.begin(), meta.end());
    file.insert(file.end(), {0x00, 0x00, 0x00, 0x05});
    writeBytes(shifted.path, file);
    expectThrow<std::invalid_argument>([&] { (void)SSTable::open(shifted.path.string(), 1); });

    TempFile real(std::filesystem::temp_directory_path() / "mini-lsm-day4-read.sst");
    auto table = buildTable(real.path, 4096, 1, {{"a", "va"}});
    FileObject object = FileObject::open(real.path.string());
    CHECK(object.size() == table->fileSize());
    CHECK(object.read(0, 0).empty());
    expectThrow<std::out_of_range>([&] { (void)object.read(object.size(), 1); });
}

void testConcurrentReaders() {
    TempFile file(std::filesystem::temp_directory_path() / "mini-lsm-day4-readers.sst");
    auto table = buildTable(file.path, 1, 4, {{"a", "va"}, {"b", "vb"}, {"c", "vc"}, {"d", "vd"}});
    const Rows expected = scan(table);
    std::atomic<int> errors{0};
    std::vector<std::thread> threads;
    for (int threadId = 0; threadId < 4; ++threadId) {
        threads.emplace_back([&, threadId] {
            try {
                for (int round = 0; round < 20; ++round) {
                    if (scan(table) != expected) {
                        errors.fetch_add(1, std::memory_order_relaxed);
                        return;
                    }
                    const auto block =
                        table->readBlock(static_cast<uint32_t>((threadId + round) % 4));
                    BlockIterator iter(block.get());
                    if (copySpan(iter.key()) !=
                        expected[static_cast<std::size_t>((threadId + round) % 4)].first) {
                        errors.fetch_add(1, std::memory_order_relaxed);
                        return;
                    }
                }
            } catch (const std::exception&) {
                errors.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    CHECK(errors.load() == 0);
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
    run("sst build and scan", testBuildScanAndReopen);
    run("sst seek", testSeekAndFindBlock);
    run("sst one block", testSingleBlockAndCacheHook);
    run("sst meta", testMetaCodec);
    run("sst open rejects", testOpenRejects);
    run("sst readers", testConcurrentReaders);
    return gFailed == 0 ? 0 : 1;
}
