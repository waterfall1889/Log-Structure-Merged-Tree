// blockIterator.h
// Iterator 不需要重新保存一份完整的 KV 数据，也不需要重新解析整个 Block
// 用于遍历 Block
// Iterator 不拥有 Block，Block 的生命周期必须长于 Iterator。
// 大端法

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>
#include <span>

class Block;

class BlockIterator {
  public:
    BlockIterator(const Block* block);

    ~BlockIterator() = default;

    // 拷贝构造和赋值
    BlockIterator(const BlockIterator&) = default;
    BlockIterator& operator=(const BlockIterator&) = default;
    BlockIterator(BlockIterator&&) = default;
    BlockIterator& operator=(BlockIterator&&) = default;

    // 判断 Iterator 是否有效
    bool isValid() const noexcept;

    // 当前键指向内部副本。当前值指向块内 [value_start_, value_end_)。
    std::span<const uint8_t> key() const;
    std::span<const uint8_t> value() const;

    // 移动到下一个 Entry。走到块尾时当前键为空。
    void next();

    // 定位到第一个 Entry
    void seekToFirst();

    // 定位到第一个大于等于 key 的条目。没有这样的条目时，当前键为空。
    void seekToKey(std::span<const uint8_t> key);

    // 定位到最后一个 Entry
    void seekToLast();

  private:
    // 指向当前 Block 的指针
    const Block* block_;

    // 当前遍历到的索引（当前 Entry 在 Offset 数组中的下标。）
    std::size_t index_;

    // 当前块的第一条完整键，用于前缀解压还原其他条目的键。
    std::vector<uint8_t> first_key_;

    // 当前键的副本。块尾或找不到下界时为空。
    std::vector<uint8_t> key_;

    // 当前值在数据区中的起止位置，不保存值的字节副本。配合span使用，避免拷贝。
    std::size_t value_start_;
    std::size_t value_end_;

    // 工具函数。按 index_ 读取当前条目：复制键，并记下值的起止位置。
    void loadCurrentEntry();
};
