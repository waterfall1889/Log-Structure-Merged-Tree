// fusedIterator.h
// 包住另一个迭代器。耗尽之后 next 保持无操作。
// next 抛出异常后熔断：isValid 变为 false，再次 next 抛出 "the iterator is tainted"。

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <utility>

template <typename I> class FusedIterator {
  public:
    explicit FusedIterator(I iter) : iter_(std::move(iter)) {}

    FusedIterator(const FusedIterator&) = delete;
    FusedIterator& operator=(const FusedIterator&) = delete;
    FusedIterator(FusedIterator&&) noexcept = default;
    FusedIterator& operator=(FusedIterator&&) noexcept = default;
    ~FusedIterator() = default;

    bool isValid() const noexcept;
    std::span<const uint8_t> key() const;
    std::span<const uint8_t> value() const;
    void next();
    std::size_t numActiveIterators() const noexcept;

  private:
    I iter_;
    bool has_errored_{false};
};

template <typename I> bool FusedIterator<I>::isValid() const noexcept {
    return !has_errored_ && iter_.isValid();
}

template <typename I> std::span<const uint8_t> FusedIterator<I>::key() const {
    if (!isValid()) {
        throw std::out_of_range("FusedIterator is invalid");
    }
    return iter_.key();
}

template <typename I> std::span<const uint8_t> FusedIterator<I>::value() const {
    if (!isValid()) {
        throw std::out_of_range("FusedIterator is invalid");
    }
    return iter_.value();
}

template <typename I> void FusedIterator<I>::next() {
    if (has_errored_) {
        throw std::runtime_error("the iterator is tainted");
    }
    if (!iter_.isValid()) {
        return;
    }
    try {
        iter_.next();
    } catch (...) {
        has_errored_ = true;
        throw;
    }
}

template <typename I> std::size_t FusedIterator<I>::numActiveIterators() const noexcept {
    return iter_.numActiveIterators();
}
