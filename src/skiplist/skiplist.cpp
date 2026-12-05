#include "skiplist.h"
// 特别注意：MAX_LEVEL_NUMBER 为 15，即最大层下标为 15，层下标从 0 开始。
// 一个节点的合法最大下标可取值：0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
// head和tail节点不存储实际数据，仅用于表示跳表的起点和终点。其最大下标必须为
// MAX_LEVEL_NUMBER（15）。

// Constructor of SkipListNode.
// level 是最大层下标。forward 的长度是 level + 1，因此下标 0 .. level 都存在。
template <typename KeyTemplate, typename ValueTemplate>
SkipListNode<KeyTemplate, ValueTemplate>::SkipListNode(const KeyTemplate& key,
                                                       const ValueTemplate& value, size_t level)
    : key(key), value(value), forward(level + 1, nullptr) {}

// Constructor of SkipList.
// 构造函数，初始化跳表，并初始化头节点和尾节点。
template <typename KeyTemplate, typename ValueTemplate>
SkipList<KeyTemplate, ValueTemplate>::SkipList()
    : head(std::make_unique<Node>(KeyTemplate(), ValueTemplate(), MAX_LEVEL_NUMBER)),
      tail(std::make_unique<Node>(KeyTemplate(), ValueTemplate(), MAX_LEVEL_NUMBER)),
      currentMaxLevel(0), currentSize(0), generator(std::random_device()()) {
    for (size_t i = 0; i <= MAX_LEVEL_NUMBER; i++) {
        // 将头节点的 forward[0] .. forward[15] 全部指向尾节点。
        head->forward[i] = tail.get();
    }
}

// Constructor of SkipList with a given key and value.
// 构造函数，初始化跳表，并插入一个键值对。
template <typename KeyTemplate, typename ValueTemplate>
SkipList<KeyTemplate, ValueTemplate>::SkipList(const KeyTemplate& key, const ValueTemplate& value)
    : SkipList() {
    insert(key, value);
}

// Destructor of SkipList.
// 析构函数，释放跳表，并释放头节点和尾节点。
template <typename KeyTemplate, typename ValueTemplate>
SkipList<KeyTemplate, ValueTemplate>::~SkipList() {
    destroy();
}

// Randomly pick the maximum level index with equal probability.
// 等概率随机选取最大层下标，范围是 [0,
// MAX_LEVEL_NUMBER]。实际测试就应该现在这么写，严禁采用逐层晋升算法。
template <typename KeyTemplate, typename ValueTemplate>
size_t SkipList<KeyTemplate, ValueTemplate>::randomLevel() {
    std::uniform_int_distribution<size_t> levelDistribution(0, MAX_LEVEL_NUMBER);
    return levelDistribution(generator);
}

// Find the node with the specified key.
// 查找指定 Key 的节点。未找到时返回 nullptr，不返回头尾哨兵。
template <typename KeyTemplate, typename ValueTemplate>
SkipListNode<KeyTemplate, ValueTemplate>*
SkipList<KeyTemplate, ValueTemplate>::findNode(const KeyTemplate& key) const {
    Node* current = head.get();
    Node* tailNode = tail.get();
    if (current == nullptr || current->forward.empty()) {
        return nullptr;
    }

    size_t level = currentMaxLevel;
    if (level > MAX_LEVEL_NUMBER) {
        level = MAX_LEVEL_NUMBER;
    }
    if (level >= current->forward.size()) {
        level = current->forward.size() - 1;
    }

    while (true) {
        while (level < current->forward.size() && current->forward[level] != nullptr &&
               current->forward[level] != tailNode && current->forward[level]->key < key) {
            current = current->forward[level];
        }
        if (level == 0) {
            break;
        }
        --level;
    }

    if (current->forward.empty()) {
        return nullptr;
    }
    current = current->forward[0];
    if (current == nullptr || current == tailNode) {
        return nullptr;
    }
    return current->key == key ? current : nullptr;
}

// Destroy all nodes.
// 释放所有节点
template <typename KeyTemplate, typename ValueTemplate>
void SkipList<KeyTemplate, ValueTemplate>::destroy() {
    ownedNodes.clear();
    head.reset();
    tail.reset();
    currentSize = 0;
    currentMaxLevel = 0;
}

// Insert or update a key-value pair.
// 插入或更新键值对。新节点的最大层下标取自 randomLevel()，范围是 0 .. 15。
template <typename KeyTemplate, typename ValueTemplate>
void SkipList<KeyTemplate, ValueTemplate>::insert(const KeyTemplate& key,
                                                  const ValueTemplate& value) {
    if (head == nullptr || tail == nullptr || head->forward.empty()) {
        return;
    }

    Node* tailNode = tail.get();
    std::vector<Node*> update(MAX_LEVEL_NUMBER + 1, head.get());
    size_t level = currentMaxLevel;
    if (level > MAX_LEVEL_NUMBER) {
        level = MAX_LEVEL_NUMBER;
    }

    Node* current = head.get();
    while (true) {
        while (level < current->forward.size() && current->forward[level] != nullptr &&
               current->forward[level] != tailNode && current->forward[level]->key < key) {
            current = current->forward[level];
        }
        update[level] = current;
        if (level == 0) {
            break;
        }
        --level;
    }

    Node* next = current->forward.empty() ? nullptr : current->forward[0];
    if (next != nullptr && next != tailNode && next->key == key) {
        next->value = value;
        return;
    }

    const size_t newLevel = randomLevel();
    ownedNodes.push_back(std::make_unique<Node>(key, value, newLevel));
    Node* node = ownedNodes.back().get();
    for (size_t i = 0; i <= newLevel; ++i) {
        node->forward[i] = update[i]->forward[i];
        update[i]->forward[i] = node;
    }
    if (newLevel > currentMaxLevel) {
        currentMaxLevel = newLevel;
    }
    ++currentSize;
}

// Get the value associated with the specified key.
// 获取指定 Key 对应的 Value
template <typename KeyTemplate, typename ValueTemplate>
std::optional<ValueTemplate>
SkipList<KeyTemplate, ValueTemplate>::get(const KeyTemplate& key) const {
    Node* node = findNode(key);
    if (node == nullptr) {
        return std::nullopt;
    }
    return node->value;
}

// Erase the specified key.
// 删除指定 Key
template <typename KeyTemplate, typename ValueTemplate>
bool SkipList<KeyTemplate, ValueTemplate>::erase(const KeyTemplate& key) {
    if (head == nullptr || tail == nullptr || head->forward.empty()) {
        return false;
    }

    Node* tailNode = tail.get();
    std::vector<Node*> update(MAX_LEVEL_NUMBER + 1, head.get());
    size_t level = currentMaxLevel;
    if (level > MAX_LEVEL_NUMBER) {
        level = MAX_LEVEL_NUMBER;
    }

    Node* current = head.get();
    while (true) {
        while (level < current->forward.size() && current->forward[level] != nullptr &&
               current->forward[level] != tailNode && current->forward[level]->key < key) {
            current = current->forward[level];
        }
        update[level] = current;
        if (level == 0) {
            break;
        }
        --level;
    }

    Node* target = current->forward.empty() ? nullptr : current->forward[0];
    if (target == nullptr || target == tailNode || target->key != key) {
        return false;
    }

    for (size_t i = 0; i <= MAX_LEVEL_NUMBER; ++i) {
        if (i >= update[i]->forward.size() || update[i]->forward[i] != target) {
            continue;
        }
        if (i < target->forward.size()) {
            update[i]->forward[i] = target->forward[i];
        } else {
            update[i]->forward[i] = tailNode;
        }
    }
    for (auto owned = ownedNodes.begin(); owned != ownedNodes.end(); ++owned) {
        if (owned->get() == target) {
            ownedNodes.erase(owned);
            break;
        }
    }
    if (currentSize > 0) {
        --currentSize;
    }

    while (
        currentMaxLevel > 0 && currentMaxLevel <= MAX_LEVEL_NUMBER &&
        currentMaxLevel < head->forward.size() &&
        (head->forward[currentMaxLevel] == nullptr || head->forward[currentMaxLevel] == tailNode)) {
        --currentMaxLevel;
    }
    return true;
}

// Check whether the specified key exists.
// 判断指定 Key 是否存在
template <typename KeyTemplate, typename ValueTemplate>
bool SkipList<KeyTemplate, ValueTemplate>::contains(const KeyTemplate& key) const {
    return findNode(key) != nullptr;
}

// Get the current number of elements.
// 获取当前元素数量
template <typename KeyTemplate, typename ValueTemplate>
size_t SkipList<KeyTemplate, ValueTemplate>::size() const {
    return currentSize;
}

// Check whether the SkipList is empty.
// 判断跳表是否为空
template <typename KeyTemplate, typename ValueTemplate>
bool SkipList<KeyTemplate, ValueTemplate>::empty() const {
    return currentSize == 0;
}

// Clear all elements.
// 清空数据节点，保留头尾哨兵。头节点的 0 .. 15 层重新指向尾节点。
template <typename KeyTemplate, typename ValueTemplate>
void SkipList<KeyTemplate, ValueTemplate>::clear() {
    if (head == nullptr) {
        currentSize = 0;
        currentMaxLevel = 0;
        return;
    }

    ownedNodes.clear();
    for (size_t i = 0; i <= MAX_LEVEL_NUMBER && i < head->forward.size(); ++i) {
        head->forward[i] = tail.get();
    }
    currentSize = 0;
    currentMaxLevel = 0;
}

// Scan the key range [startKey, endKey].
// 扫描指定 Key 范围，包含起始和结束 Key。
template <typename KeyTemplate, typename ValueTemplate>
std::vector<std::pair<KeyTemplate, ValueTemplate>>
SkipList<KeyTemplate, ValueTemplate>::scan(const KeyTemplate& startKey,
                                           const KeyTemplate& endKey) const {
    std::vector<std::pair<KeyTemplate, ValueTemplate>> result;
    Node* tailNode = tail.get();
    if (head == nullptr || tailNode == nullptr || head->forward.empty() || endKey < startKey) {
        return result;
    }

    size_t level = currentMaxLevel;
    if (level > MAX_LEVEL_NUMBER) {
        level = MAX_LEVEL_NUMBER;
    }

    Node* current = head.get();
    while (true) {
        while (level < current->forward.size() && current->forward[level] != nullptr &&
               current->forward[level] != tailNode && current->forward[level]->key < startKey) {
            current = current->forward[level];
        }
        if (level == 0) {
            break;
        }
        --level;
    }

    current = current->forward.empty() ? nullptr : current->forward[0];
    while (current != nullptr && current != tailNode && !(endKey < current->key)) {
        result.emplace_back(current->key, current->value);
        current = current->forward.empty() ? nullptr : current->forward[0];
    }
    return result;
}
