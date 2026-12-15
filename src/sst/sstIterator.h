// sstIterator.h
// 一次只拿住当前这一块。走到下一块时再从 SSTable 读取。
// 当前键和值来自块内的 BlockIterator。

#pragma once

#include "block/block.h"
#include "block/blockIterator.h"
#include "sst/sst.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>

class SSTableIterator {
  public:
    // 绑定一张表，并定位到第一条。table 为空时抛出 invalid_argument。
    explicit SSTableIterator(std::shared_ptr<const SSTable> table);

    ~SSTableIterator() = default;
    SSTableIterator(const SSTableIterator&) = default;
    SSTableIterator& operator=(const SSTableIterator&) = default;
    SSTableIterator(SSTableIterator&& other) noexcept;
    SSTableIterator& operator=(SSTableIterator&& other) noexcept;

    // 定位到整张表的第一条。
    static SSTableIterator createAndSeekToFirst(std::shared_ptr<const SSTable> table);

    // 定位到第一个大于等于 key 的条目。没有这样的条目时迭代器无效。
    static SSTableIterator createAndSeekToKey(std::shared_ptr<const SSTable> table,
                                              std::span<const uint8_t> key);

    // 当前是否停在一条记录上。
    bool isValid() const noexcept;

    // 当前键。无效时抛出 out_of_range。
    std::span<const uint8_t> key() const;

    // 当前值。无效时抛出 out_of_range。空值返回空 span。
    std::span<const uint8_t> value() const;

    // 定位到第一块的第一条。
    void seekToFirst();

    // 用块的首键二分，再在块内查找。块内越过末尾时进入下一块的第一条。
    void seekToKey(std::span<const uint8_t> key);

    // 前进一条。当前块读完后加载下一块。已经无效时不动。
    void next();

    // 未移走时恒为 1。移走后表指针为空，返回 0。
    std::size_t numActiveIterators() const noexcept;

  private:
    // 读取第 idx 块，并让块迭代器停在它的第一条。
    void loadBlock(uint32_t block_index);

    // 整张表。数据块不在这里展开。
    std::shared_ptr<const SSTable> table_;

    // 当前块的下标。
    uint32_t block_idx_;

    // 当前这一块。换块时替换，不保留其他块。
    std::shared_ptr<const Block> current_block_;

    // 当前块的游标。整张表越过最后一条后为空。
    std::optional<BlockIterator> block_iter_;
};
