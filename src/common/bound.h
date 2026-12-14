// bound.h
// 对应 Rust std::ops::Bound<&[u8]>。键按字节序比较，空区间由调用方自然得到空结果。

#pragma once

#include <cstdint>
#include <span>
#include <utility>
#include <vector>

enum class BoundType { Unbounded, Included, Excluded };

class Bound {
  public:
    static Bound unbounded();
    static Bound included(std::span<const uint8_t> key);
    static Bound excluded(std::span<const uint8_t> key);

    BoundType type() const noexcept;
    std::span<const uint8_t> key() const noexcept;

  private:
    Bound(BoundType type, std::vector<uint8_t> key);

    BoundType type_{BoundType::Unbounded};
    std::vector<uint8_t> key_;
};

inline Bound::Bound(BoundType type, std::vector<uint8_t> key) : type_(type), key_(std::move(key)) {}

inline Bound Bound::unbounded() {
    return Bound(BoundType::Unbounded, {});
}

inline Bound Bound::included(std::span<const uint8_t> key) {
    return Bound(BoundType::Included, std::vector<uint8_t>(key.begin(), key.end()));
}

inline Bound Bound::excluded(std::span<const uint8_t> key) {
    return Bound(BoundType::Excluded, std::vector<uint8_t>(key.begin(), key.end()));
}

inline BoundType Bound::type() const noexcept {
    return type_;
}

inline std::span<const uint8_t> Bound::key() const noexcept {
    return key_;
}
