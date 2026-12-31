#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <list>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>

namespace dcache {

struct StoreStats {
    std::size_t items{0};
    std::uint64_t hits{0};
    std::uint64_t misses{0};
    std::uint64_t sets{0};
    std::uint64_t deletes{0};
    std::uint64_t evictions{0};
    std::uint64_t expirations{0};
};

class CacheStore {
public:
    explicit CacheStore(std::size_t capacity);

    // ttl_ms == 0 means that the key does not expire.
    void set(const std::string& key, const std::string& value, std::uint64_t ttl_ms = 0);
    std::optional<std::string> get(const std::string& key);
    bool erase(const std::string& key);
    [[nodiscard]] StoreStats stats() const;

private:
    using Clock = std::chrono::steady_clock;

    struct Entry {
        std::string value;
        bool has_expiry{false};
        Clock::time_point expires_at{};
        std::list<std::string>::iterator lru_position;
    };

    void touch(typename std::unordered_map<std::string, Entry>::iterator it);
    void remove_entry(typename std::unordered_map<std::string, Entry>::iterator it);
    bool is_expired(const Entry& entry, Clock::time_point now) const;

    const std::size_t capacity_;
    mutable std::mutex mutex_;
    std::unordered_map<std::string, Entry> entries_;
    std::list<std::string> lru_; // Most recently used at the front.

    std::uint64_t hits_{0};
    std::uint64_t misses_{0};
    std::uint64_t sets_{0};
    std::uint64_t deletes_{0};
    std::uint64_t evictions_{0};
    std::uint64_t expirations_{0};
};

} // namespace dcache
