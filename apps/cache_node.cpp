#include "dcache/cache_store.hpp"
#include "dcache/net.hpp"
#include "dcache/protocol.hpp"

#include <atomic>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <poll.h>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#include <sys/socket.h>
#include <unistd.h>

namespace {

volatile std::sig_atomic_t g_stop = 0;

void handle_signal(int) {
    g_stop = 1;
}

std::string stats_json(const dcache::StoreStats& stats) {
    return "{\"items\":" + std::to_string(stats.items) +
           ",\"hits\":" + std::to_string(stats.hits) +
           ",\"misses\":" + std::to_string(stats.misses) +
           ",\"sets\":" + std::to_string(stats.sets) +
           ",\"deletes\":" + std::to_string(stats.deletes) +
           ",\"evictions\":" + std::to_string(stats.evictions) +
           ",\"expirations\":" + std::to_string(stats.expirations) + "}";
}

dcache::protocol::Response process_request(dcache::CacheStore& store,
                                           const dcache::protocol::Request& request) {
    using dcache::protocol::Op;
    using dcache::protocol::Response;
    using dcache::protocol::Status;

    switch (request.op) {
    case Op::Set:
        store.set(request.key, request.value, request.ttl_ms);
        return Response{Status::Ok, "STORED"};
    case Op::Get: {
        auto value = store.get(request.key);
        if (!value.has_value()) {
            return Response{Status::NotFound, {}};
        }
        return Response{Status::Ok, *value};
    }
    case Op::Delete:
        return store.erase(request.key) ? Response{Status::Ok, "DELETED"}
                                        : Response{Status::NotFound, "NOT_FOUND"};
    case Op::Ping:
        return Response{Status::Ok, "PONG"};
    case Op::Stats:
        return Response{Status::Ok, stats_json(store.stats())};
    }
    return Response{Status::Error, "Unsupported operation"};
}

void handle_client(int client_fd, dcache::CacheStore& store) {
    try {
        while (true) {
            std::vector<std::uint8_t> payload;
            if (!dcache::net::receive_frame(client_fd, payload)) {
                break;
            }
            dcache::protocol::Response response;
            try {
                const auto request = dcache::protocol::decode_request(payload);
                response = process_request(store, request);
            } catch (const std::exception& error) {
                response = dcache::protocol::Response{dcache::protocol::Status::Error, error.what()};
            }
            dcache::net::send_frame(client_fd, dcache::protocol::encode_response(response));
        }
    } catch (const std::exception&) {
        // A disconnected or malformed client should not terminate the cache node.
    }
    dcache::net::close_socket(client_fd);
}

std::uint64_t parse_positive(const std::string& text, const std::string& label) {
    if (text.empty() || text.front() == '-') {
        throw std::invalid_argument(label + " must be a positive integer");
    }
    std::size_t consumed = 0;
    const auto value = std::stoull(text, &consumed);
    if (consumed != text.size() || value == 0) {
        throw std::invalid_argument(label + " must be a positive integer");
    }
    return value;
}

void print_usage(const char* program) {
    std::cerr << "Usage: " << program << " --port PORT [--bind HOST] [--capacity ITEMS]\n";
}

} // namespace

int main(int argc, char* argv[]) {
    try {
        std::uint16_t port = 0;
        std::string bind_host = "0.0.0.0";
        std::size_t capacity = 100000;
        for (int index = 1; index < argc; ++index) {
            const std::string argument = argv[index];
            if (argument == "--port" && index + 1 < argc) {
                const auto value = parse_positive(argv[++index], "port");
                if (value > 65535) {
                    throw std::invalid_argument("port must be between 1 and 65535");
                }
                port = static_cast<std::uint16_t>(value);
            } else if (argument == "--bind" && index + 1 < argc) {
                bind_host = argv[++index];
            } else if (argument == "--capacity" && index + 1 < argc) {
                capacity = static_cast<std::size_t>(parse_positive(argv[++index], "capacity"));
            } else if (argument == "--help" || argument == "-h") {
                print_usage(argv[0]);
                return 0;
            } else {
                print_usage(argv[0]);
                throw std::invalid_argument("Unknown or incomplete argument: " + argument);
            }
        }
        if (port == 0) {
            print_usage(argv[0]);
            throw std::invalid_argument("--port is required");
        }

        std::signal(SIGINT, handle_signal);
        std::signal(SIGTERM, handle_signal);

        dcache::CacheStore store(capacity);
        const int listening_fd = dcache::net::create_listening_socket(bind_host, port);
        std::cout << "Cache node listening on " << bind_host << ':' << port
                  << " (capacity=" << capacity << "). Press Ctrl+C to stop.\n";

        while (!g_stop) {
            pollfd descriptor{};
            descriptor.fd = listening_fd;
            descriptor.events = POLLIN;
            const int ready = ::poll(&descriptor, 1, 500);
            if (ready < 0) {
                if (g_stop) {
                    break;
                }
                continue;
            }
            if (ready == 0 || (descriptor.revents & POLLIN) == 0) {
                continue;
            }
            const int client_fd = ::accept(listening_fd, nullptr, nullptr);
            if (client_fd < 0) {
                if (g_stop) {
                    break;
                }
                continue;
            }
            std::thread(handle_client, client_fd, std::ref(store)).detach();
        }

        dcache::net::close_socket(listening_fd);
        std::cout << "Cache node on port " << port << " stopped.\n";
    } catch (const std::exception& error) {
        std::cerr << "cache_node: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
