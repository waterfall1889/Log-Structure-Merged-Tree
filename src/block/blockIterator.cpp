// blockIterator.cpp

#include "block/blockIterator.h"
#include "block/block.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>
#include <span>

// 构造函数: 自动定位到第一个 Entry
BlockIterator::BlockIterator(const Block* block)
    : block_(block), index_(0), key_(), value_start_(0), value_end_(0) {
    if (block_ == nullptr) {
        throw std::invalid_argument("BlockIterator: null block");
    }

    seekToFirst();
}

bool BlockIterator::isValid() const noexcept {
    // 当前键为空时无效。空值仍是一条有效记录。
    // 走到块尾时把当前键清空，isValid() 就据此返回 false。有效条目的键不会是空的。
    return !this->key_.empty();
}

std::span<const uint8_t> BlockIterator::key() const {
    if (!this->isValid()) {
        throw std::out_of_range("BlockIterator is invalid");
    }
    return this->key_;
}

std::span<const uint8_t> BlockIterator::value() const {
    if (!this->isValid()) {
        throw std::out_of_range("BlockIterator is invalid");
    }
    return std::span<const uint8_t>(this->block_->data_.data() + this->value_start_,
                                    this->value_end_ - this->value_start_);
}

void BlockIterator::next() {
    // 无效时不移动下标。
    if (!this->isValid()) {
        return;
    }

    // 前进一条。下标越界说明已经走到块尾，清空当前键。
    ++this->index_;
    if (this->index_ >= this->block_->offset_.size()) {
        this->key_.clear();
        this->value_start_ = 0;
        this->value_end_ = 0;
        return;
    }

    // 读取新下标对应的键和值的起止位置。
    this->loadCurrentEntry();
}

// 定位到第一个 Entry
void BlockIterator::seekToFirst() {
    // 不需要再判断空指针。构造函数已经在 block_ == nullptr 时抛出异常，
    // 能执行到 seekToFirst() 时，block_ 一定指向一个块。

    // 设置 index_ 为 0
    this->index_ = 0;

    // 如果 Offset 数组为空，说明 Block 没有 Entry，直接返回
    if (this->block_->offset_.empty()) {
        this->key_.clear();     // 清空 key_
        this->value_start_ = 0; // 设置 value_start_ 为 0
        this->value_end_ = 0;   // 设置 value_end_ 为 0
        return;                 // 直接返回
    }

    // 设置 key_ 为第一个 Entry 的 Key
    // 设置 value_start_ 为第一个 Entry 的 Value 的起始位置
    // 设置 value_end_ 为第一个 Entry 的 Value 的结束位置
    this->loadCurrentEntry();
}

void BlockIterator::seekToLast() {
    // 没有条目时，当前键为空。
    if (this->block_->offset_.empty()) {
        this->index_ = 0;
        this->key_.clear();
        this->value_start_ = 0;
        this->value_end_ = 0;
        return;
    }

    // 下标落到最后一条，并读取它的键和值的起止位置。
    this->index_ = this->block_->offset_.size() - 1;
    this->loadCurrentEntry();
}

void BlockIterator::seekToKey(std::span<const uint8_t> key) {
    // 没有条目时，当前键为空。
    if (this->block_->offset_.empty()) {
        this->index_ = 0;
        this->key_.clear();
        this->value_start_ = 0;
        this->value_end_ = 0;
        return;
    }

    // 按字节序二分，找到第一个大于等于 key 的条目。
    std::size_t left = 0;
    std::size_t right = this->block_->offset_.size();
    while (left < right) {
        const std::size_t mid = left + (right - left) / 2;
        const std::size_t entryStart = this->block_->offset_[mid];
        const uint16_t keyLength =
            static_cast<uint16_t>((static_cast<uint16_t>(this->block_->data_[entryStart]) << 8) |
                                  this->block_->data_[entryStart + 1]);
        const std::size_t keyStart = entryStart + 2;
        const auto entryKey = this->block_->data_.begin() + static_cast<std::ptrdiff_t>(keyStart);
        const bool entryIsLess = std::lexicographical_compare(
            entryKey, entryKey + static_cast<std::ptrdiff_t>(keyLength), key.begin(), key.end());
        if (entryIsLess) {
            left = mid + 1;
        } else {
            right = mid;
        }
    }

    // 所有条目都小于目标键时，当前键为空。
    if (left >= this->block_->offset_.size()) {
        this->index_ = left;
        this->key_.clear();
        this->value_start_ = 0;
        this->value_end_ = 0;
        return;
    }

    // 读取命中条目的键和值的起止位置。
    this->index_ = left;
    this->loadCurrentEntry();
}

void BlockIterator::loadCurrentEntry() {
    const std::size_t entryStart = this->block_->offset_[this->index_];
    const uint16_t keyLength =
        static_cast<uint16_t>((static_cast<uint16_t>(this->block_->data_[entryStart]) << 8) |
                              this->block_->data_[entryStart + 1]);
    const std::size_t keyStart = entryStart + 2;
    this->key_.assign(this->block_->data_.begin() + static_cast<std::ptrdiff_t>(keyStart),
                      this->block_->data_.begin() +
                          static_cast<std::ptrdiff_t>(keyStart + keyLength));

    const std::size_t valueLengthPosition = keyStart + keyLength;
    const uint16_t valueLength = static_cast<uint16_t>(
        (static_cast<uint16_t>(this->block_->data_[valueLengthPosition]) << 8) |
        this->block_->data_[valueLengthPosition + 1]);
    this->value_start_ = valueLengthPosition + 2;
    this->value_end_ = this->value_start_ + valueLength;
}
