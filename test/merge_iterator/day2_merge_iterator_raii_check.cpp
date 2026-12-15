#include "iterators/fusedIterator.h"
#include "lsmStorageEngine/lsmIterator.cpp"
#include "memTable/memTableIterator.cpp"

#include <memory>
#include <utility>
#include <vector>

namespace {

void instantiateIterators() {
    std::vector<std::unique_ptr<MemTableIterator>> iters;
    auto merged = MergeIterator<MemTableIterator>::create(std::move(iters));
    if (merged.isValid()) {
        (void)merged.key();
        (void)merged.value();
    }
    merged.next();
    (void)merged.numActiveIterators();

    FusedIterator<MemTableIterator> fused(
        MemTableIterator(std::vector<std::pair<std::vector<uint8_t>, std::vector<uint8_t>>>{}));
    if (fused.isValid()) {
        (void)fused.key();
        (void)fused.value();
    }
    fused.next();
    (void)fused.numActiveIterators();

    auto lsm =
        LsmIterator::create(LsmIteratorInner::create(MergeIterator<MemTableIterator>::create({}),
                                                     MergeIterator<SSTableIterator>::create({})),
                            Bound::unbounded(), nullptr);
    FusedIterator<LsmIterator> fusedLsm(std::move(lsm));
    if (fusedLsm.isValid()) {
        (void)fusedLsm.key();
        (void)fusedLsm.value();
    }
    fusedLsm.next();
    (void)fusedLsm.numActiveIterators();
}

} // namespace
