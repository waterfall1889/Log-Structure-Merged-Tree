#include "block/blockBuilder.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace {

void appendU16(std::vector<uint8_t>& data, uint16_t value) {
    data.push_back(static_cast<uint8_t>(value >> 8));
    data.push_back(static_cast<uint8_t>(value & 0xff));
}

std::size_t computeOverlap(const std::vector<uint8_t>& firstKey,
                           const std::vector<uint8_t>& key) noexcept {
    const std::size_t limit = std::min(firstKey.size(), key.size());
    std::size_t overlap = 0;
    while (overlap < limit && firstKey[overlap] == key[overlap]) {
        ++overlap;
    }
    return overlap;
}

} // namespace

BlockBuilder::BlockBuilder(std::size_t target_size) : target_size_(target_size) {}

bool BlockBuilder::add(const std::vector<uint8_t>& key, const std::vector<uint8_t>& value) {
    constexpr auto kMaxU16 = std::numeric_limits<uint16_t>::max();
    if (key.empty() || key.size() > kMaxU16 || value.size() > kMaxU16) {
        return false;
    }
    if (!last_key_.empty() && !(last_key_ < key)) {
        return false;
    }
    if (offset_.size() >= kMaxU16) {
        return false;
    }

    const std::size_t overlap = offset_.empty() ? 0 : computeOverlap(first_key_, key);
    const std::size_t restKeyLen = key.size() - overlap;
    const std::size_t entrySize = 2 + 2 + restKeyLen + 2 + value.size();
    if (!offset_.empty()) {
        const std::size_t currentSize = estimatedSize();
        // 限制的是新条目的起始偏移，不是数据区写完后的总长度。
        if (data_.size() > kMaxU16 || currentSize > target_size_ ||
            entrySize + 2 > target_size_ - currentSize) {
            return false;
        }
    }

    offset_.push_back(static_cast<uint16_t>(data_.size()));
    appendU16(data_, static_cast<uint16_t>(overlap));
    appendU16(data_, static_cast<uint16_t>(restKeyLen));
    data_.insert(data_.end(), key.begin() + static_cast<std::ptrdiff_t>(overlap), key.end());
    appendU16(data_, static_cast<uint16_t>(value.size()));
    data_.insert(data_.end(), value.begin(), value.end());
    if (first_key_.empty()) {
        first_key_ = key;
    }
    last_key_ = key;
    return true;
}

bool BlockBuilder::isEmpty() const noexcept {
    return offset_.empty();
}

std::size_t BlockBuilder::estimatedSize() const {
    return data_.size() + offset_.size() * 2 + 2;
}

Block BlockBuilder::build() {
    if (offset_.empty()) {
        throw std::logic_error("block should not be empty");
    }
    std::vector<uint8_t> data = std::move(data_);
    std::vector<uint16_t> offset = std::move(offset_);
    data_.clear();
    offset_.clear();
    first_key_.clear();
    last_key_.clear();
    return Block(std::move(data), std::move(offset));
}
