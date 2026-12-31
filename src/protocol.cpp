#include "dcache/protocol.hpp"

#include <limits>
#include <stdexcept>

namespace dcache::protocol {
namespace {

void write_u32(std::vector<std::uint8_t>& out, std::size_t offset, std::uint32_t value) {
    out[offset] = static_cast<std::uint8_t>((value >> 24U) & 0xffU);
    out[offset + 1] = static_cast<std::uint8_t>((value >> 16U) & 0xffU);
    out[offset + 2] = static_cast<std::uint8_t>((value >> 8U) & 0xffU);
    out[offset + 3] = static_cast<std::uint8_t>(value & 0xffU);
}

void write_u64(std::vector<std::uint8_t>& out, std::size_t offset, std::uint64_t value) {
    for (int shift = 56; shift >= 0; shift -= 8) {
        out[offset++] = static_cast<std::uint8_t>((value >> static_cast<unsigned>(shift)) & 0xffU);
    }
}

std::uint8_t read_u8(const std::vector<std::uint8_t>& data, std::size_t& offset) {
    if (offset >= data.size()) {
        throw std::runtime_error("Malformed protocol payload: missing byte");
    }
    return data[offset++];
}

std::uint32_t read_u32(const std::vector<std::uint8_t>& data, std::size_t& offset) {
    if (data.size() - offset < 4) {
        throw std::runtime_error("Malformed protocol payload: missing uint32");
    }
    const auto value = (static_cast<std::uint32_t>(data[offset]) << 24U) |
                       (static_cast<std::uint32_t>(data[offset + 1]) << 16U) |
                       (static_cast<std::uint32_t>(data[offset + 2]) << 8U) |
                       static_cast<std::uint32_t>(data[offset + 3]);
    offset += 4;
    return value;
}

std::uint64_t read_u64(const std::vector<std::uint8_t>& data, std::size_t& offset) {
    if (data.size() - offset < 8) {
        throw std::runtime_error("Malformed protocol payload: missing uint64");
    }
    std::uint64_t value = 0;
    for (int i = 0; i < 8; ++i) {
        value = (value << 8U) | data[offset++];
    }
    return value;
}

std::string read_string(const std::vector<std::uint8_t>& data, std::size_t& offset, std::uint32_t length) {
    if (data.size() - offset < length) {
        throw std::runtime_error("Malformed protocol payload: string length exceeds payload");
    }
    std::string result(reinterpret_cast<const char*>(data.data() + offset), length);
    offset += length;
    return result;
}

std::uint32_t checked_length(std::size_t size) {
    if (size > std::numeric_limits<std::uint32_t>::max()) {
        throw std::runtime_error("Protocol field is too large");
    }
    return static_cast<std::uint32_t>(size);
}

} // namespace

std::vector<std::uint8_t> encode_request(const Request& request) {
    const auto key_length = checked_length(request.key.size());
    const auto value_length = checked_length(request.value.size());
    if (key_length > kMaxFrameSize - 17U ||
        value_length > kMaxFrameSize - 17U - key_length) {
        throw std::runtime_error("Request exceeds maximum frame size");
    }
    std::vector<std::uint8_t> out(17);
    out[0] = static_cast<std::uint8_t>(request.op);
    write_u32(out, 1, key_length);
    write_u32(out, 5, value_length);
    write_u64(out, 9, request.ttl_ms);
    out.insert(out.end(), request.key.begin(), request.key.end());
    out.insert(out.end(), request.value.begin(), request.value.end());
    return out;
}

Request decode_request(const std::vector<std::uint8_t>& payload) {
    std::size_t offset = 0;
    Request request;
    const auto raw_op = read_u8(payload, offset);
    if (raw_op < static_cast<std::uint8_t>(Op::Set) || raw_op > static_cast<std::uint8_t>(Op::Stats)) {
        throw std::runtime_error("Unknown request operation");
    }
    request.op = static_cast<Op>(raw_op);
    const auto key_length = read_u32(payload, offset);
    const auto value_length = read_u32(payload, offset);
    request.ttl_ms = read_u64(payload, offset);
    request.key = read_string(payload, offset, key_length);
    request.value = read_string(payload, offset, value_length);
    if (offset != payload.size()) {
        throw std::runtime_error("Malformed protocol payload: unexpected trailing bytes");
    }
    if ((request.op == Op::Set || request.op == Op::Get || request.op == Op::Delete) && request.key.empty()) {
        throw std::runtime_error("Key must not be empty");
    }
    return request;
}

std::vector<std::uint8_t> encode_response(const Response& response) {
    const auto body_length = checked_length(response.body.size());
    if (response.body.size() > kMaxFrameSize - 5U) {
        throw std::runtime_error("Response exceeds maximum frame size");
    }
    std::vector<std::uint8_t> out(5);
    out[0] = static_cast<std::uint8_t>(response.status);
    write_u32(out, 1, body_length);
    out.insert(out.end(), response.body.begin(), response.body.end());
    return out;
}

Response decode_response(const std::vector<std::uint8_t>& payload) {
    std::size_t offset = 0;
    Response response;
    const auto raw_status = read_u8(payload, offset);
    if (raw_status > static_cast<std::uint8_t>(Status::Error)) {
        throw std::runtime_error("Unknown response status");
    }
    response.status = static_cast<Status>(raw_status);
    const auto body_length = read_u32(payload, offset);
    response.body = read_string(payload, offset, body_length);
    if (offset != payload.size()) {
        throw std::runtime_error("Malformed response payload: unexpected trailing bytes");
    }
    return response;
}

} // namespace dcache::protocol
