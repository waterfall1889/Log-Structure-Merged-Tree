#include "block/block.cpp"
#include "block/blockBuilder.cpp"
#include "block/blockIterator.cpp"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <span>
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

bool sameBytes(std::span<const uint8_t> bytes, const std::vector<uint8_t>& expected) {
    return bytes.size() == expected.size() &&
           std::equal(bytes.begin(), bytes.end(), expected.begin());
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

void testIteratorReadsEntriesInOrder() {
    BlockBuilder builder(4096);
    expect(builder.add(oneByte('1'), {10, 20}), "the first scanned entry is added");
    expect(builder.add(oneByte('3'), {}), "an empty value stays in the block");
    expect(builder.add(oneByte('5'), {30}), "the last scanned entry is added");
    const Block block = builder.build();

    BlockIterator iter(&block);
    expect(iter.isValid() && sameBytes(iter.key(), oneByte('1')),
           "construction starts at the first key");
    expect(iter.value().size() == 2 && iter.value()[0] == 10 && iter.value()[1] == 20,
           "the first value is read through its range");
    iter.next();
    expect(iter.isValid() && sameBytes(iter.key(), oneByte('3')) && iter.value().empty(),
           "an empty value remains a live entry");
    iter.next();
    expect(sameBytes(iter.key(), oneByte('5')) && iter.value().size() == 1 && iter.value()[0] == 30,
           "next reaches the last entry");
    iter.next();
    expect(!iter.isValid(), "the end of the block is invalid");
    expectThrows([&] { (void)iter.key(); }, "key rejects an invalid iterator");
    expectThrows([&] { (void)iter.value(); }, "value rejects an invalid iterator");
    iter.next();
    expect(!iter.isValid(), "next at the end stays invalid");
    iter.seekToFirst();
    expect(sameBytes(iter.key(), oneByte('1')), "seek to first restores the first entry");
}

void testSeekToKeyAndSeekToLast() {
    BlockBuilder builder(4096);
    expect(builder.add(oneByte('1'), {10}), "the seek sample stores 1");
    expect(builder.add(oneByte('3'), {30}), "the seek sample stores 3");
    expect(builder.add(oneByte('5'), {50}), "the seek sample stores 5");
    const Block block = builder.build();
    BlockIterator iter(&block);

    iter.seekToKey(oneByte('2'));
    expect(sameBytes(iter.key(), oneByte('3')) && iter.value().size() == 1 && iter.value()[0] == 30,
           "seeking 2 stops on 3");
    iter.seekToKey(oneByte('3'));
    expect(sameBytes(iter.key(), oneByte('3')), "an existing key stops on itself");
    iter.seekToKey(oneByte('0'));
    expect(sameBytes(iter.key(), oneByte('1')), "a key before the block stops on the first entry");
    iter.seekToKey(oneByte('6'));
    expect(!iter.isValid(), "a key after the block is invalid");
    expectThrows([&] { (void)iter.key(); }, "a missed upper bound has no key");

    iter.seekToLast();
    expect(sameBytes(iter.key(), oneByte('5')), "seek to last lands on the final key");
    iter.next();
    expect(!iter.isValid(), "next after the last entry reaches the end");
}

void testByteOrderAndDecodedBlock() {
    const std::vector<uint8_t> first{0x00, 0x02};
    const std::vector<uint8_t> second{0x00, 0x10};
    const std::vector<uint8_t> third{0x01};
    BlockBuilder builder(4096);
    expect(builder.add(first, {1}), "the low byte-order key is added");
    expect(builder.add(second, {2}), "the middle byte-order key is added");
    expect(builder.add(third, {3}), "the high byte-order key is added");
    const Block decoded = Block::decode(builder.build().encode());
    BlockIterator iter(&decoded);

    iter.seekToKey(std::vector<uint8_t>{0x00, 0x03});
    expect(sameBytes(iter.key(), second) && iter.value().size() == 1 && iter.value()[0] == 2,
           "a key between entries stops on the next byte-order key");
    iter.seekToKey(std::vector<uint8_t>{0x00, 0x02, 0x00});
    expect(sameBytes(iter.key(), second), "a key longer than its prefix stops on the next entry");
    iter.seekToKey(std::vector<uint8_t>{0x00});
    expect(sameBytes(iter.key(), first), "a shorter prefix stops on the first entry");
    iter.seekToKey(third);
    expect(sameBytes(iter.key(), third), "the decoded block finds an existing key");
}

void testKeyCopyValueViewAndIndependentCopy() {
    BlockBuilder builder(4096);
    expect(builder.add(oneByte('1'), {10, 20}), "the view sample stores the first value");
    expect(builder.add(oneByte('5'), {30}), "the view sample stores the last value");
    const Block block = builder.build();
    BlockIterator iter(&block);
    const uint8_t* keyPointer = iter.key().data();
    const uint8_t* valuePointer = iter.value().data();

    BlockIterator copied = iter;
    iter.seekToLast();
    expect(sameBytes(copied.key(), oneByte('1')), "a copied iterator keeps its own key");
    expect(keyPointer == iter.key().data() && keyPointer[0] == '5',
           "the current key lives in the iterator");
    expect(valuePointer[0] == 10 && valuePointer[1] == 20,
           "the old value bytes remain in the block");
    expect(iter.value().data() != valuePointer && iter.value().size() == 1 && iter.value()[0] == 30,
           "the landed value is another range in the block");
}

void testEmptyBlockIterator() {
    const Block empty;
    BlockIterator iter(&empty);
    expect(!iter.isValid(), "an empty block iterator is invalid");
    expectThrows([&] { (void)iter.key(); }, "an empty block has no key");
    expectThrows([&] { (void)iter.value(); }, "an empty block has no value");
    iter.next();
    iter.seekToLast();
    iter.seekToKey(oneByte('1'));
    expect(!iter.isValid(), "seeking an empty block stays invalid");
    expectThrows([] { BlockIterator iterator(nullptr); }, "a null block is rejected");
}

void testSingleEntryBlock() {
    BlockBuilder builder(4096);
    expect(builder.add(oneByte('b'), {7, 8}), "the only entry is added");
    const Block block = builder.build();
    BlockIterator iter(&block);

    expect(iter.isValid() && sameBytes(iter.key(), oneByte('b')),
           "a single entry is valid at construction");
    expect(iter.value().size() == 2 && iter.value()[0] == 7 && iter.value()[1] == 8,
           "a single entry exposes its value");
    iter.seekToKey(oneByte('a'));
    expect(sameBytes(iter.key(), oneByte('b')), "a smaller key stops on the only entry");
    iter.seekToKey(oneByte('b'));
    expect(sameBytes(iter.key(), oneByte('b')), "the only existing key is found");
    iter.seekToKey(oneByte('c'));
    expect(!iter.isValid(), "a larger key misses the only entry");
    iter.seekToFirst();
    iter.next();
    expect(!iter.isValid(), "next after the only entry is invalid");
    iter.next();
    expect(!iter.isValid(), "next on an invalid single-entry iterator stays invalid");
}

void testEmptyValueEntry() {
    BlockBuilder onlyEmpty(4096);
    expect(onlyEmpty.add(oneByte('k'), {}), "a block may contain only an empty value");
    const Block onlyEmptyBlock = onlyEmpty.build();
    BlockIterator onlyIter(&onlyEmptyBlock);
    expect(onlyIter.isValid() && sameBytes(onlyIter.key(), oneByte('k')) &&
               onlyIter.value().empty(),
           "the sole empty value is a live entry");
    onlyIter.next();
    expect(!onlyIter.isValid(), "next after the sole empty value is invalid");
    onlyIter.next();
    expect(!onlyIter.isValid(), "next after that empty value stays invalid");

    BlockBuilder builder(4096);
    expect(builder.add(oneByte('a'), {}), "the first empty value is added");
    expect(builder.add(oneByte('c'), {1}), "a later live value is added");
    expect(builder.add(oneByte('e'), {}), "the last empty value is added");
    const Block block = builder.build();
    BlockIterator iter(&block);

    expect(iter.isValid() && sameBytes(iter.key(), oneByte('a')) && iter.value().empty(),
           "an empty value does not make the iterator invalid");
    iter.next();
    expect(iter.isValid() && sameBytes(iter.key(), oneByte('c')) && iter.value().size() == 1 &&
               iter.value()[0] == 1,
           "next moves past an empty value");
    iter.next();
    expect(iter.isValid() && sameBytes(iter.key(), oneByte('e')) && iter.value().empty(),
           "the last entry may also have an empty value");
    iter.seekToKey(oneByte('a'));
    expect(iter.isValid() && iter.value().empty(), "seeking an empty-value key keeps that value");
    iter.seekToKey(oneByte('b'));
    expect(sameBytes(iter.key(), oneByte('c')) && iter.value().size() == 1,
           "a key after an empty value stops on the next entry");
    iter.seekToKey(oneByte('d'));
    expect(sameBytes(iter.key(), oneByte('e')) && iter.value().empty(),
           "a key between entries can land on an empty value");
    iter.next();
    expect(!iter.isValid(), "next after the last empty value is invalid");
    iter.next();
    expect(!iter.isValid(), "another next after the empty value stays invalid");
}

void testSeekAcrossManyKeys() {
    BlockBuilder builder(1 << 20);
    for (unsigned number = 2; number <= 200; number += 2) {
        expect(builder.add(keyOf(number), oneByte(static_cast<uint8_t>(number))),
               "an even key is added");
    }
    const Block block = builder.build();
    BlockIterator iter(&block);

    iter.seekToKey(keyOf(101));
    expect(iter.isValid() && iter.key().size() == 2 && iter.key()[1] == 102,
           "a missing key stops on the following entry");
    iter.seekToKey(keyOf(200));
    expect(iter.key()[1] == 200 && iter.value().size() == 1 && iter.value()[0] == 200,
           "the last even key is found");
    iter.seekToKey(keyOf(1));
    expect(iter.key()[1] == 2, "a key smaller than every entry stops on the first");
    iter.seekToKey(keyOf(201));
    expect(!iter.isValid(), "a key larger than every entry is invalid");
}

} // namespace

int main() {
    testOrderedEntriesAndEmptyValue();
    testRejectedKeysLeaveBuilderUnchanged();
    testTargetSize();
    testEntryCountStopsAtOffsetLimit();
    testOffsetNearUint16Limit();
    testEmptyBlockAndIllegalInput();
    testIteratorReadsEntriesInOrder();
    testSeekToKeyAndSeekToLast();
    testByteOrderAndDecodedBlock();
    testKeyCopyValueViewAndIndependentCopy();
    testEmptyBlockIterator();
    testSingleEntryBlock();
    testEmptyValueEntry();
    testSeekAcrossManyKeys();

    if (gFailures != 0) {
        std::cerr << gFailures << " assertion(s) failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "block tests passed\n";
    return EXIT_SUCCESS;
}
