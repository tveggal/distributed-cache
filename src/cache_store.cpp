#include "dcache/cache_store.hpp"

#include <stdexcept>

namespace dcache {

CacheStore::CacheStore(std::size_t capacity) : capacity_(capacity) {
    if (capacity_ == 0) {
        throw std::invalid_argument("Cache capacity must be greater than zero");
    }
}

void CacheStore::set(const std::string& key, const std::string& value, std::uint64_t ttl_ms) {
    if (key.empty()) {
        throw std::invalid_argument("Cache key must not be empty");
    }

    std::lock_guard lock(mutex_);
    ++sets_;
    const auto now = Clock::now();
    const auto expiry = [now, ttl_ms]() {
        if (ttl_ms == 0) {
            return Clock::time_point{};
        }
        const auto max_safe_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            Clock::time_point::max() - now).count();
        if (ttl_ms > static_cast<std::uint64_t>(max_safe_ms)) {
            return Clock::time_point::max();
        }
        return now + std::chrono::milliseconds(static_cast<std::chrono::milliseconds::rep>(ttl_ms));
    }();
    auto it = entries_.find(key);
    if (it != entries_.end() && is_expired(it->second, now)) {
        remove_entry(it);
        ++expirations_;
        it = entries_.end();
    }

    if (it != entries_.end()) {
        it->second.value = value;
        it->second.has_expiry = ttl_ms > 0;
        it->second.expires_at = expiry;
        touch(it);
        return;
    }

    if (entries_.size() >= capacity_) {
        const auto lru_key = lru_.back();
        auto lru_it = entries_.find(lru_key);
        if (lru_it != entries_.end()) {
            remove_entry(lru_it);
            ++evictions_;
        }
    }

    lru_.push_front(key);
    Entry entry;
    entry.value = value;
    entry.has_expiry = ttl_ms > 0;
    entry.expires_at = expiry;
    entry.lru_position = lru_.begin();
    entries_.emplace(key, std::move(entry));
}

std::optional<std::string> CacheStore::get(const std::string& key) {
    std::lock_guard lock(mutex_);
    auto it = entries_.find(key);
    if (it == entries_.end()) {
        ++misses_;
        return std::nullopt;
    }
    if (is_expired(it->second, Clock::now())) {
        remove_entry(it);
        ++expirations_;
        ++misses_;
        return std::nullopt;
    }
    ++hits_;
    touch(it);
    return it->second.value;
}

bool CacheStore::erase(const std::string& key) {
    std::lock_guard lock(mutex_);
    auto it = entries_.find(key);
    if (it == entries_.end()) {
        return false;
    }
    remove_entry(it);
    ++deletes_;
    return true;
}

StoreStats CacheStore::stats() const {
    std::lock_guard lock(mutex_);
    return StoreStats{entries_.size(), hits_, misses_, sets_, deletes_, evictions_, expirations_};
}

void CacheStore::touch(typename std::unordered_map<std::string, Entry>::iterator it) {
    lru_.splice(lru_.begin(), lru_, it->second.lru_position);
    it->second.lru_position = lru_.begin();
}

void CacheStore::remove_entry(typename std::unordered_map<std::string, Entry>::iterator it) {
    lru_.erase(it->second.lru_position);
    entries_.erase(it);
}

bool CacheStore::is_expired(const Entry& entry, Clock::time_point now) const {
    return entry.has_expiry && now >= entry.expires_at;
}

} // namespace dcache
