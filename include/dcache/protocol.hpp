#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dcache::protocol {

enum class Op : std::uint8_t {
    Set = 1,
    Get = 2,
    Delete = 3,
    Ping = 4,
    Stats = 5,
};

enum class Status : std::uint8_t {
    Ok = 0,
    NotFound = 1,
    Error = 2,
};

struct Request {
    Op op{Op::Ping};
    std::string key;
    std::string value;
    std::uint64_t ttl_ms{0}; // 0 means no expiration.
};

struct Response {
    Status status{Status::Error};
    std::string body;
};

constexpr std::uint32_t kMaxFrameSize = 16U * 1024U * 1024U;

std::vector<std::uint8_t> encode_request(const Request& request);
Request decode_request(const std::vector<std::uint8_t>& payload);
std::vector<std::uint8_t> encode_response(const Response& response);
Response decode_response(const std::vector<std::uint8_t>& payload);

} // namespace dcache::protocol
