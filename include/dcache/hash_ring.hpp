#pragma once

#include "dcache/endpoint.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <string_view>
#include <vector>

namespace dcache {

std::uint64_t stable_hash(std::string_view text) noexcept;

class ConsistentHashRing {
public:
    explicit ConsistentHashRing(std::size_t virtual_nodes_per_node = 128);
    void add_node(const Endpoint& endpoint);
    [[nodiscard]] std::vector<Endpoint> get_replicas(const std::string& key, std::size_t count) const;
    [[nodiscard]] std::size_t node_count() const noexcept;

private:
    std::size_t virtual_nodes_per_node_;
    std::map<std::uint64_t, Endpoint> ring_;
    std::vector<Endpoint> nodes_;
};

} // namespace dcache
