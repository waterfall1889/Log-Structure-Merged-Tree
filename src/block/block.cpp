// block.cpp

#include "block.h"

#include <limits>
#include <stdexcept>
#include <utility>

namespace {

uint16_t readU16(const std::vector<uint8_t>& data, std::size_t position) {
    return static_cast<uint16_t>((static_cast<uint16_t>(data[position]) << 8) | data[position + 1]);
}

std::size_t checkEntry(const std::vector<uint8_t>& data, std::size_t begin, std::size_t end,
                       bool isFirst, std::size_t firstKeyLen) {
    if (end < begin + 6 || end > data.size()) {
        throw std::invalid_argument("block entry is truncated");
    }
    const uint16_t overlapLen = readU16(data, begin);
    const uint16_t restKeyLen = readU16(data, begin + 2);
    if (isFirst) {
        if (overlapLen != 0 || restKeyLen == 0) {
            throw std::invalid_argument("block first key has invalid prefix length");
        }
    } else if (overlapLen > firstKeyLen ||
               (static_cast<std::size_t>(overlapLen) + restKeyLen) == 0) {
        throw std::invalid_argument("block key overlap is invalid");
    }
    if (begin + 6 + static_cast<std::size_t>(restKeyLen) > end) {
        throw std::invalid_argument("block key length exceeds the entry");
    }
    const std::size_t valueLengthPosition = begin + 4 + restKeyLen;
    const uint16_t valueLength = readU16(data, valueLengthPosition);
    if (valueLengthPosition + 2 + valueLength != end) {
        throw std::invalid_argument("block value length exceeds the entry");
    }
    return isFirst ? restKeyLen : firstKeyLen;
}

} // namespace

Block::Block(std::vector<uint8_t> data, std::vector<uint16_t> offset)
    : data_(std::move(data)), offset_(std::move(offset)) {}

std::size_t Block::getEntryNum() const noexcept {
    return offset_.size();
}

std::size_t Block::data_size() const noexcept {
    // 数据区的大小就是 data_ 的 size, uint8 单个格子就是1字节
    return data_.size();
}

std::vector<uint8_t> Block::encode() const {
    if (offset_.size() > std::numeric_limits<uint16_t>::max()) {
        throw std::invalid_argument("block entry count exceeds uint16_t");
    }
    std::vector<uint8_t> encodeResult;
    encodeResult.reserve(data_.size() + offset_.size() * 2 + 2);

    // this->data_存放的是前缀压缩后的条目：key_overlap_len-rest_key_len-rest_key-value_len-value
    // this->offset_存放的是offset
    // 采用大端法
    encodeResult.insert(encodeResult.end(), data_.begin(), data_.end());
    for (uint16_t offset : offset_) {
        encodeResult.push_back(static_cast<uint8_t>(offset >> 8));
        encodeResult.push_back(static_cast<uint8_t>(offset & 0xff));
    }
    const auto entryCount = static_cast<uint16_t>(offset_.size());
    encodeResult.push_back(static_cast<uint8_t>(entryCount >> 8));
    encodeResult.push_back(static_cast<uint8_t>(entryCount & 0xff));

    return encodeResult;
}

Block Block::decode(const std::vector<uint8_t>& data) {
    if (data.size() < 2) {
        throw std::invalid_argument("block is too short");
    }

    const std::size_t entryCount =
        (static_cast<std::size_t>(data[data.size() - 2]) << 8) | data.back();
    const std::size_t footerSize = entryCount * 2 + 2;
    if (footerSize > data.size()) {
        throw std::invalid_argument("block entry count exceeds the buffer");
    }

    const std::size_t dataSize = data.size() - footerSize;
    Block block;
    block.data_.assign(data.begin(), data.begin() + dataSize);
    block.offset_.reserve(entryCount);
    for (std::size_t index = 0; index < entryCount; ++index) {
        const std::size_t position = dataSize + index * 2;
        const uint16_t offset = readU16(data, position);
        if (offset >= dataSize || (index > 0 && !(block.offset_.back() < offset))) {
            throw std::invalid_argument("block offset is out of range or not increasing");
        }
        block.offset_.push_back(offset);
    }
    if (entryCount == 0) {
        if (dataSize != 0) {
            throw std::invalid_argument("block data exists without entries");
        }
        return block;
    }
    if (block.offset_.front() != 0) {
        throw std::invalid_argument("block offset does not start at zero");
    }
    std::size_t firstKeyLen = 0;
    for (std::size_t index = 0; index < entryCount; ++index) {
        const std::size_t entryEnd = index + 1 == entryCount ? dataSize : block.offset_[index + 1];
        firstKeyLen =
            checkEntry(block.data_, block.offset_[index], entryEnd, index == 0, firstKeyLen);
    }
    return block;
}
