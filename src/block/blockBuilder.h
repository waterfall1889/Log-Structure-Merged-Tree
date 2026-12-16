// blockBuilder.h
// 按 target_size 追加已经排好序的键值。
// build 把数据区和偏移交给 Block。键和值都是字节，空值原样保留。

#pragma once

#include "block.h"

#include <cstddef>
#include <cstdint>
#include <vector>

class BlockBuilder {
  public:
    explicit BlockBuilder(std::size_t target_size);
    ~BlockBuilder() = default;

    BlockBuilder(const BlockBuilder&) = delete;
    BlockBuilder& operator=(const BlockBuilder&) = delete;
    BlockBuilder(BlockBuilder&&) = delete;
    BlockBuilder& operator=(BlockBuilder&&) = delete;

    // 写入一条。放不下、空键、超长、顺序不对，或条目数已经达到 65535 时返回 false，已有内容不变。
    bool add(const std::vector<uint8_t>& key, const std::vector<uint8_t>& value);

    bool isEmpty() const noexcept;

    // 交出数据区和偏移。空块不能 build。
    Block build();

  private:
    std::size_t target_size_;
    std::vector<uint8_t> data_;
    std::vector<uint16_t> offset_;
    std::vector<uint8_t> first_key_;
    std::vector<uint8_t> last_key_;

    // 数据区字节数 + 每个偏移 2 字节 + 结尾条目数 2 字节。
    std::size_t estimatedSize() const;
};
