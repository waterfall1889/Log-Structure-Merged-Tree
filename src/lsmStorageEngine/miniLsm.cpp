// miniLsm.cpp

#include "lsmStorageEngine/miniLsm.h"

#include <chrono>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <utility>

MiniLsm::MiniLsm(std::shared_ptr<LsmStorageInner> inner) : inner_(std::move(inner)) {
    if (!inner_) {
        throw std::invalid_argument("LsmStorageInner must not be null");
    }
    flush_thread_ = std::thread([this] { flushLoop(); });
}

MiniLsm::~MiniLsm() {
    try {
        close();
    } catch (...) {
    }
}

std::shared_ptr<MiniLsm> MiniLsm::open(const std::filesystem::path& path,
                                       LsmStorageOptions options) {
    auto inner = LsmStorageInner::open(path, options);
    return std::make_shared<MiniLsm>(std::move(inner));
}

void MiniLsm::close() {
    {
        std::lock_guard lock(flush_cv_mutex_);
        flush_stop_ = true;
    }
    flush_cv_.notify_all();

    std::lock_guard joinLock(flush_thread_mutex_);
    if (flush_thread_.joinable()) {
        flush_thread_.join();
    }
}

void MiniLsm::put(std::span<const uint8_t> key, std::span<const uint8_t> value) {
    inner_->put(key, value);
}

void MiniLsm::del(std::span<const uint8_t> key) {
    inner_->del(key);
}

std::optional<std::vector<uint8_t>> MiniLsm::get(std::span<const uint8_t> key) const {
    return inner_->get(key);
}

FusedIterator<LsmIterator> MiniLsm::scan(const Bound& lower, const Bound& upper) const {
    return inner_->scan(lower, upper);
}

std::shared_ptr<LsmStorageInner> MiniLsm::inner() const noexcept {
    return inner_;
}

void MiniLsm::flushLoop() {
    while (true) {
        {
            std::unique_lock lock(flush_cv_mutex_);
            const bool stopped = flush_cv_.wait_for(lock, std::chrono::milliseconds(50),
                                                    [this] { return flush_stop_; });
            if (stopped) {
                return;
            }
        }
        try {
            inner_->triggerFlush();
        } catch (const std::exception& ex) {
            std::cerr << "flush failed: " << ex.what() << '\n';
        } catch (...) {
            std::cerr << "flush failed: unknown error\n";
        }
    }
}
