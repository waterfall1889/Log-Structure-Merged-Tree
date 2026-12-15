#include "iterators/fusedIterator.h"
#include "iterators/mergeIterator.h"
#include "iterators/twoMergeIterator.h"
#include "memTable/memTableIterator.cpp"
#include "sst/sstIterator.cpp"

#include <utility>

namespace {

void instantiateTwoMergeIterator() {
    auto memMerged = MergeIterator<MemTableIterator>::create({});
    auto sstMerged = MergeIterator<SSTableIterator>::create({});
    auto merged =
        TwoMergeIterator<MergeIterator<MemTableIterator>, MergeIterator<SSTableIterator>>::create(
            std::move(memMerged), std::move(sstMerged));
    if (merged.isValid()) {
        (void)merged.key();
        (void)merged.value();
    }
    merged.next();
    (void)merged.numActiveIterators();

    auto moved = std::move(merged);
    auto assigned =
        TwoMergeIterator<MergeIterator<MemTableIterator>, MergeIterator<SSTableIterator>>::create(
            MergeIterator<MemTableIterator>::create({}),
            MergeIterator<SSTableIterator>::create({}));
    assigned = std::move(moved);
    FusedIterator<TwoMergeIterator<MergeIterator<MemTableIterator>, MergeIterator<SSTableIterator>>>
        fused(std::move(assigned));
    fused.next();
    (void)fused.numActiveIterators();
}

} // namespace
