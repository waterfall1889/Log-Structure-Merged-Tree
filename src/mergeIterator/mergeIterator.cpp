#include "mergeIterator/mergeIterator.h"

#include <queue>
#include <stdexcept>
#include <utility>

template <typename KeyTemplate, typename ValueTemplate>
MergeIterator<KeyTemplate, ValueTemplate>::MergeIterator(
    std::vector<MemTableIterator<KeyTemplate, ValueTemplate>> iterators)
    : simpleIterators(std::move(iterators)), current_index(0) {
    std::priority_queue<HeapItem<KeyTemplate>, std::vector<HeapItem<KeyTemplate>>,
                        HeapItemCompare<KeyTemplate>>
        heap;
    for (std::size_t index = 0; index < simpleIterators.size(); ++index) {
        if (!simpleIterators[index].isValid()) {
            continue;
        }
        heap.emplace(simpleIterators[index].getCurrent().first, index);
    }

    while (!heap.empty()) {
        const HeapItem<KeyTemplate> newest = heap.top();
        heap.pop();
        MemTableIterator<KeyTemplate, ValueTemplate>& newestIterator =
            simpleIterators[newest.iterator_index];
        mergedEntries.push_back(newestIterator.getCurrent());
        const KeyTemplate emittedKey = mergedEntries.back().first;
        newestIterator.next();
        if (newestIterator.isValid()) {
            heap.emplace(newestIterator.getCurrent().first, newest.iterator_index);
        }

        while (!heap.empty() && !(heap.top().key < emittedKey) && !(emittedKey < heap.top().key)) {
            const HeapItem<KeyTemplate> older = heap.top();
            heap.pop();
            MemTableIterator<KeyTemplate, ValueTemplate>& olderIterator =
                simpleIterators[older.iterator_index];
            olderIterator.next();
            if (olderIterator.isValid()) {
                heap.emplace(olderIterator.getCurrent().first, older.iterator_index);
            }
        }
    }

    simpleIterators.clear();
}

template <typename KeyTemplate, typename ValueTemplate>
MergeIterator<KeyTemplate, ValueTemplate>::MergeIterator(MergeIterator&& other) noexcept
    : simpleIterators(std::move(other.simpleIterators)),
      mergedEntries(std::move(other.mergedEntries)), current_index(other.current_index) {
    other.current_index = 0;
}

template <typename KeyTemplate, typename ValueTemplate>
MergeIterator<KeyTemplate, ValueTemplate>&
MergeIterator<KeyTemplate, ValueTemplate>::operator=(MergeIterator&& other) noexcept {
    if (this != &other) {
        simpleIterators = std::move(other.simpleIterators);
        mergedEntries = std::move(other.mergedEntries);
        current_index = other.current_index;
        other.current_index = 0;
    }
    return *this;
}

template <typename KeyTemplate, typename ValueTemplate>
bool MergeIterator<KeyTemplate, ValueTemplate>::isValid() const {
    return current_index < mergedEntries.size();
}

template <typename KeyTemplate, typename ValueTemplate>
const std::pair<KeyTemplate, MemTableEntry<ValueTemplate>>&
MergeIterator<KeyTemplate, ValueTemplate>::getCurrent() const {
    if (!isValid()) {
        throw std::out_of_range("Iterator is out of range");
    }
    return mergedEntries[current_index];
}

template <typename KeyTemplate, typename ValueTemplate>
void MergeIterator<KeyTemplate, ValueTemplate>::next() {
    if (!isValid()) {
        return;
    }
    ++current_index;
}
