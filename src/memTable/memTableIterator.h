// memTableIterator.h
// 构造时复制 scan 的区间。之后不再碰跳表。空值墓碑留在结果里。

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

class MemTableIterator {
  public:
    explicit MemTableIterator(
        std::vector<std::pair<std::vector<uint8_t>, std::vector<uint8_t>>> entries);

    ~MemTableIterator() = default;
    MemTableIterator(const MemTableIterator&) = delete;
    MemTableIterator& operator=(const MemTableIterator&) = delete;
    MemTableIterator(MemTableIterator&& other) noexcept;
    MemTableIterator& operator=(MemTableIterator&& other) noexcept;

    bool isValid() const noexcept;
    std::span<const uint8_t> key() const;
    std::span<const uint8_t> value() const;
    void next();
    std::size_t numActiveIterators() const noexcept;

  private:
    std::vector<std::pair<std::vector<uint8_t>, std::vector<uint8_t>>> entries_;
    std::size_t idx_{0};
};
