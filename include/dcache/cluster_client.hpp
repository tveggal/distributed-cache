#pragma once

#include "dcache/endpoint.hpp"
#include "dcache/hash_ring.hpp"
#include "dcache/protocol.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace dcache {

struct OperationResult {
    bool ok{false};
    bool found{false};
    std::string value;
    std::string message;
    std::size_t successful_nodes{0};
    std::size_t target_nodes{0};
};

class ClusterClient {
public:
    ClusterClient(std::vector<Endpoint> nodes, std::size_t replication_factor = 2,
                  std::size_t virtual_nodes_per_node = 128);

    OperationResult set(const std::string& key, const std::string& value, std::uint64_t ttl_ms = 0) const;
    OperationResult get(const std::string& key) const;
    OperationResult erase(const std::string& key) const;
    std::vector<std::pair<Endpoint, protocol::Response>> ping_all() const;
    std::vector<std::pair<Endpoint, protocol::Response>> stats_all() const;

private:
    std::vector<Endpoint> nodes_;
    std::size_t replication_factor_;
    ConsistentHashRing ring_;
};

std::vector<Endpoint> parse_endpoints(const std::string& comma_separated);
std::vector<Endpoint> load_endpoints_file(const std::string& path);

} // namespace dcache
