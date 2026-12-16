// sst.cpp

#include "sst/sst.h"

#include "block/block.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace {

void sstAppendU16(std::vector<uint8_t>& data, uint16_t value) {
    data.push_back(static_cast<uint8_t>(value >> 8));
    data.push_back(static_cast<uint8_t>(value & 0xff));
}

void sstAppendU32(std::vector<uint8_t>& data, uint32_t value) {
    data.push_back(static_cast<uint8_t>(value >> 24));
    data.push_back(static_cast<uint8_t>(value >> 16));
    data.push_back(static_cast<uint8_t>(value >> 8));
    data.push_back(static_cast<uint8_t>(value));
}

uint16_t sstReadU16(const std::vector<uint8_t>& data, std::size_t& position) {
    if (data.size() - position < 2) {
        throw std::invalid_argument("sst metadata is truncated");
    }
    const uint16_t value =
        static_cast<uint16_t>((static_cast<uint16_t>(data[position]) << 8) | data[position + 1]);
    position += 2;
    return value;
}

uint32_t sstReadU32(const std::vector<uint8_t>& data, std::size_t& position) {
    if (data.size() - position < 4) {
        throw std::invalid_argument("sst metadata is truncated");
    }
    const uint32_t value = (static_cast<uint32_t>(data[position]) << 24) |
                           (static_cast<uint32_t>(data[position + 1]) << 16) |
                           (static_cast<uint32_t>(data[position + 2]) << 8) |
                           static_cast<uint32_t>(data[position + 3]);
    position += 4;
    return value;
}

std::vector<uint8_t> sstReadBytes(const std::vector<uint8_t>& data, std::size_t& position,
                                  std::size_t length) {
    if (length > data.size() - position) {
        throw std::invalid_argument("sst metadata is truncated");
    }
    std::vector<uint8_t> bytes(data.begin() + static_cast<std::ptrdiff_t>(position),
                               data.begin() + static_cast<std::ptrdiff_t>(position + length));
    position += length;
    return bytes;
}

bool sstKeyLess(const std::vector<uint8_t>& left, const std::vector<uint8_t>& right) {
    return std::lexicographical_compare(left.begin(), left.end(), right.begin(), right.end());
}

} // namespace

FileObject::FileObject(std::string path, uint64_t size, std::ifstream file)
    : path_(std::move(path)), size_(size), file_(std::move(file)),
      mutex_(std::make_unique<std::mutex>()) {}

FileObject FileObject::open(const std::string& path) {
    std::ifstream input(path, std::ios::binary | std::ios::in);
    if (!input) {
        throw std::runtime_error("failed to open sst file");
    }
    input.seekg(0, std::ios::end);
    const std::streampos end = input.tellg();
    if (end < 0) {
        throw std::runtime_error("failed to read sst file size");
    }
    input.seekg(0);
    if (!input) {
        throw std::runtime_error("failed to rewind sst file");
    }
    return FileObject(path, static_cast<uint64_t>(end), std::move(input));
}

std::vector<uint8_t> FileObject::read(uint64_t offset, std::size_t length) const {
    if (length > size_ || offset > size_ - length) {
        throw std::out_of_range("sst read is out of range");
    }
    std::lock_guard<std::mutex> lock(*mutex_);
    if (length == 0) {
        return {};
    }
    file_.clear();
    file_.seekg(static_cast<std::streamoff>(offset));
    std::vector<uint8_t> buffer(length);
    file_.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(length));
    if (!file_ || file_.gcount() != static_cast<std::streamsize>(length)) {
        throw std::runtime_error("failed to read sst file");
    }
    return buffer;
}

uint64_t FileObject::size() const noexcept {
    return size_;
}

SSTable::SSTable(FileObject file, std::vector<SSTableMeta> meta, uint32_t metaOffset, uint32_t id,
                 std::shared_ptr<BlockCache> blockCache, Bloom bloom)
    : file_(std::move(file)), meta_data_(std::move(meta)), meta_data_block_offset_(metaOffset),
      sst_id_(id), block_cache_(std::move(blockCache)), bloom_(std::move(bloom)) {}

SSTable SSTable::open(const std::string& path, uint32_t id,
                      std::shared_ptr<BlockCache> blockCache) {
    FileObject file = FileObject::open(path);
    if (file.size() < 8) {
        throw std::invalid_argument("sst file is truncated");
    }
    const std::vector<uint8_t> bloomTail = file.read(file.size() - 4, 4);
    std::size_t bloomTailPos = 0;
    const uint32_t bloomOffset = sstReadU32(bloomTail, bloomTailPos);
    if (static_cast<uint64_t>(bloomOffset) < 4 ||
        static_cast<uint64_t>(bloomOffset) > file.size() - 4) {
        throw std::invalid_argument("sst bloom filter offset is out of range");
    }
    const auto bloomLength = static_cast<std::size_t>(file.size() - 4 - bloomOffset);
    const std::vector<uint8_t> bloomBytes = file.read(bloomOffset, bloomLength);
    Bloom bloom = Bloom::decode(bloomBytes);

    const std::vector<uint8_t> metaTail = file.read(static_cast<uint64_t>(bloomOffset) - 4, 4);
    std::size_t metaTailPos = 0;
    const uint32_t metaOffset = sstReadU32(metaTail, metaTailPos);
    if (static_cast<uint64_t>(metaOffset) > static_cast<uint64_t>(bloomOffset) - 4) {
        throw std::invalid_argument("sst metadata offset is out of range");
    }
    const auto metaLength =
        static_cast<std::size_t>(static_cast<uint64_t>(bloomOffset) - 4 - metaOffset);
    const std::vector<uint8_t> metaBytes = file.read(metaOffset, metaLength);
    std::vector<SSTableMeta> metas = decode(metaBytes);
    if (metas.empty() || metas.front().offset != 0) {
        throw std::invalid_argument("sst metadata does not start at the first block");
    }
    for (std::size_t index = 0; index < metas.size(); ++index) {
        const uint64_t start = metas[index].offset;
        const uint64_t end = index + 1 < metas.size() ? metas[index + 1].offset : metaOffset;
        if (end > metaOffset || start >= end) {
            throw std::invalid_argument("sst block offset exceeds the data section");
        }
    }
    return SSTable(std::move(file), std::move(metas), metaOffset, id, std::move(blockCache),
                   std::move(bloom));
}

std::vector<uint8_t> SSTable::encode(const std::vector<SSTableMeta>& metas) {
    if (metas.size() > std::numeric_limits<uint32_t>::max()) {
        throw std::invalid_argument("too many sst blocks");
    }
    std::vector<uint8_t> encoded;
    sstAppendU32(encoded, static_cast<uint32_t>(metas.size()));
    for (const SSTableMeta& meta : metas) {
        if (meta.first_key.empty() || meta.last_key.empty() ||
            meta.first_key.size() > std::numeric_limits<uint16_t>::max() ||
            meta.last_key.size() > std::numeric_limits<uint16_t>::max()) {
            throw std::invalid_argument("sst key cannot be encoded");
        }
        sstAppendU32(encoded, meta.offset);
        sstAppendU16(encoded, static_cast<uint16_t>(meta.first_key.size()));
        encoded.insert(encoded.end(), meta.first_key.begin(), meta.first_key.end());
        sstAppendU16(encoded, static_cast<uint16_t>(meta.last_key.size()));
        encoded.insert(encoded.end(), meta.last_key.begin(), meta.last_key.end());
    }
    return encoded;
}

std::vector<SSTableMeta> SSTable::decode(const std::vector<uint8_t>& data) {
    if (data.size() < 4) {
        throw std::invalid_argument("sst metadata is truncated");
    }
    std::size_t position = 0;
    const uint32_t numBlocks = sstReadU32(data, position);
    constexpr std::size_t kMinEntrySize = 4 + 2 + 2;
    if (static_cast<std::size_t>(numBlocks) > (data.size() - position) / kMinEntrySize) {
        throw std::invalid_argument("sst block count exceeds metadata");
    }

    std::vector<SSTableMeta> metas;
    metas.reserve(numBlocks);
    for (uint32_t index = 0; index < numBlocks; ++index) {
        SSTableMeta meta;
        meta.offset = sstReadU32(data, position);
        const uint16_t firstLength = sstReadU16(data, position);
        meta.first_key = sstReadBytes(data, position, firstLength);
        if (meta.first_key.empty()) {
            throw std::invalid_argument("sst first key is empty");
        }
        const uint16_t lastLength = sstReadU16(data, position);
        meta.last_key = sstReadBytes(data, position, lastLength);
        if (meta.last_key.empty()) {
            throw std::invalid_argument("sst last key is empty");
        }
        if (sstKeyLess(meta.last_key, meta.first_key)) {
            throw std::invalid_argument("sst block keys are out of order");
        }
        if (!metas.empty()) {
            if (!(metas.back().offset < meta.offset)) {
                throw std::invalid_argument("sst block offsets are not increasing");
            }
            if (!sstKeyLess(metas.back().last_key, meta.first_key)) {
                throw std::invalid_argument("sst block key ranges overlap");
            }
        }
        metas.push_back(std::move(meta));
    }
    if (position != data.size()) {
        throw std::invalid_argument("sst metadata has trailing bytes");
    }
    return metas;
}

std::shared_ptr<const Block> SSTable::readBlock(uint32_t block_index) const {
    if (block_index >= meta_data_.size()) {
        throw std::out_of_range("sst block index is out of range");
    }
    const uint32_t start = meta_data_[block_index].offset;
    const uint32_t end = block_index + 1 < meta_data_.size() ? meta_data_[block_index + 1].offset
                                                             : meta_data_block_offset_;
    return std::make_shared<const Block>(Block::decode(file_.read(start, end - start)));
}

std::shared_ptr<const Block> SSTable::readBlockCached(uint32_t block_index) const {
    if (block_cache_ != nullptr) {
        return block_cache_->getOrInsert(sst_id_, block_index,
                                         [this, block_index]() { return readBlock(block_index); });
    }
    return readBlock(block_index);
}

uint32_t SSTable::findBlockIdx(std::span<const uint8_t> key) const {
    const auto it = std::upper_bound(meta_data_.begin(), meta_data_.end(), key,
                                     [](std::span<const uint8_t> probe, const SSTableMeta& meta) {
                                         return std::lexicographical_compare(
                                             probe.begin(), probe.end(), meta.first_key.begin(),
                                             meta.first_key.end());
                                     });
    if (it == meta_data_.begin()) {
        return 0;
    }
    return static_cast<uint32_t>(std::distance(meta_data_.begin(), it) - 1);
}

std::size_t SSTable::numOfBlocks() const noexcept {
    return meta_data_.size();
}

std::span<const uint8_t> SSTable::firstKey() const noexcept {
    return meta_data_.front().first_key;
}

std::span<const uint8_t> SSTable::lastKey() const noexcept {
    return meta_data_.back().last_key;
}

uint32_t SSTable::sstId() const noexcept {
    return sst_id_;
}

uint64_t SSTable::fileSize() const noexcept {
    return file_.size();
}

const Bloom& SSTable::bloom() const noexcept {
    return bloom_;
}

bool SSTable::mayContain(std::span<const uint8_t> key) const noexcept {
    return bloom_.mayContain(Bloom::hashKey(key));
}

bool SSTable::mayContainHash(uint32_t keyHash) const noexcept {
    return bloom_.mayContain(keyHash);
}
