#include "dcache/cluster_client.hpp"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void usage(const char* program) {
    std::cerr
        << "Usage:\n"
        << "  " << program << " --nodes HOST:PORT[,HOST:PORT...] [--replicas N] set KEY VALUE [TTL_MS]\n"
        << "  " << program << " --nodes HOST:PORT[,HOST:PORT...] [--replicas N] get KEY\n"
        << "  " << program << " --nodes HOST:PORT[,HOST:PORT...] [--replicas N] del KEY\n"
        << "  " << program << " --nodes HOST:PORT[,HOST:PORT...] ping\n"
        << "  " << program << " --nodes HOST:PORT[,HOST:PORT...] stats\n\n"
        << "Use --nodes-file PATH instead of --nodes to read one endpoint per line.\n";
}

std::uint64_t parse_non_negative(const std::string& text, const std::string& label) {
    if (text.empty() || text.front() == '-') {
        throw std::invalid_argument(label + " must be a non-negative integer");
    }
    std::size_t consumed = 0;
    const auto value = std::stoull(text, &consumed);
    if (consumed != text.size()) {
        throw std::invalid_argument(label + " must be an integer");
    }
    return value;
}

} // namespace

int main(int argc, char* argv[]) {
    try {
        std::string nodes_argument;
        std::string nodes_file;
        std::size_t replicas = 2;
        int index = 1;
        while (index < argc) {
            const std::string argument = argv[index];
            if (argument == "--nodes" && index + 1 < argc) {
                nodes_argument = argv[index + 1];
                index += 2;
            } else if (argument == "--nodes-file" && index + 1 < argc) {
                nodes_file = argv[index + 1];
                index += 2;
            } else if (argument == "--replicas" && index + 1 < argc) {
                replicas = static_cast<std::size_t>(parse_non_negative(argv[index + 1], "replicas"));
                if (replicas == 0) {
                    throw std::invalid_argument("replicas must be greater than zero");
                }
                index += 2;
            } else {
                break;
            }
        }

        if (index >= argc || (nodes_argument.empty() == nodes_file.empty())) {
            usage(argv[0]);
            throw std::invalid_argument("Provide exactly one of --nodes or --nodes-file, and a command");
        }
        const auto nodes = nodes_file.empty() ? dcache::parse_endpoints(nodes_argument)
                                               : dcache::load_endpoints_file(nodes_file);
        const dcache::ClusterClient client(nodes, replicas);
        const std::string command = argv[index++];

        if (command == "set") {
            if (argc - index < 2 || argc - index > 3) {
                usage(argv[0]);
                throw std::invalid_argument("set requires KEY VALUE [TTL_MS]");
            }
            const std::string key = argv[index++];
            const std::string value = argv[index++];
            const auto ttl_ms = index < argc ? parse_non_negative(argv[index], "TTL_MS") : 0;
            const auto result = client.set(key, value, ttl_ms);
            std::cout << (result.ok ? "OK: " : "ERROR: ") << result.message << '\n';
            return result.ok ? 0 : 2;
        }

        if (command == "get") {
            if (argc - index != 1) {
                usage(argv[0]);
                throw std::invalid_argument("get requires KEY");
            }
            const auto result = client.get(argv[index]);
            if (!result.ok) {
                std::cerr << "ERROR: " << result.message << '\n';
                return 2;
            }
            if (!result.found) {
                std::cout << "(nil)\n";
                return 1;
            }
            std::cout << result.value << '\n';
            return 0;
        }

        if (command == "del") {
            if (argc - index != 1) {
                usage(argv[0]);
                throw std::invalid_argument("del requires KEY");
            }
            const auto result = client.erase(argv[index]);
            std::cout << (result.ok ? "OK: " : "ERROR: ") << result.message << '\n';
            return result.ok ? 0 : 2;
        }

        if (command == "ping" || command == "stats") {
            if (index != argc) {
                usage(argv[0]);
                throw std::invalid_argument(command + " does not take arguments");
            }
            const auto responses = command == "ping" ? client.ping_all() : client.stats_all();
            bool all_ok = true;
            for (const auto& [endpoint, response] : responses) {
                const bool ok = response.status == dcache::protocol::Status::Ok;
                all_ok = all_ok && ok;
                std::cout << endpoint.id() << "  " << (ok ? "OK" : "ERROR")
                          << "  " << response.body << '\n';
            }
            return all_ok ? 0 : 2;
        }

        usage(argv[0]);
        throw std::invalid_argument("Unknown command: " + command);
    } catch (const std::exception& error) {
        std::cerr << "cache_cli: " << error.what() << '\n';
        return 1;
    }
}
