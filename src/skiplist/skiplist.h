#pragma once

#include <vector>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <random>
#include <utility>

template <typename KeyTemplate, typename ValueTemplate> struct SkipListNode {
    KeyTemplate key;
    ValueTemplate value;

    // Maximum size of the Key and Value.
    // Key 的最大大小限定 4 KB，Value 的最大大小限定 1 MB。
    static const std::size_t MAX_KEY_SIZE = 4 * 1024;          // 4KB
    static const std::size_t MAX_VALUE_SIZE = 1 * 1024 * 1024; // 1MB

    // The List of next node, starting from Level 0.
    // forward[0] represents next node on Level 0.
    // forward[1] represents next node on Level 1.
    // 用于表示后续节点的向量，其下标即为对应层级的后续节点。
    std::vector<SkipListNode<KeyTemplate, ValueTemplate>*> forward;

    SkipListNode(const KeyTemplate& key, const ValueTemplate& value, size_t level);
};

template <typename KeyTemplate, typename ValueTemplate> class SkipList {
  private:
    // The maximum level of the SkipList.
    // 跳表的最大层级（下标）
    static constexpr size_t MAX_LEVEL_NUMBER = 15;

    using Node = SkipListNode<KeyTemplate, ValueTemplate>;

    // The head node of the SkipList.
    // 跳表的头节点，用于表示跳表的起点，不存储实际数据。SkipList 拥有该节点。
    std::unique_ptr<Node> head;

    // The tail node of the SkipList.
    // 跳表的尾节点，用于表示跳表的终点，不存储实际数据。SkipList 拥有该节点。
    std::unique_ptr<Node> tail;

    // Data nodes owned by the SkipList. forward only stores non-owning links.
    // 数据节点由跳表拥有。forward 只保存不拥有所有权的后继。
    std::vector<std::unique_ptr<Node>> ownedNodes;

    // Current maximum level.
    // 当前最高层级（下标），下标从 0 开始，最大到 MAX_LEVEL_NUMBER 结束。
    size_t currentMaxLevel;

    // Current size.
    // 当前元素数量
    size_t currentSize;

    // Random number generator.
    // 随机数生成器
    std::mt19937 generator;

    // Randomly generate the height of the node.
    // 随机生成节点高度，0 到 MAX_LEVEL_NUMBER 之间。
    size_t randomLevel();

    // Find the node with the specified key.
    // 查找指定 Key 的节点
    SkipListNode<KeyTemplate, ValueTemplate>* findNode(const KeyTemplate& key) const;

    // Destroy all nodes.
    // 释放所有节点
    void destroy();

  public:
    // The constructor of SkipList, with no key and value.
    // 构造函数
    SkipList();

    // The constructor of SkipList with a given key and value.
    // 构造函数，带有一个键和值
    SkipList(const KeyTemplate& key, const ValueTemplate& value);

    // The destructor of SkipList.
    // 析构函数
    ~SkipList();

    // Disable copy and move operations.
    // 禁止拷贝和移动
    SkipList(const SkipList&) = delete;
    SkipList& operator=(const SkipList&) = delete;
    SkipList(SkipList&&) = delete;
    SkipList& operator=(SkipList&&) = delete;

    // Insert or update a key-value pair.
    // 插入或更新键值对
    void insert(const KeyTemplate& key, const ValueTemplate& value);

    // Get the value associated with the specified key.
    // 查询指定 Key 对应的 Value
    std::optional<ValueTemplate> get(const KeyTemplate& key) const;

    // Erase the specified key.
    // 删除指定 Key
    bool erase(const KeyTemplate& key);

    // Check whether the specified key exists.
    // 判断指定 Key 是否存在
    bool contains(const KeyTemplate& key) const;

    // Get the current number of elements.
    // 获取当前元素数量
    size_t size() const;

    // Scan the key range [startKey, endKey].
    // 扫描指定 Key 范围，包含起始和结束 Key。
    std::vector<std::pair<KeyTemplate, ValueTemplate>> scan(const KeyTemplate& startKey,
                                                            const KeyTemplate& endKey) const;

    // Check whether the SkipList is empty.
    // 判断跳表是否为空
    bool empty() const;

    // Clear all elements.
    // 清空跳表
    void clear();
};
