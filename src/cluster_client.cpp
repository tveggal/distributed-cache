#include "dcache/cluster_client.hpp"

#include "dcache/net.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <stdexcept>

namespace dcache {
namespace {

std::string trim(std::string value) {
    const auto first = std::find_if_not(value.begin(), value.end(), [](unsigned char ch) {
        return std::isspace(ch) != 0;
    });
    const auto last = std::find_if_not(value.rbegin(), value.rend(), [](unsigned char ch) {
        return std::isspace(ch) != 0;
    }).base();
    if (first >= last) {
        return {};
    }
    return std::string(first, last);
}

protocol::Response error_response(const std::string& message) {
    return protocol::Response{protocol::Status::Error, message};
}

} // namespace

ClusterClient::ClusterClient(std::vector<Endpoint> nodes, std::size_t replication_factor,
                             std::size_t virtual_nodes_per_node)
    : nodes_(std::move(nodes)), replication_factor_(replication_factor),
      ring_(virtual_nodes_per_node) {
    if (nodes_.empty()) {
        throw std::invalid_argument("At least one cache node must be configured");
    }
    if (replication_factor_ == 0) {
        throw std::invalid_argument("Replication factor must be greater than zero");
    }
    for (const auto& node : nodes_) {
        ring_.add_node(node);
    }
    replication_factor_ = std::min(replication_factor_, ring_.node_count());
}

OperationResult ClusterClient::set(const std::string& key, const std::string& value,
                                   std::uint64_t ttl_ms) const {
    OperationResult result;
    const auto replicas = ring_.get_replicas(key, replication_factor_);
    result.target_nodes = replicas.size();
    for (const auto& node : replicas) {
        try {
            const auto response = net::exchange(node, protocol::Request{protocol::Op::Set, key, value, ttl_ms});
            if (response.status == protocol::Status::Ok) {
                ++result.successful_nodes;
            } else if (response.status == protocol::Status::Error) {
                result.message += node.id() + ": " + response.body + "; ";
            } else {
                result.message += node.id() + ": unexpected SET response; ";
            }
        } catch (const std::exception& error) {
            result.message += node.id() + ": " + error.what() + "; ";
        }
    }
    result.ok = result.successful_nodes == result.target_nodes;
    if (result.ok) {
        result.message = "Stored on all " + std::to_string(result.target_nodes) + " replica node(s)";
    } else {
        result.message = "Partial write: " + std::to_string(result.successful_nodes) + "/" +
                         std::to_string(result.target_nodes) + " replicas acknowledged. " + result.message;
    }
    return result;
}

OperationResult ClusterClient::get(const std::string& key) const {
    OperationResult result;
    const auto replicas = ring_.get_replicas(key, replication_factor_);
    result.target_nodes = replicas.size();
    bool saw_error = false;
    std::string errors;
    for (const auto& node : replicas) {
        try {
            const auto response = net::exchange(node, protocol::Request{protocol::Op::Get, key, {}, 0});
            if (response.status == protocol::Status::Ok) {
                result.ok = true;
                result.found = true;
                result.value = response.body;
                result.successful_nodes = 1;
                result.message = "Found on " + node.id();
                return result;
            }
            if (response.status == protocol::Status::Error) {
                saw_error = true;
                errors += node.id() + ": " + response.body + "; ";
            } else {
                ++result.successful_nodes; // A NOT_FOUND reply is still a successful contact.
            }
        } catch (const std::exception& error) {
            saw_error = true;
            errors += node.id() + ": " + error.what() + "; ";
        }
    }
    result.ok = !saw_error;
    result.found = false;
    result.message = saw_error ? "Could not verify all replicas. " + errors : "Key not found";
    return result;
}

OperationResult ClusterClient::erase(const std::string& key) const {
    OperationResult result;
    const auto replicas = ring_.get_replicas(key, replication_factor_);
    result.target_nodes = replicas.size();
    std::size_t reachable_nodes = 0;
    std::size_t deleted_nodes = 0;
    for (const auto& node : replicas) {
        try {
            const auto response = net::exchange(node, protocol::Request{protocol::Op::Delete, key, {}, 0});
            if (response.status == protocol::Status::Ok || response.status == protocol::Status::NotFound) {
                ++reachable_nodes;
                if (response.status == protocol::Status::Ok) {
                    ++deleted_nodes;
                }
            } else {
                result.message += node.id() + ": " + response.body + "; ";
            }
        } catch (const std::exception& error) {
            result.message += node.id() + ": " + error.what() + "; ";
        }
    }
    result.successful_nodes = reachable_nodes;
    result.found = deleted_nodes > 0;
    result.ok = reachable_nodes == result.target_nodes;
    if (result.ok) {
        result.message = result.found ? "Deleted from " + std::to_string(deleted_nodes) + " replica node(s)"
                                      : "Key was not present on any replica";
    } else {
        result.message = "Delete reached " + std::to_string(reachable_nodes) + "/" +
                         std::to_string(result.target_nodes) + " replicas. " + result.message;
    }
    return result;
}

std::vector<std::pair<Endpoint, protocol::Response>> ClusterClient::ping_all() const {
    std::vector<std::pair<Endpoint, protocol::Response>> responses;
    responses.reserve(nodes_.size());
    for (const auto& node : nodes_) {
        try {
            responses.emplace_back(node, net::exchange(node, protocol::Request{protocol::Op::Ping, {}, {}, 0}));
        } catch (const std::exception& error) {
            responses.emplace_back(node, error_response(error.what()));
        }
    }
    return responses;
}

std::vector<std::pair<Endpoint, protocol::Response>> ClusterClient::stats_all() const {
    std::vector<std::pair<Endpoint, protocol::Response>> responses;
    responses.reserve(nodes_.size());
    for (const auto& node : nodes_) {
        try {
            responses.emplace_back(node, net::exchange(node, protocol::Request{protocol::Op::Stats, {}, {}, 0}));
        } catch (const std::exception& error) {
            responses.emplace_back(node, error_response(error.what()));
        }
    }
    return responses;
}

std::vector<Endpoint> parse_endpoints(const std::string& comma_separated) {
    std::vector<Endpoint> endpoints;
    std::size_t start = 0;
    while (start <= comma_separated.size()) {
        const auto comma = comma_separated.find(',', start);
        auto token = trim(comma_separated.substr(start, comma == std::string::npos ? std::string::npos : comma - start));
        if (!token.empty()) {
            std::string host;
            std::string port_text;
            if (token.front() == '[') {
                const auto close = token.find(']');
                if (close == std::string::npos || close + 1 >= token.size() || token[close + 1] != ':') {
                    throw std::invalid_argument("Invalid endpoint: " + token + " (expected [IPv6]:port)");
                }
                host = token.substr(1, close - 1);
                port_text = token.substr(close + 2);
            } else {
                const auto colon = token.rfind(':');
                if (colon == std::string::npos) {
                    throw std::invalid_argument("Invalid endpoint: " + token + " (expected host:port)");
                }
                host = token.substr(0, colon);
                port_text = token.substr(colon + 1);
            }
            if (host.empty() || port_text.empty()) {
                throw std::invalid_argument("Invalid endpoint: " + token);
            }
            std::size_t consumed = 0;
            const auto port_value = std::stoul(port_text, &consumed);
            if (consumed != port_text.size() || port_value == 0 || port_value > 65535) {
                throw std::invalid_argument("Invalid port in endpoint: " + token);
            }
            endpoints.push_back(Endpoint{host, static_cast<std::uint16_t>(port_value)});
        }
        if (comma == std::string::npos) {
            break;
        }
        start = comma + 1;
    }
    if (endpoints.empty()) {
        throw std::invalid_argument("No valid cache nodes were supplied");
    }
    return endpoints;
}

std::vector<Endpoint> load_endpoints_file(const std::string& path) {
    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error("Could not open node configuration file: " + path);
    }
    std::vector<Endpoint> endpoints;
    std::string line;
    std::size_t line_number = 0;
    while (std::getline(input, line)) {
        ++line_number;
        line = trim(line);
        if (line.empty() || line[0] == '#') {
            continue;
        }
        try {
            auto parsed = parse_endpoints(line);
            endpoints.insert(endpoints.end(), parsed.begin(), parsed.end());
        } catch (const std::exception& error) {
            throw std::runtime_error(path + ":" + std::to_string(line_number) + ": " + error.what());
        }
    }
    if (endpoints.empty()) {
        throw std::runtime_error("No cache nodes found in configuration file: " + path);
    }
    return endpoints;
}

} // namespace dcache
