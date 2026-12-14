// memTableIterator.cpp

#include "memTable/memTableIterator.h"

#include <stdexcept>
#include <utility>

MemTableIterator::MemTableIterator(
    std::vector<std::pair<std::vector<uint8_t>, std::vector<uint8_t>>> entries)
    : entries_(std::move(entries)) {}

MemTableIterator::MemTableIterator(MemTableIterator&& other) noexcept
    : entries_(std::move(other.entries_)), idx_(other.idx_) {
    other.entries_.clear();
    other.idx_ = 0;
}

MemTableIterator& MemTableIterator::operator=(MemTableIterator&& other) noexcept {
    if (this != &other) {
        entries_ = std::move(other.entries_);
        idx_ = other.idx_;
        other.entries_.clear();
        other.idx_ = 0;
    }
    return *this;
}

bool MemTableIterator::isValid() const noexcept {
    return idx_ < entries_.size();
}

std::span<const uint8_t> MemTableIterator::key() const {
    if (!isValid()) {
        throw std::out_of_range("MemTableIterator is invalid");
    }
    return entries_[idx_].first;
}

std::span<const uint8_t> MemTableIterator::value() const {
    if (!isValid()) {
        throw std::out_of_range("MemTableIterator is invalid");
    }
    return entries_[idx_].second;
}

void MemTableIterator::next() {
    if (!isValid()) {
        return;
    }
    ++idx_;
}

std::size_t MemTableIterator::numActiveIterators() const noexcept {
    return 1;
}
