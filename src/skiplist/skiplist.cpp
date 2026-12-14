// skiplist.cpp

#include "skiplist/skiplist.h"

#include <array>
#include <utility>

SkipList::SkipList() : rng_(std::random_device{}()) {
    head_ = std::make_unique<Node>();
    tail_ = std::make_unique<Node>();
    head_->forward.assign(static_cast<std::size_t>(kMaxLevel) + 1, tail_.get());
    tail_->forward.assign(static_cast<std::size_t>(kMaxLevel) + 1, nullptr);
}

SkipList::~SkipList() {
    clear();
}

int SkipList::randomLevel() {
    std::bernoulli_distribution coin(0.5);
    int level = 0;
    while (level < kMaxLevel && coin(rng_)) {
        ++level;
    }
    return level;
}

SkipList::Node* SkipList::lowerBound(std::span<const uint8_t> key) const {
    Node* current = head_.get();
    for (int level = max_level_; level >= 0; --level) {
        const auto index = static_cast<std::size_t>(level);
        while (current->forward[index] != tail_.get() &&
               compareKeys(current->forward[index]->key, key) < 0) {
            current = current->forward[index];
        }
    }
    return current->forward[0];
}

void SkipList::insert(std::span<const uint8_t> key, std::span<const uint8_t> value) {
    std::array<Node*, static_cast<std::size_t>(kMaxLevel) + 1> update{};
    Node* current = head_.get();
    for (int level = max_level_; level >= 0; --level) {
        const auto index = static_cast<std::size_t>(level);
        while (current->forward[index] != tail_.get() &&
               compareKeys(current->forward[index]->key, key) < 0) {
            current = current->forward[index];
        }
        update[index] = current;
    }

    Node* candidate = current->forward[0];
    if (candidate != tail_.get() && compareKeys(candidate->key, key) == 0) {
        candidate->value.assign(value.begin(), value.end());
        return;
    }

    const int level = randomLevel();
    if (level > max_level_) {
        for (int index = max_level_ + 1; index <= level; ++index) {
            update[static_cast<std::size_t>(index)] = head_.get();
        }
        max_level_ = level;
    }

    auto node = std::make_unique<Node>();
    node->key.assign(key.begin(), key.end());
    node->value.assign(value.begin(), value.end());
    node->forward.resize(static_cast<std::size_t>(level) + 1);
    Node* raw = node.get();
    for (int index = 0; index <= level; ++index) {
        const auto slot = static_cast<std::size_t>(index);
        raw->forward[slot] = update[slot]->forward[slot];
        update[slot]->forward[slot] = raw;
    }
    nodes_.push_back(std::move(node));
    ++size_;
}

std::optional<std::vector<uint8_t>> SkipList::get(std::span<const uint8_t> key) const {
    Node* node = lowerBound(key);
    if (node != tail_.get() && compareKeys(node->key, key) == 0) {
        return node->value;
    }
    return std::nullopt;
}

std::vector<std::pair<std::vector<uint8_t>, std::vector<uint8_t>>>
SkipList::scan(const Bound& lower, const Bound& upper) const {
    Node* node = nullptr;
    if (lower.type() == BoundType::Unbounded) {
        node = head_->forward[0];
    } else {
        node = lowerBound(lower.key());
        if (lower.type() == BoundType::Excluded && node != tail_.get() &&
            compareKeys(node->key, lower.key()) == 0) {
            node = node->forward[0];
        }
    }

    std::vector<std::pair<std::vector<uint8_t>, std::vector<uint8_t>>> result;
    while (node != tail_.get()) {
        if (upper.type() == BoundType::Included && compareKeys(node->key, upper.key()) > 0) {
            break;
        }
        if (upper.type() == BoundType::Excluded && compareKeys(node->key, upper.key()) >= 0) {
            break;
        }
        result.emplace_back(node->key, node->value);
        node = node->forward[0];
    }
    return result;
}

std::size_t SkipList::size() const noexcept {
    return size_;
}

bool SkipList::empty() const noexcept {
    return size_ == 0;
}

void SkipList::clear() {
    if (head_ != nullptr && tail_ != nullptr) {
        head_->forward.assign(static_cast<std::size_t>(kMaxLevel) + 1, tail_.get());
    }
    nodes_.clear();
    max_level_ = 0;
    size_ = 0;
}
