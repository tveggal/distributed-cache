#include "dcache/cache_store.hpp"
#include "dcache/cluster_client.hpp"
#include "dcache/hash_ring.hpp"
#include "dcache/protocol.hpp"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error("Test failed: " + message);
    }
}

void test_cache_store_basic_operations() {
    dcache::CacheStore store(10);
    store.set("name", "distributed-cache");
    auto value = store.get("name");
    require(value.has_value() && *value == "distributed-cache", "SET/GET round trip");
    require(store.erase("name"), "DEL should remove an existing key");
    require(!store.get("name").has_value(), "deleted key should not be found");
    require(!store.erase("name"), "DEL should report a missing key");
}

void test_cache_store_ttl() {
    dcache::CacheStore store(10);
    store.set("short-lived", "value", 35);
    require(store.get("short-lived").has_value(), "key should exist before TTL expires");
    std::this_thread::sleep_for(std::chrono::milliseconds(55));
    require(!store.get("short-lived").has_value(), "key should expire after TTL");
    require(store.stats().expirations == 1, "expiration counter should increase");
}

void test_cache_store_lru_eviction() {
    dcache::CacheStore store(2);
    store.set("a", "1");
    store.set("b", "2");
    require(store.get("a").has_value(), "read should refresh a key's LRU position");
    store.set("c", "3");
    require(store.get("a").has_value(), "recently used key should remain");
    require(!store.get("b").has_value(), "least recently used key should be evicted");
    require(store.get("c").has_value(), "new key should remain");
    require(store.stats().evictions == 1, "eviction counter should increase");
}

void test_protocol_round_trip() {
    const std::string binary_value("value with spaces and \0 byte", 28);
    const dcache::protocol::Request request{
        dcache::protocol::Op::Set, "user:7", binary_value, 1234};
    const auto encoded = dcache::protocol::encode_request(request);
    const auto decoded = dcache::protocol::decode_request(encoded);
    require(decoded.op == request.op, "protocol operation round trip");
    require(decoded.key == request.key, "protocol key round trip");
    require(decoded.value == request.value, "protocol value round trip");
    require(decoded.ttl_ms == request.ttl_ms, "protocol TTL round trip");

    const dcache::protocol::Response response{dcache::protocol::Status::Ok, "PONG"};
    const auto decoded_response = dcache::protocol::decode_response(dcache::protocol::encode_response(response));
    require(decoded_response.status == response.status && decoded_response.body == response.body,
            "response protocol round trip");
}

void test_hash_ring_routing() {
    const std::vector<dcache::Endpoint> nodes{
        {"127.0.0.1", 7001}, {"127.0.0.1", 7002}, {"127.0.0.1", 7003}};
    dcache::ConsistentHashRing ring(64);
    for (const auto& node : nodes) {
        ring.add_node(node);
    }
    const auto first = ring.get_replicas("customer:42", 2);
    const auto second = ring.get_replicas("customer:42", 2);
    require(first.size() == 2, "routing should return requested replica count");
    require(first == second, "routing should be deterministic");
    require(first[0] != first[1], "replicas should be distinct nodes");
    require(ring.get_replicas("customer:42", 10).size() == 3,
            "replica count should be capped by available nodes");
}

void test_endpoint_parser() {
    const auto nodes = dcache::parse_endpoints("127.0.0.1:7001, [::1]:7002");
    require(nodes.size() == 2, "endpoint parser should parse comma-separated nodes");
    require(nodes[0].host == "127.0.0.1" && nodes[0].port == 7001, "IPv4 endpoint parsing");
    require(nodes[1].host == "::1" && nodes[1].port == 7002, "IPv6 endpoint parsing");
}

} // namespace

int main() {
    try {
        test_cache_store_basic_operations();
        test_cache_store_ttl();
        test_cache_store_lru_eviction();
        test_protocol_round_trip();
        test_hash_ring_routing();
        test_endpoint_parser();
        std::cout << "All distributed-cache unit tests passed.\n";
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
