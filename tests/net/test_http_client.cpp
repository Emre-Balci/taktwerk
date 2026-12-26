#include <array>
#include <chrono>
#include <string>
#include <string_view>

#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/net/http_client.hpp"
#include "test_framework.hpp"

// These tests need no network: the client refuses a request it cannot form before it touches a connection, and
// opening it only creates the library's handles.

namespace {

using takt::HttpClient;
using takt::HttpRequest;
using takt::HttpResponse;
using takt::Status;

constexpr std::chrono::seconds kTimeout{5};

[[nodiscard]] HttpRequest request_of(const std::string_view host, const std::string_view target) noexcept {
    HttpRequest request{};
    request.host = host;
    request.target = target;
    request.timeout = kTimeout;
    return request;
}

}  // namespace

TEST_CASE(http_client_opens_and_closes) {
    REQUIRE(takt::initialize_network() == Status::kOk);
    {
        HttpClient client{};
        CHECK(!client.is_open());
        CHECK(client.open() == Status::kOk);
        CHECK(client.is_open());
        CHECK(client.open() == Status::kOk);  // Already open: nothing to do.
        CHECK(client.is_open());
        client.close();
        CHECK(!client.is_open());
        client.close();                       // Closing twice is harmless.
        CHECK(client.open() == Status::kOk);  // Again after close().
        CHECK(client.is_open());
    }  // The destructor closes it.
    takt::shutdown_network();
}

TEST_CASE(http_client_refuses_requests_it_cannot_form) {
    REQUIRE(takt::initialize_network() == Status::kOk);
    {
        HttpClient client{};
        std::array<char, 64U> body{};
        HttpResponse response{};
        response.status_code = 99;
        response.body_size = 99U;

        // A host longer than kMaxHostLength.
        const std::string long_host(takt::kMaxHostLength + 1U, 'a');
        CHECK(client.send(request_of(long_host, "/"), takt::Span<char>{body}, response) == Status::kInvalidArgument);
        // The response is reset even when nothing was sent.
        CHECK((response.status_code == 0) && (response.body_size == 0U));

        // A target longer than kMaxTargetLength.
        const std::string long_target(takt::kMaxTargetLength + 1U, 'b');
        CHECK(client.send(request_of("example.com", long_target), takt::Span<char>{body}, response) ==
              Status::kInvalidArgument);

        // An extra header whose value is too long.
        HttpRequest with_header{request_of("example.com", "/")};
        with_header.header_name = "X-Test";
        const std::string long_value(takt::kMaxHeaderValueLength + 1U, 'c');
        with_header.header_value = long_value;
        CHECK(client.send(with_header, takt::Span<char>{body}, response) == Status::kInvalidArgument);
        // An extra header whose name is too long.
        const std::string long_name(takt::kMaxHeaderNameLength + 1U, 'N');
        HttpRequest with_name{request_of("example.com", "/")};
        with_name.header_name = long_name;
        with_name.header_value = "1";
        CHECK(client.send(with_name, takt::Span<char>{body}, response) == Status::kInvalidArgument);
        // A second header whose value is too long, or would add a header line of its own.
        HttpRequest with_second{request_of("example.com", "/")};
        with_second.second_header_name = "Authorization";
        with_second.second_header_value = long_value;
        CHECK(client.send(with_second, takt::Span<char>{body}, response) == Status::kInvalidArgument);
        with_second.second_header_value = "Bearer x\r\nX-Injected: 1";
        CHECK(client.send(with_second, takt::Span<char>{body}, response) == Status::kInvalidArgument);
        // A target that would break the request line.
        CHECK(client.send(request_of("example.com", "/a b"), takt::Span<char>{body}, response) ==
              Status::kInvalidArgument);
        // A host and a target that would together name another host.
        CHECK(client.send(request_of("example.com", "@host.invalid/x"), takt::Span<char>{body}, response) ==
              Status::kInvalidArgument);
        CHECK(client.send(request_of("example.com", ".invalid/x"), takt::Span<char>{body}, response) ==
              Status::kInvalidArgument);
        CHECK(client.send(request_of("", "/host.invalid/x"), takt::Span<char>{body}, response) ==
              Status::kInvalidArgument);
    }
    takt::shutdown_network();
}

TEST_CASE(http_client_user_agent_rules) {
    HttpClient client{};
    // Any printable text up to kMaxUserAgentLength characters (UTF-8 bytes included), or empty for the default.
    CHECK(client.set_user_agent("myapp/1.2 (+https://example.com)"));
    CHECK(client.set_user_agent(""));
    CHECK(client.set_user_agent(std::string(HttpClient::kMaxUserAgentLength, 'x')));
    CHECK(client.set_user_agent("caf\xC3\xA9/1"));
    // Too long, or holding a character that would split or break a header line: refused.
    CHECK(!client.set_user_agent(std::string(HttpClient::kMaxUserAgentLength + 1U, 'x')));
    CHECK(!client.set_user_agent("bad\r\nX-Injected: 1"));
    CHECK(!client.set_user_agent("tab\there"));
    CHECK(!client.set_user_agent(std::string_view{"nul\0byte", 8U}));
    CHECK(!client.set_user_agent("del\x7F"));
    // A client with an agent set opens as well as one without.
    REQUIRE(takt::initialize_network() == Status::kOk);
    CHECK(client.set_user_agent("takt-tests/1"));
    CHECK(client.open() == Status::kOk);
    client.close();
    takt::shutdown_network();
}
