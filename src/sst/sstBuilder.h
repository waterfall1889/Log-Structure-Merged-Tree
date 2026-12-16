// sstBuilder.h
// 把已经排好序的键值收成一个 SST 文件。
// 封好的数据块先放在 data_ 里。build 写入路径后，由 SSTable 重新打开，只把元数据留在内存。

#pragma once

#include "block/blockBuilder.h"
#include "sst/sst.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class SSTBuilder {
  public:
    // 用块大小构造。这个大小原样交给内部的 BlockBuilder。
    explicit SSTBuilder(std::size_t block_size);

    // Destructor
    ~SSTBuilder() = default;

    // 禁止拷贝。正在写的块不能被两份 Builder 同时持有。
    SSTBuilder(const SSTBuilder&) = delete;

    // 禁止拷贝赋值。
    SSTBuilder& operator=(const SSTBuilder&) = delete;

    // 禁止移动。内部的 BlockBuilder 不能移动。
    SSTBuilder(SSTBuilder&&) = delete;

    // 禁止移动赋值。
    SSTBuilder& operator=(SSTBuilder&&) = delete;

    // 写入一条。值是字节，空值原样保留。
    // 键必须严格大于上一个已经收下的键。
    // 当前块放不下时先封块，再写入新块。
    // 空键、超长或顺序不对时返回 false，已有内容不变。
    bool add(const std::vector<uint8_t>& key, const std::vector<uint8_t>& value);

    // 已经封口的数据块一共多少字节。不含正在写的块，不含元数据。
    std::size_t estimatedSize() const noexcept;

    // 封住最后一块，编码元数据数组、元数据起点、布隆过滤器与布隆过滤器起点。
    // 整段写入 path，并返回按这个路径打开的 SSTable。
    // 一块都没有时抛异常。调用后不能再 add。
    SSTable build(const std::string& path, uint32_t id = 0,
                  std::shared_ptr<BlockCache> blockCache = nullptr);

  private:
    // 把当前块编码后接到 data_ 末尾，并记下它的起点、首键和尾键。
    // 当前块是空的时什么也不做。add 和 build 都从这里封块。
    void finishBlock();

    // 传给 BlockBuilder 的目标块大小。
    std::size_t block_size_;

    // 正在写、还没封口的那一块。
    BlockBuilder builder_;

    // 当前块的第一个键。当前块为空时无效。
    std::vector<uint8_t> first_key_;

    // 当前块的最后一个键。当前块为空时无效。
    std::vector<uint8_t> last_key_;

    // 已经封口的数据块。每块是 Block::encode() 的结果，按写入顺序首尾相接。
    std::vector<uint8_t> data_;

    // 每个已封口块的起点、首键和尾键。顺序与 data_ 里的块一致。
    std::vector<SSTableMeta> metas_;

    // 已收下所有键的 32 位哈希，build 时用来生成布隆过滤器。
    std::vector<uint32_t> key_hashes_;

    // build 成功后为 true。之后不能再写入或再次 build。
    bool built_;
};
