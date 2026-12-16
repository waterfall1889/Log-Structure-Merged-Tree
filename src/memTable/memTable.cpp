// memTable.cpp

#include "memTable/memTable.h"

#include "sst/sstBuilder.h"

#include <limits>
#include <mutex>
#include <stdexcept>
#include <utility>

std::shared_ptr<MemTable> MemTable::create(uint32_t id) {
    return std::make_shared<MemTable>(id);
}

MemTable::MemTable(uint32_t id) : id_(id) {}

void MemTable::addApproximateSize(std::size_t delta) noexcept {
    auto current = approximate_size_.load(std::memory_order_relaxed);
    while (true) {
        const auto maxSize = std::numeric_limits<std::size_t>::max();
        const std::size_t next = delta > maxSize - current ? maxSize : current + delta;
        if (approximate_size_.compare_exchange_weak(current, next, std::memory_order_relaxed)) {
            return;
        }
    }
}

void MemTable::put(std::span<const uint8_t> key, std::span<const uint8_t> value) {
    if (key.empty()) {
        throw std::invalid_argument("key must not be empty");
    }
    std::unique_lock lock(rw_mutex_);
    map_.insert(key, value);
    addApproximateSize(key.size() + value.size());
}

std::optional<std::vector<uint8_t>> MemTable::get(std::span<const uint8_t> key) const {
    std::shared_lock lock(rw_mutex_);
    return map_.get(key);
}

MemTableIterator MemTable::scan(const Bound& lower, const Bound& upper) const {
    std::vector<std::pair<std::vector<uint8_t>, std::vector<uint8_t>>> entries;
    {
        std::shared_lock lock(rw_mutex_);
        entries = map_.scan(lower, upper);
    }
    return MemTableIterator(std::move(entries));
}

void MemTable::flush(SSTBuilder& builder) const {
    std::vector<std::pair<std::vector<uint8_t>, std::vector<uint8_t>>> entries;
    {
        std::shared_lock lock(rw_mutex_);
        entries = map_.scan(Bound::unbounded(), Bound::unbounded());
    }
    for (const auto& entry : entries) {
        if (!builder.add(entry.first, entry.second)) {
            throw std::runtime_error("failed to flush memtable entry");
        }
    }
}

uint32_t MemTable::id() const noexcept {
    return id_;
}

std::size_t MemTable::approximateSize() const noexcept {
    return approximate_size_.load(std::memory_order_relaxed);
}

bool MemTable::isEmpty() const {
    std::shared_lock lock(rw_mutex_);
    return map_.empty();
}
