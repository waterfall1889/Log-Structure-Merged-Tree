// sstBuilder.cpp

#include "sst/sstBuilder.h"

#include "block/block.h"
#include "sst/bloom.h"

#include <fstream>
#include <limits>
#include <stdexcept>
#include <utility>

namespace {

void sstBuilderAppendU32(std::vector<uint8_t>& data, uint32_t value) {
    data.push_back(static_cast<uint8_t>(value >> 24));
    data.push_back(static_cast<uint8_t>(value >> 16));
    data.push_back(static_cast<uint8_t>(value >> 8));
    data.push_back(static_cast<uint8_t>(value));
}

} // namespace

SSTBuilder::SSTBuilder(std::size_t block_size)
    : block_size_(block_size), builder_(block_size), built_(false) {}

bool SSTBuilder::add(const std::vector<uint8_t>& key, const std::vector<uint8_t>& value) {
    if (built_) {
        throw std::logic_error("sst builder is already built");
    }
    constexpr auto kMaxU16 = std::numeric_limits<uint16_t>::max();
    if (key.empty() || key.size() > kMaxU16 || value.size() > kMaxU16) {
        return false;
    }
    if (!builder_.isEmpty()) {
        if (!(last_key_ < key)) {
            return false;
        }
    } else if (!metas_.empty() && !(metas_.back().last_key < key)) {
        return false;
    }

    if (builder_.isEmpty()) {
        first_key_ = key;
    }
    if (builder_.add(key, value)) {
        last_key_ = key;
        key_hashes_.push_back(Bloom::hashKey(key));
        return true;
    }

    finishBlock();
    first_key_ = key;
    if (!builder_.add(key, value)) {
        throw std::logic_error("entry should fit in a fresh block");
    }
    last_key_ = key;
    key_hashes_.push_back(Bloom::hashKey(key));
    return true;
}

void SSTBuilder::finishBlock() {
    if (builder_.isEmpty()) {
        return;
    }
    if (data_.size() > std::numeric_limits<uint32_t>::max()) {
        throw std::runtime_error("sst data section exceeds uint32_t");
    }
    const auto offset = static_cast<uint32_t>(data_.size());
    Block block = builder_.build();
    const std::vector<uint8_t> encoded = block.encode();
    data_.insert(data_.end(), encoded.begin(), encoded.end());
    metas_.push_back(SSTableMeta{offset, std::move(first_key_), std::move(last_key_)});
}

std::size_t SSTBuilder::estimatedSize() const noexcept {
    return data_.size();
}

SSTable SSTBuilder::build(const std::string& path, uint32_t id,
                          std::shared_ptr<BlockCache> blockCache) {
    if (built_) {
        throw std::logic_error("sst builder is already built");
    }
    finishBlock();
    if (metas_.empty()) {
        throw std::logic_error("cannot build empty SSTable");
    }
    if (data_.size() > std::numeric_limits<uint32_t>::max()) {
        throw std::runtime_error("sst data section exceeds uint32_t");
    }
    const auto metaOffset = static_cast<uint32_t>(data_.size());
    const std::vector<uint8_t> metaBytes = SSTable::encode(metas_);
    data_.insert(data_.end(), metaBytes.begin(), metaBytes.end());
    sstBuilderAppendU32(data_, metaOffset);

    if (data_.size() > std::numeric_limits<uint32_t>::max()) {
        throw std::runtime_error("sst section exceeds uint32_t");
    }
    const auto bloomOffset = static_cast<uint32_t>(data_.size());
    const std::size_t bitsPerKey = Bloom::bloomBitsPerKey(key_hashes_.size(), 0.01);
    const Bloom bloom = Bloom::buildFromKeyHashes(key_hashes_, bitsPerKey);
    const std::vector<uint8_t> bloomBytes = bloom.encode();
    data_.insert(data_.end(), bloomBytes.begin(), bloomBytes.end());
    sstBuilderAppendU32(data_, bloomOffset);

    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw std::runtime_error("failed to create sst file");
    }
    output.write(reinterpret_cast<const char*>(data_.data()),
                 static_cast<std::streamsize>(data_.size()));
    output.flush();
    output.close();
    if (!output) {
        throw std::runtime_error("failed to write sst file");
    }

    built_ = true;
    data_.clear();
    data_.shrink_to_fit();
    metas_.clear();
    metas_.shrink_to_fit();
    key_hashes_.clear();
    key_hashes_.shrink_to_fit();
    return SSTable::open(path, id, std::move(blockCache));
}
