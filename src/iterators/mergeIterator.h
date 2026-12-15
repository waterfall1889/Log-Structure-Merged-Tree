// mergeIterator.h
// 合并同一类型的有序迭代器。下标越小越新。
// 构造时只把仍然有效的子迭代器放进堆，不调用 next。同键在 next 里丢掉旧版本。

#pragma once

#include "common/bytes.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

template <typename I> class MergeIterator {
  public:
    static MergeIterator create(std::vector<std::unique_ptr<I>> iters);

    MergeIterator(const MergeIterator&) = delete;
    MergeIterator& operator=(const MergeIterator&) = delete;
    MergeIterator(MergeIterator&& other) noexcept;
    MergeIterator& operator=(MergeIterator&& other) noexcept;
    ~MergeIterator() = default;

    bool isValid() const noexcept;
    std::span<const uint8_t> key() const;
    std::span<const uint8_t> value() const;
    void next();
    std::size_t numActiveIterators() const noexcept;

  private:
    // operator< 把最大堆倒过来：最小键在前，同键时较小的下标在前。
    struct HeapWrapper {
        std::size_t index{0};
        std::unique_ptr<I> iter;

        friend bool operator<(const HeapWrapper& lhs, const HeapWrapper& rhs) {
            const auto cmp = compareKeys(lhs.iter->key(), rhs.iter->key());
            if (cmp != 0) {
                return cmp > 0;
            }
            return lhs.index > rhs.index;
        }
    };

    MergeIterator() = default;

    std::vector<HeapWrapper> heap_;
    std::optional<HeapWrapper> current_;
};

template <typename I>
MergeIterator<I> MergeIterator<I>::create(std::vector<std::unique_ptr<I>> iters) {
    MergeIterator<I> result;
    result.heap_.reserve(iters.size());
    for (std::size_t index = 0; index < iters.size(); ++index) {
        if (iters[index] && iters[index]->isValid()) {
            result.heap_.push_back(HeapWrapper{index, std::move(iters[index])});
        }
    }
    if (result.heap_.empty()) {
        return result;
    }
    std::make_heap(result.heap_.begin(), result.heap_.end());
    std::pop_heap(result.heap_.begin(), result.heap_.end());
    result.current_ = std::move(result.heap_.back());
    result.heap_.pop_back();
    return result;
}

template <typename I>
MergeIterator<I>::MergeIterator(MergeIterator&& other) noexcept
    : heap_(std::move(other.heap_)), current_(std::move(other.current_)) {
    other.current_.reset();
    other.heap_.clear();
}

template <typename I>
MergeIterator<I>& MergeIterator<I>::operator=(MergeIterator&& other) noexcept {
    if (this != &other) {
        heap_ = std::move(other.heap_);
        current_ = std::move(other.current_);
        other.current_.reset();
        other.heap_.clear();
    }
    return *this;
}

template <typename I> bool MergeIterator<I>::isValid() const noexcept {
    return current_.has_value() && current_->iter != nullptr && current_->iter->isValid();
}

template <typename I> std::span<const uint8_t> MergeIterator<I>::key() const {
    if (!isValid()) {
        throw std::out_of_range("MergeIterator is invalid");
    }
    return current_->iter->key();
}

template <typename I> std::span<const uint8_t> MergeIterator<I>::value() const {
    if (!isValid()) {
        throw std::out_of_range("MergeIterator is invalid");
    }
    return current_->iter->value();
}

template <typename I> void MergeIterator<I>::next() {
    if (!isValid()) {
        return;
    }

    while (!heap_.empty() && compareKeys(heap_.front().iter->key(), current_->iter->key()) == 0) {
        std::pop_heap(heap_.begin(), heap_.end());
        HeapWrapper inner = std::move(heap_.back());
        heap_.pop_back();
        inner.iter->next();
        if (inner.iter->isValid()) {
            heap_.push_back(std::move(inner));
            std::push_heap(heap_.begin(), heap_.end());
        }
    }

    current_->iter->next();
    if (!current_->iter->isValid()) {
        if (!heap_.empty()) {
            std::pop_heap(heap_.begin(), heap_.end());
            current_ = std::move(heap_.back());
            heap_.pop_back();
        } else {
            current_.reset();
        }
        return;
    }

    if (!heap_.empty() && (*current_ < heap_.front())) {
        std::pop_heap(heap_.begin(), heap_.end());
        std::swap(*current_, heap_.back());
        std::push_heap(heap_.begin(), heap_.end());
    }
}

template <typename I> std::size_t MergeIterator<I>::numActiveIterators() const noexcept {
    std::size_t total = 0;
    for (const HeapWrapper& item : heap_) {
        if (item.iter != nullptr) {
            total += item.iter->numActiveIterators();
        }
    }
    if (current_.has_value() && current_->iter != nullptr) {
        total += current_->iter->numActiveIterators();
    }
    return total;
}
