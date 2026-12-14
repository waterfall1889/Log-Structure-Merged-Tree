// memTable.h
// 一张内存表。键和值都是字节，空值是墓碑。
// approximate_size_ 只增不减，覆写也计入。读写用这张表自己的 shared_mutex。

#pragma once

#include "common/bound.h"
#include "memTable/memTableIterator.h"
#include "skiplist/skiplist.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <span>

class SSTBuilder;

class MemTable {
  public:
    explicit MemTable(uint32_t id);
    ~MemTable() = default;

    MemTable(const MemTable&) = delete;
    MemTable& operator=(const MemTable&) = delete;
    MemTable(MemTable&&) = delete;
    MemTable& operator=(MemTable&&) = delete;

    static std::shared_ptr<MemTable> create(uint32_t id);

    // 空键抛 invalid_argument。空值是墓碑，允许写入。
    void put(std::span<const uint8_t> key, std::span<const uint8_t> value);

    // 未命中返回 nullopt。命中墓碑时 optional 里是空 vector。
    std::optional<std::vector<uint8_t>> get(std::span<const uint8_t> key) const;

    // 持共享锁复制区间，放锁后再把快照交给迭代器。
    MemTableIterator scan(const Bound& lower, const Bound& upper) const;

    // 按字节序把整张表写入 builder，墓碑原样保留。add 失败抛 runtime_error。
    void flush(SSTBuilder& builder) const;

    uint32_t id() const noexcept;
    std::size_t approximateSize() const noexcept;
    bool isEmpty() const;

  private:
    void addApproximateSize(std::size_t delta) noexcept;

    uint32_t id_;
    SkipList map_;
    mutable std::shared_mutex rw_mutex_;
    std::atomic<std::size_t> approximate_size_{0};
};
