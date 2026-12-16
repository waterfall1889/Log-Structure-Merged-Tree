#include "block/block.h"
#include "block/blockBuilder.h"
#include "block/blockIterator.h"

#include <atomic>
#include <cstdint>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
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

using Rows = std::vector<std::pair<std::vector<uint8_t>, std::vector<uint8_t>>>;

Rows scan(const Block& block) {
    BlockIterator iter(&block);
    Rows rows;
    while (iter.isValid()) {
        rows.emplace_back(copySpan(iter.key()), copySpan(iter.value()));
        iter.next();
    }
    return rows;
}

void testEncodeRoundTrip() {
    BlockBuilder builder(4096);
    CHECK(builder.isEmpty());
    CHECK(builder.add(bytes("ab"), bytes("z")));
    CHECK(builder.add(bytes("cd"), {}));
    CHECK(!builder.isEmpty());

    Block block = builder.build();
    CHECK(builder.isEmpty());
    CHECK(block.getEntryNum() == 2);
    CHECK(block.data_size() == 17);

    const std::vector<uint8_t> encoded = block.encode();
    const std::vector<uint8_t> expected = {0x00, 0x00, 0x00, 0x02, 'a',  'b',  0x00, 0x01,
                                           'z',  0x00, 0x00, 0x00, 0x02, 'c',  'd',  0x00,
                                           0x00, 0x00, 0x00, 0x00, 0x09, 0x00, 0x02};
    CHECK(encoded == expected);

    const Block decoded = Block::decode(encoded);
    CHECK(decoded.getEntryNum() == 2);
    CHECK(decoded.data_size() == block.data_size());
    CHECK(decoded.encode() == encoded);
    const Rows rows = scan(decoded);
    CHECK(rows.size() == 2);
    CHECK(rows[0].first == bytes("ab"));
    CHECK(rows[0].second == bytes("z"));
    CHECK(rows[1].first == bytes("cd"));
    CHECK(rows[1].second.empty());

    // Shared prefix round-trip: "mini-LSM" and "mini-something" share 5-byte prefix "mini-".
    BlockBuilder prefixBuilder(4096);
    CHECK(prefixBuilder.add(bytes("mini-LSM"), bytes("1")));
    CHECK(prefixBuilder.add(bytes("mini-something"), bytes("2")));
    const Block prefixBlock = prefixBuilder.build();
    CHECK(prefixBlock.data_size() == 31);
    const Block prefixDecoded = Block::decode(prefixBlock.encode());
    const Rows prefixRows = scan(prefixDecoded);
    CHECK(prefixRows.size() == 2);
    CHECK(prefixRows[0].first == bytes("mini-LSM"));
    CHECK(prefixRows[0].second == bytes("1"));
    CHECK(prefixRows[1].first == bytes("mini-something"));
    CHECK(prefixRows[1].second == bytes("2"));
}

void testBuilderRejectsAndKeepsEntries() {
    BlockBuilder builder(4096);
    CHECK(builder.add(bytes("b"), bytes("1")));
    CHECK(!builder.add({}, bytes("x")));
    CHECK(!builder.add(std::vector<uint8_t>(65536, 1), bytes("x")));
    CHECK(!builder.add(bytes("b"), bytes("2")));
    CHECK(!builder.add(bytes("a"), bytes("3")));
    CHECK(builder.add(std::vector<uint8_t>{0xff}, bytes("high")));

    const Block block = builder.build();
    const Rows rows = scan(block);
    CHECK(rows.size() == 2);
    CHECK(rows[0].first == bytes("b"));
    CHECK(rows[0].second == bytes("1"));
    CHECK(rows[1].first == std::vector<uint8_t>{0xff});
    CHECK(rows[1].second == bytes("high"));

    CHECK(builder.add(bytes("c"), bytes("4")));
    const Block again = builder.build();
    CHECK(scan(again).size() == 1);
    CHECK(scan(again)[0].first == bytes("c"));
}

void testTargetSize() {
    BlockBuilder builder(0);
    CHECK(builder.add(bytes("a"), bytes("too-big-for-target")));
    CHECK(!builder.add(bytes("b"), bytes("x")));
    const Block block = builder.build();
    const Rows rows = scan(block);
    CHECK(rows.size() == 1);
    CHECK(rows[0].first == bytes("a"));
    expectThrow<std::logic_error>([&] { (void)builder.build(); });
}

void testDecodeRejects() {
    expectThrow<std::invalid_argument>([] { (void)Block::decode({}); });
    expectThrow<std::invalid_argument>([] { (void)Block::decode({0x00}); });

    const Block empty = Block::decode({0x00, 0x00});
    CHECK(empty.getEntryNum() == 0);
    CHECK(empty.data_size() == 0);
    CHECK(empty.encode() == std::vector<uint8_t>({0x00, 0x00}));

    expectThrow<std::invalid_argument>([] { (void)Block::decode({0x01, 0x00, 0x00}); });
    expectThrow<std::invalid_argument>(
        [] { (void)Block::decode({0x00, 0x05, 0x00, 0x00, 0x00, 0x01}); });
    expectThrow<std::invalid_argument>(
        [] { (void)Block::decode({0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01}); });
    expectThrow<std::invalid_argument>([] {
        (void)Block::decode({0x00, 0x01, 0x61, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02});
    });
    expectThrow<std::invalid_argument>(
        [] { (void)Block::decode({0x00, 0x00, 0x01, 0x61, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01}); });
    // First key has non-zero overlap length.
    expectThrow<std::invalid_argument>([] {
        (void)Block::decode({0x00, 0x01, 0x00, 0x01, 'a', 0x00, 0x00, 0x00, 0x00, 0x00, 0x01});
    });
    // Second key overlap length exceeds first key length.
    expectThrow<std::invalid_argument>([] {
        (void)Block::decode({0x00, 0x00, 0x00, 0x01, 'a',  0x00, 0x00, 0x00, 0x02, 0x00,
                             0x01, 'b',  0x00, 0x00, 0x00, 0x00, 0x00, 0x07, 0x00, 0x02});
    });
}

void testIteratorSeek() {
    expectThrow<std::invalid_argument>([] { BlockIterator(nullptr); });

    BlockBuilder builder(4096);
    CHECK(builder.add(std::vector<uint8_t>{0x00}, bytes("a")));
    CHECK(builder.add(std::vector<uint8_t>{0x80}, bytes("b")));
    CHECK(builder.add(std::vector<uint8_t>{0xff}, {}));
    const Block block = builder.build();

    BlockIterator iter(&block);
    CHECK(iter.isValid());
    CHECK(copySpan(iter.key()) == std::vector<uint8_t>{0x00});
    iter.seekToLast();
    CHECK(copySpan(iter.key()) == std::vector<uint8_t>{0xff});
    CHECK(copySpan(iter.value()).empty());
    iter.next();
    CHECK(!iter.isValid());
    iter.next();
    CHECK(!iter.isValid());
    expectThrow<std::out_of_range>([&] { (void)iter.key(); });
    expectThrow<std::out_of_range>([&] { (void)iter.value(); });

    iter.seekToKey(std::vector<uint8_t>{0x7f});
    CHECK(copySpan(iter.key()) == std::vector<uint8_t>{0x80});
    CHECK(copySpan(iter.value()) == bytes("b"));
    iter.seekToKey(std::vector<uint8_t>{0xff});
    CHECK(iter.isValid());
    iter.seekToKey(std::vector<uint8_t>{0xff, 0x00});
    CHECK(!iter.isValid());
    iter.seekToFirst();
    CHECK(copySpan(iter.key()) == std::vector<uint8_t>{0x00});

    const Block empty = Block::decode({0x00, 0x00});
    BlockIterator emptyIter(&empty);
    CHECK(!emptyIter.isValid());
    emptyIter.seekToLast();
    CHECK(!emptyIter.isValid());
    emptyIter.seekToKey(bytes("a"));
    CHECK(!emptyIter.isValid());
}

void testIteratorThreads() {
    BlockBuilder builder(4096);
    CHECK(builder.add(bytes("a"), bytes("va")));
    CHECK(builder.add(bytes("m"), bytes("vm")));
    CHECK(builder.add(bytes("z"), bytes("vz")));
    const Block block = builder.build();
    const Rows expected = scan(block);

    std::atomic<int> errors{0};
    std::vector<std::thread> threads;
    for (int threadId = 0; threadId < 4; ++threadId) {
        threads.emplace_back([&, threadId] {
            try {
                BlockIterator iter(&block);
                if (threadId % 2 == 0) {
                    iter.seekToKey(bytes("m"));
                    if (copySpan(iter.key()) != bytes("m")) {
                        errors.fetch_add(1, std::memory_order_relaxed);
                    }
                }
                const Rows rows = [&] {
                    if (threadId % 2 == 0) {
                        iter.seekToFirst();
                    }
                    Rows scanned;
                    while (iter.isValid()) {
                        scanned.emplace_back(copySpan(iter.key()), copySpan(iter.value()));
                        iter.next();
                    }
                    return scanned;
                }();
                if (rows != expected) {
                    errors.fetch_add(1, std::memory_order_relaxed);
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
    run("block encode", testEncodeRoundTrip);
    run("block builder rejects", testBuilderRejectsAndKeepsEntries);
    run("block target size", testTargetSize);
    run("block decode rejects", testDecodeRejects);
    run("block iterator", testIteratorSeek);
    run("block iterator threads", testIteratorThreads);
    return gFailed == 0 ? 0 : 1;
}
