// bloom.h
// SSTable 专用的布隆过滤器。允许极低概率假阳性，绝不允许假阴性。
// 编码格式：[filter 位数组 | k (1 字节)]。

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

class Bloom {
  public:
    Bloom(std::vector<uint8_t> filter, uint8_t k);

    // 确定性 32 位哈希（MurmurHash3_x86_32），保证写盘与读盘哈希一致。
    static uint32_t hashKey(std::span<const uint8_t> key) noexcept;

    // 按目标假阳性率计算每个键所需的比特数。falsePositiveRate 必须在 (0, 1) 内。
    static std::size_t bloomBitsPerKey(std::size_t entries, double falsePositiveRate);

    // 从一组 32 位键哈希构建布隆过滤器。
    static Bloom buildFromKeyHashes(std::span<const uint32_t> keyHashes, std::size_t bitsPerKey);

    // 编码为字节数组：[filter | k]。
    std::vector<uint8_t> encode() const;

    // 从字节数组解码。长度不足时抛出 invalid_argument。
    static Bloom decode(std::span<const uint8_t> data);

    // 返回 false 表示键一定不在集合中；返回 true 表示可能存在。
    bool mayContain(uint32_t hash) const noexcept;

    const std::vector<uint8_t>& filter() const noexcept;
    uint8_t numProbes() const noexcept;

  private:
    std::vector<uint8_t> filter_;
    uint8_t k_;
};
