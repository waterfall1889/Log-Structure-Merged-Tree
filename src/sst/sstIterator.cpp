// sstIterator.cpp

#include "sst/sstIterator.h"

#include <stdexcept>
#include <utility>

SSTableIterator::SSTableIterator(std::shared_ptr<const SSTable> table)
    : table_(std::move(table)), block_idx_(0) {
    if (!table_) {
        throw std::invalid_argument("SSTableIterator: null table");
    }
    seekToFirst();
}

SSTableIterator::SSTableIterator(SSTableIterator&& other) noexcept
    : table_(std::move(other.table_)), block_idx_(other.block_idx_),
      current_block_(std::move(other.current_block_)), block_iter_(std::move(other.block_iter_)) {
    other.block_iter_.reset();
    other.current_block_.reset();
    other.table_.reset();
    other.block_idx_ = 0;
}

SSTableIterator& SSTableIterator::operator=(SSTableIterator&& other) noexcept {
    if (this != &other) {
        table_ = std::move(other.table_);
        block_idx_ = other.block_idx_;
        current_block_ = std::move(other.current_block_);
        block_iter_ = std::move(other.block_iter_);
        other.block_iter_.reset();
        other.current_block_.reset();
        other.table_.reset();
        other.block_idx_ = 0;
    }
    return *this;
}

SSTableIterator SSTableIterator::createAndSeekToFirst(std::shared_ptr<const SSTable> table) {
    return SSTableIterator(std::move(table));
}

SSTableIterator SSTableIterator::createAndSeekToKey(std::shared_ptr<const SSTable> table,
                                                    std::span<const uint8_t> key) {
    SSTableIterator iterator(std::move(table));
    iterator.seekToKey(key);
    return iterator;
}

bool SSTableIterator::isValid() const noexcept {
    return block_iter_.has_value() && block_iter_->isValid();
}

std::span<const uint8_t> SSTableIterator::key() const {
    if (!isValid()) {
        throw std::out_of_range("SSTableIterator is invalid");
    }
    return block_iter_->key();
}

std::span<const uint8_t> SSTableIterator::value() const {
    if (!isValid()) {
        throw std::out_of_range("SSTableIterator is invalid");
    }
    return block_iter_->value();
}

void SSTableIterator::loadBlock(uint32_t block_index) {
    block_idx_ = block_index;
    current_block_ = table_->readBlockCached(block_index);
    block_iter_.emplace(current_block_.get());
}

void SSTableIterator::seekToFirst() {
    loadBlock(0);
}

void SSTableIterator::seekToKey(std::span<const uint8_t> key) {
    const uint32_t blockIndex = table_->findBlockIdx(key);
    loadBlock(blockIndex);
    block_iter_->seekToKey(key);
    if (block_iter_->isValid()) {
        return;
    }
    if (static_cast<std::size_t>(blockIndex) + 1 < table_->numOfBlocks()) {
        loadBlock(blockIndex + 1);
        return;
    }
    block_iter_.reset();
}

std::size_t SSTableIterator::numActiveIterators() const noexcept {
    if (!table_) {
        return 0;
    }
    return 1;
}

void SSTableIterator::next() {
    if (!isValid()) {
        return;
    }
    block_iter_->next();
    if (block_iter_->isValid()) {
        return;
    }
    ++block_idx_;
    if (block_idx_ < table_->numOfBlocks()) {
        loadBlock(block_idx_);
        return;
    }
    block_iter_.reset();
}
