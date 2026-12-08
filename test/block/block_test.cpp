#include "block/block.cpp"
#include "block/blockBuilder.cpp"

#include <cstdlib>
#include <iostream>
#include <limits>
#include <stdexcept>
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

template <typename Func> void expectThrows(Func&& func, const char* message) {
    bool threw = false;
    try {
        std::forward<Func>(func)();
    } catch (const std::logic_error&) {
        threw = true;
    } catch (...) {
        threw = false;
    }
    expect(threw, message);
}

std::vector<uint8_t> keyOf(unsigned value) {
    return {static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)};
}

std::vector<uint8_t> oneByte(uint8_t value) {
    return {value};
}

void expectRoundTrip(const Block& block, const char* message) {
    const std::vector<uint8_t> encoded = block.encode();
    const Block decoded = Block::decode(encoded);
    expect(decoded.getEntryNum() == block.getEntryNum(), message);
    expect(decoded.data_size() == block.data_size(), message);
    expect(decoded.encode() == encoded, message);
}

void testOrderedEntriesAndEmptyValue() {
    BlockBuilder builder(4096);
    expect(builder.add(oneByte(1), {10, 20}), "first entry is added");
    expect(builder.add(oneByte(2), {}), "empty value is kept");
    expect(builder.add(oneByte(3), {30}), "later entry stays ordered");
    expect(!builder.isEmpty(), "builder is not empty");

    const Block block = builder.build();
    expect(block.getEntryNum() == 3, "three entries are built");
    expectRoundTrip(block, "ordered entries survive encode and decode");
    expect(builder.isEmpty(), "build leaves the builder empty");
    expect(builder.add(oneByte(1), {1}), "builder can be reused");
    expect(builder.build().getEntryNum() == 1, "reused builder builds one entry");
}

void testRejectedKeysLeaveBuilderUnchanged() {
    BlockBuilder builder(4096);
    expect(!builder.add({}, {1}), "empty key is rejected");
    expectThrows([&] { builder.build(); }, "empty builder cannot build");

    expect(builder.add(oneByte(2), {1}), "a live entry is added");
    expect(!builder.add(oneByte(2), {9}), "duplicate key is rejected");
    expect(!builder.add(oneByte(1), {9}), "descending key is rejected");
    expect(!builder.add(std::vector<uint8_t>(65536, 4), {1}), "oversized key is rejected");
    expect(!builder.add(oneByte(3), std::vector<uint8_t>(65536, 5)), "oversized value is rejected");

    const Block block = builder.build();
    expect(block.getEntryNum() == 1, "rejected adds leave the original entry");
    expectRoundTrip(block, "the unchanged block still round-trips");
}

void testTargetSize() {
    BlockBuilder first(1);
    expect(first.add(oneByte(1), {1, 2, 3, 4}), "the first oversized entry is kept");
    expect(first.build().getEntryNum() == 1, "one oversized entry forms a block");

    BlockBuilder builder(10);
    expect(builder.add(oneByte(1), {1}), "the first entry fills the target");
    expect(!builder.add(oneByte(2), {1}), "the next entry does not fit");
    expect(builder.build().getEntryNum() == 1, "a rejected entry is not stored");
}

void testEntryCountStopsAtOffsetLimit() {
    // 这里每条 6 字节。下一条的起始偏移先超过 65535，条目数到不了 65535。
    BlockBuilder builder(std::numeric_limits<std::size_t>::max());
    unsigned added = 0;
    for (unsigned number = 1; number <= 20000; ++number) {
        if (!builder.add(keyOf(number), {})) {
            break;
        }
        ++added;
    }
    expect(added == 10923, "entries stop when the next offset exceeds uint16_t");
    expect(!builder.add(keyOf(added + 1), {}), "one more entry still does not fit");
    const Block block = builder.build();
    expect(block.getEntryNum() == added, "rejected entries are not stored");
    expect(block.data_size() == 65538, "the data section passes 65535 bytes");
    expectRoundTrip(block, "the offset-limited block round-trips");
}

void testOffsetNearUint16Limit() {
    const std::vector<uint8_t> value(65530, 7);
    BlockBuilder builder(std::numeric_limits<std::size_t>::max());
    expect(builder.add(oneByte(1), value), "the entry reaching offset 65535 is added");
    expect(builder.add(oneByte(2), {0xab}), "an entry may start at offset 65535");
    expect(!builder.add(oneByte(3), {1}), "the next offset no longer fits in uint16_t");

    const Block block = builder.build();
    expect(block.getEntryNum() == 2, "two entries are kept");
    expect(block.data_size() == 65541, "the data section extends past 65535 bytes");
    const std::vector<uint8_t> encoded = block.encode();
    const std::size_t secondOffset = block.data_size() + 2;
    expect(encoded[secondOffset] == 0xff && encoded[secondOffset + 1] == 0xff,
           "the second offset is 65535 in big endian");
    expectRoundTrip(block, "a data section longer than 65535 bytes round-trips");
}

void testEmptyBlockAndIllegalInput() {
    const Block empty;
    const std::vector<uint8_t> encoded = empty.encode();
    expect(encoded.size() == 2 && encoded[0] == 0 && encoded[1] == 0,
           "an empty block is two zero bytes");
    const Block decoded = Block::decode(encoded);
    expect(decoded.getEntryNum() == 0 && decoded.data_size() == 0, "an empty block decodes");

    expectThrows([] { Block::decode({}); }, "a short buffer is rejected");
    expectThrows([] { Block::decode({0x00}); }, "a one-byte buffer is rejected");
    expectThrows([] { Block::decode({0x00, 0x02}); }, "an impossible entry count is rejected");
    expectThrows([] { Block::decode({0x00, 0x01, 0x61, 0x00, 0x00, 0x00, 0x05, 0x00, 0x01}); },
                 "an offset outside the data section is rejected");
    expectThrows(
        [] {
            Block::decode({0x00, 0x01, 0x61, 0x00, 0x00, 0x00, 0x01, 0x62, 0x00, 0x00, 0x00, 0x00,
                           0x00, 0x00, 0x00, 0x02});
        },
        "an offset that does not increase is rejected");
    expectThrows([] { Block::decode({0x00, 0x0a, 0x61, 0x00, 0x00, 0x00, 0x01}); },
                 "a key length past the data section is rejected");
}

} // namespace

int main() {
    testOrderedEntriesAndEmptyValue();
    testRejectedKeysLeaveBuilderUnchanged();
    testTargetSize();
    testEntryCountStopsAtOffsetLimit();
    testOffsetNearUint16Limit();
    testEmptyBlockAndIllegalInput();

    if (gFailures != 0) {
        std::cerr << gFailures << " assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "block tests passed\n";
    return EXIT_SUCCESS;
}
