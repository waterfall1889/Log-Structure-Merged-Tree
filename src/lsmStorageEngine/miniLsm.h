// miniLsm.h
// LsmStorageInner 的外层封装，负责管理后台定时刷盘线程与优雅关闭。

#pragma once

#include "common/bound.h"
#include "iterators/fusedIterator.h"
#include "lsmStorageEngine/lsmIterator.h"
#include "lsmStorageEngine/lsmStorageInner.h"
#include "lsmStorageEngine/lsmStorageOptions.h"

#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <thread>
#include <vector>

class MiniLsm {
  public:
    explicit MiniLsm(std::shared_ptr<LsmStorageInner> inner);
    ~MiniLsm();

    MiniLsm(const MiniLsm&) = delete;
    MiniLsm& operator=(const MiniLsm&) = delete;
    MiniLsm(MiniLsm&&) = delete;
    MiniLsm& operator=(MiniLsm&&) = delete;

    static std::shared_ptr<MiniLsm> open(const std::filesystem::path& path,
                                         LsmStorageOptions options);

    // 幂等关闭：通知后台刷盘线程停止并等待其退出。
    void close();

    void put(std::span<const uint8_t> key, std::span<const uint8_t> value);
    void del(std::span<const uint8_t> key);
    std::optional<std::vector<uint8_t>> get(std::span<const uint8_t> key) const;
    FusedIterator<LsmIterator> scan(const Bound& lower, const Bound& upper) const;

    std::shared_ptr<LsmStorageInner> inner() const noexcept;

  private:
    void flushLoop();

    std::shared_ptr<LsmStorageInner> inner_;
    std::mutex flush_cv_mutex_;
    std::condition_variable flush_cv_;
    bool flush_stop_{false};
    std::mutex flush_thread_mutex_;
    std::thread flush_thread_;
};
