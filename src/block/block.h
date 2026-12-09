// block.h
// - Block的构成：
// Entry 部分：分成四部分:
// key_length(uint16类型，2B大小，范围0~65535)
// key
// value_length(uint16类型，2B大小，范围0~65535)
// value
// Offset 部分：uint16类型，范围0~65535
// Extra 部分：footer部分，用uint16计算总的entry数量。

#pragma once

#include <vector>
#include <cstdint>
#include <cstddef>

class BlockIterator;

class Block {
    // BlockIterator 是 Block 的友元类，可以访问 Block 的私有成员
    friend class BlockIterator;

  public:
    Block() = default;
    ~Block() = default;
    Block(const Block&) = default;
    Block& operator=(const Block&) = default;
    Block(Block&&) noexcept = default;
    Block& operator=(Block&&) noexcept = default;

    // build 把已经写好的数据区和偏移交过来。
    Block(std::vector<uint8_t> data, std::vector<uint16_t> offset);

    // 获取 entry 数量
    std::size_t getEntryNum() const noexcept;

    // 获取 Data Section 大小
    std::size_t data_size() const noexcept;

    // encode
    // 将 Block 编码。
    std::vector<uint8_t> encode() const;

    // decode
    // 给定一段编码数据，创建一个新的 Block。
    static Block decode(const std::vector<uint8_t>& data);

  private:
    // 放置entry的容器，uint8只是代表最小的单位，这个向量会一直向里面紧密地按次序顺序放入
    // 不必考虑是否单个key / value 是否超过或者跨越了 uint8 的小格子。
    std::vector<uint8_t> data_;

    // 存放offset的容器，每个位置依次是对应entry的开始的字节位置。
    // example: 第一个key-value 是 4(int16_t)-"abc"(std::string)
    // 那么第一个entry占用的长度是 2 + 2 + 2 + 3 = 9
    // 因此，offset[0] = 0, offset[1] = 9
    // offset_.size() 就是 num_entries_
    std::vector<uint16_t> offset_;
};
