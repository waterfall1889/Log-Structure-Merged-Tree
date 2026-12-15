#include "iterators/fusedIterator.h"
#include "iterators/mergeIterator.h"
#include "iterators/twoMergeIterator.h"
#include "lsmStorageEngine/lsmIterator.cpp"
#include "lsmStorageEngine/lsmStorageInner.cpp"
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
    auto lsm = LsmIterator::create(std::move(assigned), Bound::unbounded(), nullptr);
    FusedIterator<LsmIterator> fused(std::move(lsm));
    fused.next();
    (void)fused.numActiveIterators();
}

} // namespace
