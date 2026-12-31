#include "dcache/net.hpp"

#include <cerrno>
#include <cstring>
#include <netdb.h>
#include <stdexcept>
#include <string>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

namespace dcache::net {
namespace {

void send_all(int socket_fd, const std::uint8_t* data, std::size_t size) {
    std::size_t sent = 0;
    while (sent < size) {
#ifdef MSG_NOSIGNAL
        const auto result = ::send(socket_fd, data + sent, size - sent, MSG_NOSIGNAL);
#else
        const auto result = ::send(socket_fd, data + sent, size - sent, 0);
#endif
        if (result < 0) {
            if (errno == EINTR) {
                continue;
            }
            throw std::runtime_error("Socket send failed: " + std::string(std::strerror(errno)));
        }
        if (result == 0) {
            throw std::runtime_error("Socket closed while sending");
        }
        sent += static_cast<std::size_t>(result);
    }
}

bool receive_exact(int socket_fd, std::uint8_t* data, std::size_t size, bool allow_clean_eof) {
    std::size_t received = 0;
    while (received < size) {
        const auto result = ::recv(socket_fd, data + received, size - received, 0);
        if (result == 0) {
            if (allow_clean_eof && received == 0) {
                return false;
            }
            throw std::runtime_error("Socket closed during frame reception");
        }
        if (result < 0) {
            if (errno == EINTR) {
                continue;
            }
            throw std::runtime_error("Socket receive failed: " + std::string(std::strerror(errno)));
        }
        received += static_cast<std::size_t>(result);
    }
    return true;
}

std::uint32_t read_u32_be(const std::uint8_t* bytes) {
    return (static_cast<std::uint32_t>(bytes[0]) << 24U) |
           (static_cast<std::uint32_t>(bytes[1]) << 16U) |
           (static_cast<std::uint32_t>(bytes[2]) << 8U) |
           static_cast<std::uint32_t>(bytes[3]);
}

} // namespace

int connect_tcp(const Endpoint& endpoint) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    addrinfo* results = nullptr;
    const auto service = std::to_string(endpoint.port);
    const int lookup = ::getaddrinfo(endpoint.host.c_str(), service.c_str(), &hints, &results);
    if (lookup != 0) {
        throw std::runtime_error("Address lookup failed for " + endpoint.id() + ": " + gai_strerror(lookup));
    }

    int connected_fd = -1;
    std::string last_error = "unable to connect";
    for (auto* current = results; current != nullptr; current = current->ai_next) {
        const int fd = ::socket(current->ai_family, current->ai_socktype, current->ai_protocol);
        if (fd < 0) {
            last_error = std::strerror(errno);
            continue;
        }
        if (::connect(fd, current->ai_addr, current->ai_addrlen) == 0) {
            connected_fd = fd;
            break;
        }
        last_error = std::strerror(errno);
        ::close(fd);
    }
    ::freeaddrinfo(results);

    if (connected_fd < 0) {
        throw std::runtime_error("Could not connect to " + endpoint.id() + ": " + last_error);
    }
    return connected_fd;
}

int create_listening_socket(const std::string& bind_host, std::uint16_t port, int backlog) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;

    addrinfo* results = nullptr;
    const auto service = std::to_string(port);
    const char* host = bind_host.empty() ? nullptr : bind_host.c_str();
    const int lookup = ::getaddrinfo(host, service.c_str(), &hints, &results);
    if (lookup != 0) {
        throw std::runtime_error("Bind address lookup failed: " + std::string(gai_strerror(lookup)));
    }

    int listening_fd = -1;
    std::string last_error = "unable to bind";
    for (auto* current = results; current != nullptr; current = current->ai_next) {
        const int fd = ::socket(current->ai_family, current->ai_socktype, current->ai_protocol);
        if (fd < 0) {
            last_error = std::strerror(errno);
            continue;
        }
        int reuse = 1;
        (void)::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
        if (::bind(fd, current->ai_addr, current->ai_addrlen) == 0 && ::listen(fd, backlog) == 0) {
            listening_fd = fd;
            break;
        }
        last_error = std::strerror(errno);
        ::close(fd);
    }
    ::freeaddrinfo(results);

    if (listening_fd < 0) {
        throw std::runtime_error("Could not listen on port " + service + ": " + last_error);
    }
    return listening_fd;
}

void send_frame(int socket_fd, const std::vector<std::uint8_t>& payload) {
    if (payload.size() > protocol::kMaxFrameSize) {
        throw std::runtime_error("Frame exceeds maximum size");
    }
    const auto size = static_cast<std::uint32_t>(payload.size());
    const std::uint8_t header[4] = {
        static_cast<std::uint8_t>((size >> 24U) & 0xffU),
        static_cast<std::uint8_t>((size >> 16U) & 0xffU),
        static_cast<std::uint8_t>((size >> 8U) & 0xffU),
        static_cast<std::uint8_t>(size & 0xffU),
    };
    send_all(socket_fd, header, sizeof(header));
    if (!payload.empty()) {
        send_all(socket_fd, payload.data(), payload.size());
    }
}

bool receive_frame(int socket_fd, std::vector<std::uint8_t>& payload) {
    std::uint8_t header[4]{};
    if (!receive_exact(socket_fd, header, sizeof(header), true)) {
        return false;
    }
    const auto size = read_u32_be(header);
    if (size == 0 || size > protocol::kMaxFrameSize) {
        throw std::runtime_error("Invalid incoming frame size");
    }
    payload.resize(size);
    (void)receive_exact(socket_fd, payload.data(), payload.size(), false);
    return true;
}

protocol::Response exchange(const Endpoint& endpoint, const protocol::Request& request) {
    const int socket_fd = connect_tcp(endpoint);
    try {
        send_frame(socket_fd, protocol::encode_request(request));
        std::vector<std::uint8_t> payload;
        if (!receive_frame(socket_fd, payload)) {
            throw std::runtime_error("Server closed connection without a response");
        }
        auto response = protocol::decode_response(payload);
        close_socket(socket_fd);
        return response;
    } catch (...) {
        close_socket(socket_fd);
        throw;
    }
}

void close_socket(int socket_fd) noexcept {
    if (socket_fd >= 0) {
        (void)::close(socket_fd);
    }
}

} // namespace dcache::net
