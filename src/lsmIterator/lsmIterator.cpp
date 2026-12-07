#include "lsmIterator/lsmIterator.h"

#include "mergeIterator/mergeIterator.cpp"

#include <stdexcept>
#include <utility>

template <typename KeyTemplate, typename ValueTemplate>
void LsmIterator<KeyTemplate, ValueTemplate>::skipTombstones() {
    while (mergeIterator.isValid() && mergeIterator.getCurrent().second.isTombstone) {
        mergeIterator.next();
    }
}

template <typename KeyTemplate, typename ValueTemplate>
LsmIterator<KeyTemplate, ValueTemplate>::LsmIterator(
    MergeIterator<KeyTemplate, ValueTemplate> mergeIterator)
    : mergeIterator(std::move(mergeIterator)) {
    skipTombstones();
}

template <typename KeyTemplate, typename ValueTemplate>
LsmIterator<KeyTemplate, ValueTemplate>::LsmIterator(LsmIterator&& other) noexcept
    : mergeIterator(std::move(other.mergeIterator)) {}

template <typename KeyTemplate, typename ValueTemplate>
LsmIterator<KeyTemplate, ValueTemplate>&
LsmIterator<KeyTemplate, ValueTemplate>::operator=(LsmIterator&& other) noexcept {
    if (this != &other) {
        mergeIterator = std::move(other.mergeIterator);
    }
    return *this;
}

template <typename KeyTemplate, typename ValueTemplate>
bool LsmIterator<KeyTemplate, ValueTemplate>::isValid() const {
    return mergeIterator.isValid();
}

template <typename KeyTemplate, typename ValueTemplate>
const std::pair<KeyTemplate, MemTableEntry<ValueTemplate>>&
LsmIterator<KeyTemplate, ValueTemplate>::getCurrent() const {
    if (!isValid()) {
        throw std::out_of_range("Iterator is out of range");
    }
    return mergeIterator.getCurrent();
}

template <typename KeyTemplate, typename ValueTemplate>
void LsmIterator<KeyTemplate, ValueTemplate>::next() {
    if (!isValid()) {
        return;
    }
    mergeIterator.next();
    skipTombstones();
}
