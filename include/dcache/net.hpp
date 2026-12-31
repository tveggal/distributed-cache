#pragma once

#include "dcache/endpoint.hpp"
#include "dcache/protocol.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace dcache::net {

int connect_tcp(const Endpoint& endpoint);
int create_listening_socket(const std::string& bind_host, std::uint16_t port, int backlog = 128);
void send_frame(int socket_fd, const std::vector<std::uint8_t>& payload);
bool receive_frame(int socket_fd, std::vector<std::uint8_t>& payload);
protocol::Response exchange(const Endpoint& endpoint, const protocol::Request& request);
void close_socket(int socket_fd) noexcept;

} // namespace dcache::net
