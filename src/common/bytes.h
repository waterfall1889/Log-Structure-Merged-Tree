// bytes.h
// 全引擎共用的无符号字节字典序。和 BlockIterator、SSTable 的比较一致。

#pragma once

#include <algorithm>
#include <compare>
#include <cstdint>
#include <span>

inline std::strong_ordering compareKeys(std::span<const uint8_t> lhs,
                                        std::span<const uint8_t> rhs) noexcept {
    return std::lexicographical_compare_three_way(lhs.begin(), lhs.end(), rhs.begin(), rhs.end());
}
