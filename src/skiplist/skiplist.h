// skiplist.h
// 字节键的跳表。数据节点、头哨兵和尾哨兵都由 unique_ptr 拥有。
// forward 只保存后继，不拥有节点。空值原样保存，表示墓碑。

#pragma once

#include "common/bound.h"
#include "common/bytes.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <utility>
#include <vector>

class SkipList {
  public:
    SkipList();
    ~SkipList();

    SkipList(const SkipList&) = delete;
    SkipList& operator=(const SkipList&) = delete;
    SkipList(SkipList&&) = delete;
    SkipList& operator=(SkipList&&) = delete;

    // 已有的键原地覆写 value，允许 value 为空。不产生重复节点。
    void insert(std::span<const uint8_t> key, std::span<const uint8_t> value);

    // 未命中返回 nullopt。命中墓碑时 optional 里是空 vector。
    std::optional<std::vector<uint8_t>> get(std::span<const uint8_t> key) const;

    // 九种上下界组合都走这里。倒置区间和空区间返回空 vector。
    std::vector<std::pair<std::vector<uint8_t>, std::vector<uint8_t>>>
    scan(const Bound& lower, const Bound& upper) const;

    std::size_t size() const noexcept;
    bool empty() const noexcept;
    void clear();

  private:
    struct Node {
        std::vector<uint8_t> key;
        std::vector<uint8_t> value;
        // 不拥有后继。生命周期由 SkipList 的 unique_ptr 保证。
        std::vector<Node*> forward;
    };

    // 层下标 0..15。层高按 p = 0.5 的几何分布选取。
    static constexpr int kMaxLevel = 15;

    std::unique_ptr<Node> head_;
    std::unique_ptr<Node> tail_;
    std::vector<std::unique_ptr<Node>> nodes_;
    int max_level_{0};
    std::size_t size_{0};
    std::mt19937 rng_;

    int randomLevel();
    Node* lowerBound(std::span<const uint8_t> key) const;
};
