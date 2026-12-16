// bloom.cpp

#include "sst/bloom.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace {

constexpr double kLn2 = 0.693147180559945309417;

uint32_t rotl32(uint32_t value, unsigned int shift) noexcept {
    return (value << shift) | (value >> (32U - shift));
}

bool getBit(const std::vector<uint8_t>& filter, std::size_t idx) noexcept {
    return (filter[idx / 8] & static_cast<uint8_t>(1U << (idx % 8))) != 0;
}

void setBit(std::vector<uint8_t>& filter, std::size_t idx) noexcept {
    filter[idx / 8] |= static_cast<uint8_t>(1U << (idx % 8));
}

} // namespace

Bloom::Bloom(std::vector<uint8_t> filter, uint8_t k) : filter_(std::move(filter)), k_(k) {
    if (filter_.empty()) {
        throw std::invalid_argument("bloom filter must not be empty");
    }
}

uint32_t Bloom::hashKey(std::span<const uint8_t> key) noexcept {
    constexpr uint32_t kSeed = 0xbc9f1d34U;
    constexpr uint32_t kC1 = 0xcc9e2d51U;
    constexpr uint32_t kC2 = 0x1b873593U;

    uint32_t h1 = kSeed;
    const std::size_t nblocks = key.size() / 4;
    for (std::size_t index = 0; index < nblocks; ++index) {
        const std::size_t offset = index * 4;
        uint32_t k1 = static_cast<uint32_t>(key[offset]) |
                      (static_cast<uint32_t>(key[offset + 1]) << 8U) |
                      (static_cast<uint32_t>(key[offset + 2]) << 16U) |
                      (static_cast<uint32_t>(key[offset + 3]) << 24U);
        k1 *= kC1;
        k1 = rotl32(k1, 15U);
        k1 *= kC2;

        h1 ^= k1;
        h1 = rotl32(h1, 13U);
        h1 = h1 * 5U + 0xe6546b64U;
    }

    const std::size_t tail = nblocks * 4;
    uint32_t k1 = 0;
    switch (key.size() & 3U) {
    case 3:
        k1 ^= static_cast<uint32_t>(key[tail + 2]) << 16U;
        [[fallthrough]];
    case 2:
        k1 ^= static_cast<uint32_t>(key[tail + 1]) << 8U;
        [[fallthrough]];
    case 1:
        k1 ^= static_cast<uint32_t>(key[tail]);
        k1 *= kC1;
        k1 = rotl32(k1, 15U);
        k1 *= kC2;
        h1 ^= k1;
        break;
    default:
        break;
    }

    h1 ^= static_cast<uint32_t>(key.size());
    h1 ^= h1 >> 16U;
    h1 *= 0x85ebca6bU;
    h1 ^= h1 >> 13U;
    h1 *= 0xc2b2ae35U;
    h1 ^= h1 >> 16U;
    return h1;
}

std::size_t Bloom::bloomBitsPerKey(std::size_t /*entries*/, double falsePositiveRate) {
    if (!(falsePositiveRate > 0.0 && falsePositiveRate < 1.0)) {
        throw std::invalid_argument("false positive rate must be in (0, 1)");
    }
    const double bits = -std::log(falsePositiveRate) / (kLn2 * kLn2);
    return static_cast<std::size_t>(std::ceil(bits));
}

Bloom Bloom::buildFromKeyHashes(std::span<const uint32_t> keyHashes, std::size_t bitsPerKey) {
    const auto rawK = static_cast<uint32_t>(static_cast<double>(bitsPerKey) * 0.69);
    const uint32_t k = std::clamp<uint32_t>(rawK, 1U, 30U);

    std::size_t nbits = std::max<std::size_t>(keyHashes.size() * bitsPerKey, 64U);
    const std::size_t nbytes = (nbits + 7U) / 8U;
    nbits = nbytes * 8U;

    std::vector<uint8_t> filter(nbytes, 0);
    for (uint32_t h : keyHashes) {
        const uint32_t delta = rotl32(h, 15U);
        for (uint32_t probe = 0; probe < k; ++probe) {
            const std::size_t bitPos = static_cast<std::size_t>(h) % nbits;
            setBit(filter, bitPos);
            h += delta;
        }
    }
    return Bloom(std::move(filter), static_cast<uint8_t>(k));
}

std::vector<uint8_t> Bloom::encode() const {
    std::vector<uint8_t> encoded;
    encoded.reserve(filter_.size() + 1);
    encoded.insert(encoded.end(), filter_.begin(), filter_.end());
    encoded.push_back(k_);
    return encoded;
}

Bloom Bloom::decode(std::span<const uint8_t> data) {
    if (data.size() < 2) {
        throw std::invalid_argument("bloom filter is truncated");
    }
    std::vector<uint8_t> filter(data.begin(), data.end() - 1);
    const uint8_t k = data.back();
    return Bloom(std::move(filter), k);
}

bool Bloom::mayContain(uint32_t hash) const noexcept {
    if (k_ > 30U) {
        return true;
    }
    const std::size_t nbits = filter_.size() * 8U;
    const uint32_t delta = rotl32(hash, 15U);
    for (uint8_t probe = 0; probe < k_; ++probe) {
        const std::size_t bitPos = static_cast<std::size_t>(hash) % nbits;
        if (!getBit(filter_, bitPos)) {
            return false;
        }
        hash += delta;
    }
    return true;
}

const std::vector<uint8_t>& Bloom::filter() const noexcept {
    return filter_;
}

uint8_t Bloom::numProbes() const noexcept {
    return k_;
}
