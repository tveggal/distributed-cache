#include "dcache/hash_ring.hpp"

#include <stdexcept>
#include <string>
#include <unordered_set>

namespace dcache {

std::uint64_t stable_hash(std::string_view text) noexcept {
    std::uint64_t hash = 14695981039346656037ULL;
    for (const unsigned char character : text) {
        hash ^= character;
        hash *= 1099511628211ULL;
    }
    // Final avalanche helps distribute nearby inputs around the 64-bit ring.
    hash ^= hash >> 33U;
    hash *= 0xff51afd7ed558ccdULL;
    hash ^= hash >> 33U;
    hash *= 0xc4ceb9fe1a85ec53ULL;
    hash ^= hash >> 33U;
    return hash;
}

ConsistentHashRing::ConsistentHashRing(std::size_t virtual_nodes_per_node)
    : virtual_nodes_per_node_(virtual_nodes_per_node) {
    if (virtual_nodes_per_node_ == 0) {
        throw std::invalid_argument("At least one virtual node is required");
    }
}

void ConsistentHashRing::add_node(const Endpoint& endpoint) {
    if (endpoint.host.empty() || endpoint.port == 0) {
        throw std::invalid_argument("A cache node must have a host and a non-zero port");
    }
    for (const auto& node : nodes_) {
        if (node == endpoint) {
            return;
        }
    }
    nodes_.push_back(endpoint);
    for (std::size_t index = 0; index < virtual_nodes_per_node_; ++index) {
        const auto token = endpoint.id() + "#" + std::to_string(index);
        ring_.emplace(stable_hash(token), endpoint);
    }
}

std::vector<Endpoint> ConsistentHashRing::get_replicas(const std::string& key, std::size_t count) const {
    if (nodes_.empty()) {
        throw std::runtime_error("Cannot route a key: no cache nodes are configured");
    }
    if (count == 0) {
        throw std::invalid_argument("Replica count must be greater than zero");
    }

    std::vector<Endpoint> result;
    result.reserve(count < nodes_.size() ? count : nodes_.size());
    std::unordered_set<std::string> seen;
    auto it = ring_.lower_bound(stable_hash(key));
    if (it == ring_.end()) {
        it = ring_.begin();
    }
    const auto start = it;
    do {
        const auto& endpoint = it->second;
        if (seen.insert(endpoint.id()).second) {
            result.push_back(endpoint);
            if (result.size() == count || result.size() == nodes_.size()) {
                break;
            }
        }
        ++it;
        if (it == ring_.end()) {
            it = ring_.begin();
        }
    } while (it != start);
    return result;
}

std::size_t ConsistentHashRing::node_count() const noexcept {
    return nodes_.size();
}

} // namespace dcache
