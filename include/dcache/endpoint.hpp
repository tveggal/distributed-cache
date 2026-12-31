#pragma once

#include <cstdint>
#include <string>

namespace dcache {

struct Endpoint {
    std::string host;
    std::uint16_t port{};

    [[nodiscard]] std::string id() const {
        return host + ":" + std::to_string(port);
    }

    friend bool operator==(const Endpoint&, const Endpoint&) = default;
};

} // namespace dcache
