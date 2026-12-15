// twoMergeIterator.h
// 合并两个不同类型的有序迭代器。同键时左侧 A 优先，空值墓碑原样保留。

#pragma once

#include "common/bytes.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <utility>

template <typename A, typename B> class TwoMergeIterator {
  public:
    static TwoMergeIterator create(A a, B b);

    TwoMergeIterator(const TwoMergeIterator&) = delete;
    TwoMergeIterator& operator=(const TwoMergeIterator&) = delete;
    TwoMergeIterator(TwoMergeIterator&& other) noexcept;
    TwoMergeIterator& operator=(TwoMergeIterator&& other) noexcept;
    ~TwoMergeIterator() = default;

    bool isValid() const noexcept;
    std::span<const uint8_t> key() const;
    std::span<const uint8_t> value() const;
    void next();
    std::size_t numActiveIterators() const noexcept;

  private:
    TwoMergeIterator(A a, B b) noexcept : a_(std::move(a)), b_(std::move(b)) {}

    static bool chooseA(const A& a, const B& b);
    void skipB();

    A a_;
    B b_;
    bool choose_a_{false};
};

template <typename A, typename B> TwoMergeIterator<A, B> TwoMergeIterator<A, B>::create(A a, B b) {
    TwoMergeIterator<A, B> iter(std::move(a), std::move(b));
    iter.skipB();
    iter.choose_a_ = chooseA(iter.a_, iter.b_);
    return iter;
}

template <typename A, typename B>
TwoMergeIterator<A, B>::TwoMergeIterator(TwoMergeIterator&& other) noexcept
    : a_(std::move(other.a_)), b_(std::move(other.b_)), choose_a_(other.choose_a_) {
    other.choose_a_ = false;
}

template <typename A, typename B>
TwoMergeIterator<A, B>& TwoMergeIterator<A, B>::operator=(TwoMergeIterator&& other) noexcept {
    if (this != &other) {
        a_ = std::move(other.a_);
        b_ = std::move(other.b_);
        choose_a_ = other.choose_a_;
        other.choose_a_ = false;
    }
    return *this;
}

template <typename A, typename B> bool TwoMergeIterator<A, B>::chooseA(const A& a, const B& b) {
    if (!a.isValid()) {
        return false;
    }
    if (!b.isValid()) {
        return true;
    }
    return compareKeys(a.key(), b.key()) < 0;
}

template <typename A, typename B> void TwoMergeIterator<A, B>::skipB() {
    if (a_.isValid() && b_.isValid() && compareKeys(a_.key(), b_.key()) == 0) {
        b_.next();
    }
}

template <typename A, typename B> bool TwoMergeIterator<A, B>::isValid() const noexcept {
    return choose_a_ ? a_.isValid() : b_.isValid();
}

template <typename A, typename B> std::span<const uint8_t> TwoMergeIterator<A, B>::key() const {
    if (!isValid()) {
        throw std::out_of_range("TwoMergeIterator is invalid");
    }
    return choose_a_ ? a_.key() : b_.key();
}

template <typename A, typename B> std::span<const uint8_t> TwoMergeIterator<A, B>::value() const {
    if (!isValid()) {
        throw std::out_of_range("TwoMergeIterator is invalid");
    }
    return choose_a_ ? a_.value() : b_.value();
}

template <typename A, typename B> void TwoMergeIterator<A, B>::next() {
    if (!isValid()) {
        return;
    }
    if (choose_a_) {
        a_.next();
    } else {
        b_.next();
    }
    skipB();
    choose_a_ = chooseA(a_, b_);
}

template <typename A, typename B>
std::size_t TwoMergeIterator<A, B>::numActiveIterators() const noexcept {
    return a_.numActiveIterators() + b_.numActiveIterators();
}
