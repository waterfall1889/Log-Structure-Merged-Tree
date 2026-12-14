#include "sst/blockCache.cpp"

namespace {

void instantiateGetOrInsert() {
    BlockCache cache(1);
    (void)cache.getOrInsert(
        0, 0, []() -> std::shared_ptr<const Block> { return std::make_shared<const Block>(); });
}

[[maybe_unused]] const int kInstantiate = (instantiateGetOrInsert(), 0);

} // namespace
