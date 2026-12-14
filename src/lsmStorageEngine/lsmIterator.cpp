// lsmIterator.cpp

#include "lsmStorageEngine/lsmIterator.h"

#include "common/bytes.h"

#include <stdexcept>
#include <utility>

LsmIterator::LsmIterator(LsmIteratorInner inner, Bound endBound,
                         std::shared_ptr<const LsmStorageState> snapshot)
    : inner_(std::move(inner)), end_bound_(std::move(endBound)), is_valid_(false),
      snapshot_(std::move(snapshot)) {}

LsmIterator LsmIterator::create(LsmIteratorInner inner, Bound endBound,
                                std::shared_ptr<const LsmStorageState> snapshot) {
    LsmIterator iter(std::move(inner), std::move(endBound), std::move(snapshot));
    iter.moveToNonDelete();
    return iter;
}

void LsmIterator::moveToNonDelete() {
    while (inner_.isValid()) {
        if (end_bound_.type() == BoundType::Included &&
            compareKeys(inner_.key(), end_bound_.key()) > 0) {
            is_valid_ = false;
            return;
        }
        if (end_bound_.type() == BoundType::Excluded &&
            compareKeys(inner_.key(), end_bound_.key()) >= 0) {
            is_valid_ = false;
            return;
        }
        if (!inner_.value().empty()) {
            is_valid_ = true;
            return;
        }
        inner_.next();
    }
    is_valid_ = false;
}

bool LsmIterator::isValid() const noexcept {
    return is_valid_;
}

std::span<const uint8_t> LsmIterator::key() const {
    if (!isValid()) {
        throw std::out_of_range("LsmIterator is invalid");
    }
    return inner_.key();
}

std::span<const uint8_t> LsmIterator::value() const {
    if (!isValid()) {
        throw std::out_of_range("LsmIterator is invalid");
    }
    return inner_.value();
}

void LsmIterator::next() {
    if (!is_valid_) {
        return;
    }
    inner_.next();
    moveToNonDelete();
}

std::size_t LsmIterator::numActiveIterators() const noexcept {
    return inner_.numActiveIterators();
}
