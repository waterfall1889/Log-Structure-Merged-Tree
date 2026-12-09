#include "block/block.cpp"
#include "block/blockBuilder.cpp"
#include "block/blockIterator.cpp"
#include "sst/sst.cpp"
#include "sst/sstBuilder.cpp"
#include "sst/sstIterator.cpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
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

template <typename Exception, typename Func> void expectThrows(Func&& func, const char* message) {
    bool threw = false;
    try {
        std::forward<Func>(func)();
    } catch (const Exception&) {
        threw = true;
    } catch (...) {
        threw = false;
    }
    expect(threw, message);
}

class TempFile {
  public:
    explicit TempFile(std::string name)
        : path_(std::filesystem::temp_directory_path() / std::move(name)) {
        std::filesystem::remove(path_);
    }

    ~TempFile() {
        std::error_code error;
        std::filesystem::remove(path_, error);
    }

    TempFile(const TempFile&) = delete;
    TempFile& operator=(const TempFile&) = delete;

    const std::string& path() const {
        return pathString_;
    }

  private:
    std::filesystem::path path_;
    std::string pathString_ = path_.string();
};

std::vector<uint8_t> bytes(std::string_view text) {
    return {text.begin(), text.end()};
}

bool sameBytes(std::span<const uint8_t> actual, const std::vector<uint8_t>& expected) {
    return actual.size() == expected.size() &&
           std::equal(actual.begin(), actual.end(), expected.begin());
}

std::vector<uint8_t> numberedKey(int number) {
    std::string text = std::to_string(number);
    text.insert(text.begin(), static_cast<std::string::size_type>(4 - text.size()), '0');
    return bytes(text);
}

void testEncodeDecodeRoundTrip() {
    const std::vector<SSTableMeta> metas = {
        SSTableMeta{0, bytes("a"), bytes("c")},
        SSTableMeta{40, bytes("e"), bytes("g")},
    };
    const std::vector<uint8_t> encoded = SSTable::encode(metas);
    const std::vector<SSTableMeta> decoded = SSTable::decode(encoded);
    expect(decoded.size() == 2, "decode keeps both block metas");
    expect(decoded[0].offset == 0 && decoded[1].offset == 40, "decode keeps block offsets");
    expect(decoded[0].first_key == bytes("a") && decoded[0].last_key == bytes("c"),
           "decode keeps the first block keys");
    expect(decoded[1].first_key == bytes("e") && decoded[1].last_key == bytes("g"),
           "decode keeps the second block keys");
    expect(SSTable::encode(decoded) == encoded, "encode and decode round trip");
}

void testDecodeRejectsDamagedMetadata() {
    expectThrows<std::invalid_argument>([] { SSTable::decode({0, 1}); },
                                        "truncated metadata is rejected");

    std::vector<uint8_t> emptyKey = SSTable::encode({SSTableMeta{0, bytes("a"), bytes("b")}});
    emptyKey[4 + 4] = 0;
    emptyKey[4 + 4 + 1] = 0;
    expectThrows<std::invalid_argument>([&] { SSTable::decode(emptyKey); },
                                        "empty first key is rejected");

    expectThrows<std::invalid_argument>(
        [] { SSTable::decode(SSTable::encode({SSTableMeta{0, bytes("b"), bytes("a")}})); },
        "reversed block keys are rejected");

    expectThrows<std::invalid_argument>(
        [] {
            SSTable::decode(SSTable::encode(
                {SSTableMeta{0, bytes("a"), bytes("c")}, SSTableMeta{0, bytes("e"), bytes("g")}}));
        },
        "offsets that do not increase are rejected");

    expectThrows<std::invalid_argument>(
        [] {
            SSTable::decode(SSTable::encode(
                {SSTableMeta{0, bytes("a"), bytes("c")}, SSTableMeta{10, bytes("c"), bytes("d")}}));
        },
        "overlapping block keys are rejected");

    std::vector<uint8_t> trailing = SSTable::encode({SSTableMeta{0, bytes("a"), bytes("a")}});
    trailing.push_back(0);
    expectThrows<std::invalid_argument>([&] { SSTable::decode(trailing); },
                                        "trailing metadata bytes are rejected");

    std::vector<uint8_t> hugeCount(4, 0xff);
    expectThrows<std::invalid_argument>([&] { SSTable::decode(hugeCount); },
                                        "block count past the buffer is rejected");
}

void testBuildReadAndIterate() {
    TempFile file("mini-lsm-sst-many.sst");
    SSTBuilder builder(64);
    constexpr int kCount = 300;
    for (int number = 0; number < kCount; ++number) {
        std::vector<uint8_t> value;
        if (number % 5 != 0) {
            value = numberedKey(number);
        }
        expect(builder.add(numberedKey(number), value), "ordered key is accepted");
    }
    expect(builder.estimatedSize() > 0, "sealed blocks contribute to the estimate");
    const std::size_t sealedBeforeLast = builder.estimatedSize();
    SSTable table = builder.build(file.path(), 7);
    expect(table.sstId() == 7, "sst id is kept on the opened table");
    expect(table.numOfBlocks() > 1, "small blocks produce more than one block");
    expect(table.fileSize() > sealedBeforeLast, "file contains data plus metadata");
    expect(sameBytes(table.firstKey(), numberedKey(0)), "first key is the smallest key");
    expect(sameBytes(table.lastKey(), numberedKey(kCount - 1)), "last key is the largest key");

    auto cursor = std::make_shared<SSTable>(std::move(table));
    SSTableIterator iterator = SSTableIterator::createAndSeekToFirst(cursor);
    for (int number = 0; number < kCount; ++number) {
        expect(iterator.isValid(), "iteration stays valid until the end");
        expect(sameBytes(iterator.key(), numberedKey(number)), "iteration yields keys in order");
        if (number % 5 == 0) {
            expect(iterator.value().empty(), "empty value is preserved");
        } else {
            expect(sameBytes(iterator.value(), numberedKey(number)), "value matches the key");
        }
        iterator.next();
    }
    expect(!iterator.isValid(), "iteration ends after the last key");
    iterator.next();
    expect(!iterator.isValid(), "next on an invalid iterator stays put");

    const std::vector<uint8_t> middle = numberedKey(40);
    SSTableIterator found = SSTableIterator::createAndSeekToKey(cursor, middle);
    expect(found.isValid() && sameBytes(found.key(), middle), "seek hits an existing key");

    SSTableIterator before = SSTableIterator::createAndSeekToKey(cursor, bytes(""));
    expect(before.isValid() && sameBytes(before.key(), numberedKey(0)),
           "seek below the first key stops on the first key");

    SSTableIterator after = SSTableIterator::createAndSeekToKey(cursor, bytes("9999"));
    expect(!after.isValid(), "seek above the last key is invalid");
    expectThrows<std::out_of_range>([&] { (void)after.key(); }, "invalid iterator key throws");
    expectThrows<std::out_of_range>([&] { cursor->readBlock(100000); },
                                    "block index past the end throws");
}

void testBlockBoundarySeek() {
    TempFile file("mini-lsm-sst-boundary.sst");
    SSTBuilder builder(1);
    expect(builder.add(bytes("a"), bytes("1")), "first singleton block is added");
    expect(builder.add(bytes("c"), {}), "second block keeps an empty value");
    expect(builder.add(bytes("e"), bytes("3")), "third singleton block is added");
    expect(!builder.add(bytes("e"), bytes("x")), "duplicate key is rejected");
    expect(!builder.add(bytes("b"), bytes("x")), "key going backwards is rejected");
    expect(!builder.add({}, bytes("x")), "empty key is rejected");
    auto table = std::make_shared<const SSTable>(builder.build(file.path(), 3));
    expect(table->numOfBlocks() == 3, "each entry occupies its own block");
    expect(table->readBlock(1).getEntryNum() == 1, "the middle block has one entry");

    SSTableIterator first = SSTableIterator::createAndSeekToKey(table, bytes("a"));
    expect(first.isValid() && sameBytes(first.key(), bytes("a")), "seek hits the first key");

    SSTableIterator insideGap = SSTableIterator::createAndSeekToKey(table, bytes("b"));
    expect(insideGap.isValid() && sameBytes(insideGap.key(), bytes("c")),
           "a key between blocks lands on the next block");
    expect(insideGap.value().empty(), "the landed entry keeps its empty value");

    SSTableIterator between = SSTableIterator::createAndSeekToKey(table, bytes("d"));
    expect(between.isValid() && sameBytes(between.key(), bytes("e")),
           "a later gap also advances to the next block");

    SSTableIterator exact = SSTableIterator::createAndSeekToKey(table, bytes("c"));
    expect(exact.isValid() && sameBytes(exact.key(), bytes("c")), "seek hits the middle key");

    const std::vector<uint8_t> firstKey(first.key().begin(), first.key().end());
    SSTableIterator moved(std::move(first));
    expect(moved.isValid() && sameBytes(moved.key(), firstKey), "moved iterator keeps its place");
    moved.next();
    expect(moved.isValid() && sameBytes(moved.key(), bytes("c")),
           "moved iterator can cross blocks");

    SSTableIterator assigned = SSTableIterator::createAndSeekToFirst(table);
    assigned = std::move(moved);
    expect(assigned.isValid() && sameBytes(assigned.key(), bytes("c")),
           "move assignment keeps the source position");
}

void testOversizedEntryOwnedBlock() {
    TempFile file("mini-lsm-sst-oversize-owned.sst");
    SSTBuilder builder(8);
    const std::vector<uint8_t> longKey(20, 'k');
    const std::vector<uint8_t> longValue(80, 'v');
    expect(builder.add(longKey, longValue), "oversized entry is accepted once");
    expect(builder.add(bytes("z"), {}), "key after the oversized entry is accepted");
    auto table = std::make_shared<const SSTable>(builder.build(file.path()));
    expect(table->numOfBlocks() == 2, "oversized entry forces two blocks");
    auto block = std::make_shared<Block>(table->readBlock(0));
    BlockIterator inside(block.get());
    expect(inside.isValid() && sameBytes(inside.key(), longKey), "oversized key is readable");
    expect(sameBytes(inside.value(), longValue), "oversized value is readable");

    expectThrows<std::logic_error>([&] { builder.build(file.path()); }, "build cannot run twice");
    SSTBuilder empty(32);
    expectThrows<std::logic_error>([&] { empty.build(file.path()); }, "empty sst cannot be built");
    expectThrows<std::runtime_error>([] { SSTable::open("/tmp/mini-lsm-sst-missing-file.sst"); },
                                     "missing file is rejected");

    const std::string truncated = file.path() + ".trunc";
    {
        std::filesystem::remove(truncated);
        SSTBuilder writer(32);
        expect(writer.add(bytes("a"), bytes("b")), "seed entry for a damaged file");
        SSTable written = writer.build(truncated);
        expect(written.fileSize() > 4, "seed file has a footer");
    }
    {
        std::ofstream output(truncated, std::ios::binary | std::ios::trunc);
        output.write("ab", 2);
    }
    expectThrows<std::invalid_argument>([&] { SSTable::open(truncated); },
                                        "truncated file is rejected");
    std::filesystem::remove(truncated);

    const std::vector<uint8_t> tooLong(std::numeric_limits<uint16_t>::max() + 1, 'x');
    SSTBuilder limited(64);
    expect(!limited.add(tooLong, bytes("v")), "key longer than uint16 is rejected");
    expect(!limited.add(bytes("a"), tooLong), "value longer than uint16 is rejected");
    expect(limited.add(bytes("a"), bytes("v")), "a legal entry still fits after rejection");
}

} // namespace

int main() {
    testEncodeDecodeRoundTrip();
    testDecodeRejectsDamagedMetadata();
    testBuildReadAndIterate();
    testBlockBoundarySeek();
    testOversizedEntryOwnedBlock();
    if (gFailures != 0) {
        std::cerr << gFailures << " failure(s)\n";
        return 1;
    }
    std::cout << "sst tests passed\n";
    return 0;
}
