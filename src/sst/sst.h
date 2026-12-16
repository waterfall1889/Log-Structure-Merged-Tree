// sst.h
// 一个 SST 对应一个只读文件。元数据留在内存，数据块留在磁盘，按块号读取。
// 多字节整数使用大端序。

#pragma once

#include "sst/blockCache.h"
#include "sst/bloom.h"

#include <cstdint>
#include <fstream>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

class Block;

struct SSTableMeta {
    // 该数据块在 SST 文件中的起始偏移。
    uint32_t offset;

    // 该数据块的第一个键。
    std::vector<uint8_t> first_key;

    // 该数据块的最后一个键。
    std::vector<uint8_t> last_key;
};

class FileObject {
  public:
    FileObject(const FileObject&) = delete;
    FileObject& operator=(const FileObject&) = delete;
    FileObject(FileObject&&) noexcept = default;
    FileObject& operator=(FileObject&&) noexcept = default;
    ~FileObject() = default;

    // 以只读二进制方式打开文件。打不开时抛出 runtime_error。
    static FileObject open(const std::string& path);

    // 从 offset 读取 length 字节。越界抛出 out_of_range，读取失败抛出 runtime_error。
    std::vector<uint8_t> read(uint64_t offset, std::size_t length) const;

    // 文件总字节数。
    uint64_t size() const noexcept;

  private:
    FileObject(std::string path, uint64_t size, std::ifstream file);

    // SST 文件路径。
    std::string path_;

    // 打开时记下的文件大小。
    uint64_t size_;

    // 只读文件流。read 会移动读位置，因此是 mutable。
    mutable std::ifstream file_;

    // 保护 file_ 的读位置。mutex 不能移动，所以用 unique_ptr 持有。
    mutable std::unique_ptr<std::mutex> mutex_;
};

class SSTable {
  public:
    SSTable(const SSTable&) = delete;
    SSTable& operator=(const SSTable&) = delete;
    SSTable(SSTable&&) noexcept = default;
    SSTable& operator=(SSTable&&) noexcept = default;
    ~SSTable() = default;

    // 打开 SST。只读取元数据区，不读取数据块。id 不写入文件。
    // blockCache 为空时，读块直接解码，不进入缓存。
    static SSTable open(const std::string& path, uint32_t id = 0,
                        std::shared_ptr<BlockCache> blockCache = nullptr);

    // 把元数据数组编码成字节。不含文件末尾的 4 字节起点。大端序。
    static std::vector<uint8_t> encode(const std::vector<SSTableMeta>& metas);

    // 把元数据字节解码成数组。格式不完整时抛出 invalid_argument。
    static std::vector<SSTableMeta> decode(const std::vector<uint8_t>& data);

    // 按块号解码一个数据块。下标越界抛出 out_of_range。不经过缓存。
    std::shared_ptr<const Block> readBlock(uint32_t block_index) const;

    // 有缓存时按 (sst_id, block_index) 复用已解码的块，否则与 readBlock 相同。
    std::shared_ptr<const Block> readBlockCached(uint32_t block_index) const;

    // 找到最后一个 first_key <= key 的块。键小于第一块时返回 0。
    uint32_t findBlockIdx(std::span<const uint8_t> key) const;

    // 数据块数量。
    std::size_t numOfBlocks() const noexcept;

    // 整张表的最小键。
    std::span<const uint8_t> firstKey() const noexcept;

    // 整张表的最大键。
    std::span<const uint8_t> lastKey() const noexcept;

    // 调用者传入的表编号。
    uint32_t sstId() const noexcept;

    // 文件总字节数。
    uint64_t fileSize() const noexcept;

    // 整张表对应的布隆过滤器（打开时常驻内存）。
    const Bloom& bloom() const noexcept;

    // 点查过滤：返回 false 表示键一定不在该 SST 中。
    bool mayContain(std::span<const uint8_t> key) const noexcept;
    bool mayContainHash(uint32_t keyHash) const noexcept;

  private:
    SSTable(FileObject file, std::vector<SSTableMeta> meta, uint32_t metaOffset, uint32_t id,
            std::shared_ptr<BlockCache> blockCache, Bloom bloom);

    // 只读文件。数据块从这里按偏移读取。
    FileObject file_;

    // 全部块的元数据，打开后一直留在内存。
    std::vector<SSTableMeta> meta_data_;

    // 元数据区在文件中的起点，也是最后一个数据块的结束位置。
    uint32_t meta_data_block_offset_;

    // 表编号。缓存用来区分不同 SST 的同一块下标。
    uint32_t sst_id_;

    // 为空表示每次读块都直接解码。
    std::shared_ptr<BlockCache> block_cache_;

    // 打开时解码常驻内存的布隆过滤器。
    Bloom bloom_;
};
