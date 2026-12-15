#include "iterators/fusedIterator.h"
#include "iterators/mergeIterator.h"
#include "iterators/twoMergeIterator.h"
#include "memTable/memTable.h"
#include "memTable/memTableIterator.h"
#include "sst/blockCache.h"
#include "sst/sst.h"
#include "sst/sstBuilder.h"
#include "sst/sstIterator.h"

#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <iostream>
#include <memory>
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
    return gFailed == 0 ? 0 : 1;
}
