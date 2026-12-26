#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/net/http_transport.hpp"
#include "takt/protocol/text.hpp"
#include "test_framework.hpp"
#include "text_helpers.hpp"

using test::span_of;

TEST_CASE(header_lines_match_without_case) {
    takt::Span<const char> value{};
    CHECK(takt::match_header(span_of("date: Fri, 06 Nov 2026 07:46:01 GMT\r\n"), "Date", value));
    CHECK(takt::equals(value, "Fri, 06 Nov 2026 07:46:01 GMT"));
    CHECK(takt::match_header(span_of("CONTENT-LENGTH:7"), "content-length", value));
    CHECK(takt::equals(value, "7"));
    CHECK(!takt::match_header(span_of("content-len: 42\r\n"), "content-length", value));
    CHECK(!takt::match_header(span_of("content-length-extra: 1"), "content-length", value));
    CHECK(!takt::match_header(span_of("HTTP/1.1 200 OK\r\n"), "content-length", value));
    CHECK(!takt::match_header(span_of("a: 1"), "", value));
}

TEST_CASE(http_methods_have_names) {
    CHECK(std::string_view{takt::to_string(takt::HttpMethod::kGet)} == "GET");
    CHECK(std::string_view{takt::to_string(takt::HttpMethod::kPost)} == "POST");
    CHECK(std::string_view{takt::to_string(takt::HttpMethod::kDelete)} == "DELETE");
}

namespace {

using takt::HttpRequest;
using takt::HttpResponse;
using takt::Status;

/// What a fake transport saw of a request.
struct SeenRequest final {
    std::string host;
    std::string target;
    std::string header_name;
    std::string header_value;
    std::string second_header_name;
    std::string second_header_value;
};

/// A scripted answer.
struct Answer final {
    Status status{Status::kOk};
    std::int32_t status_code{200};
    std::string_view location;
    std::string_view body;
};

/// Answers each request with the next scripted answer (the last one again when they run out) and records it.
class FakeTransport final : public takt::HttpTransport {
public:
    explicit FakeTransport(std::vector<Answer> answers) : answers_{std::move(answers)} {}

    [[nodiscard]] Status send(const HttpRequest& request, const takt::Span<char> body,
                              HttpResponse& response) noexcept override {
        response = HttpResponse{};
        seen_.push_back(SeenRequest{std::string{request.host}, std::string{request.target},
                                    std::string{request.header_name}, std::string{request.header_value},
                                    std::string{request.second_header_name}, std::string{request.second_header_value}});
        const Answer& answer{answers_[std::min(seen_.size() - 1U, answers_.size() - 1U)]};
        if (takt::is_ok(answer.status)) {
            response.status_code = answer.status_code;
            static_cast<void>(response.location.assign(answer.location));
            for (std::size_t index{0U}; (index < answer.body.size()) && (index < body.size()); ++index) {
                body[index] = answer.body[index];
            }
            response.body_size = std::min(answer.body.size(), body.size());
        }
        return answer.status;
    }

    [[nodiscard]] const std::vector<SeenRequest>& seen() const noexcept {
        return seen_;
    }

private:
    std::vector<Answer> answers_;
    std::vector<SeenRequest> seen_;
};

constexpr std::string_view kToken{"Bearer secret"};

/// A GET of the GitHub API with two extra headers, the second one a token.
[[nodiscard]] HttpRequest api_request() noexcept {
    HttpRequest request{};
    request.host = "api.github.com";
    request.target = "/repos/owner/name/releases/assets/7";
    request.header_name = "Accept";
    request.header_value = "application/octet-stream";
    request.second_header_name = "Authorization";
    request.second_header_value = kToken;
    return request;
}

}  // namespace

TEST_CASE(https_urls_split_into_host_and_target) {
    std::string_view host{};
    std::string_view target{};
    CHECK(takt::split_https_url("https://api.github.com/repos/a/b?page=2", host, target));
    CHECK((host == "api.github.com") && (target == "/repos/a/b?page=2"));
    CHECK(takt::split_https_url("https://example.com", host, target));
    CHECK((host == "example.com") && (target == "/"));
    CHECK(takt::split_https_url("HTTPS://Example.com/x#part", host, target));
    CHECK((host == "Example.com") && (target == "/x"));
    CHECK(takt::split_https_url("https://example.com#part", host, target));
    CHECK((host == "example.com") && (target == "/"));

    // Refused, and the outputs are left as they were.
    host = "kept";
    for (const std::string_view url :
         {"http://example.com/", "ftp://example.com/", "https://", "https:///path", "https://host:443/",
          "https://user@host/", "https://host?x=1", "https://ho st/", "https://host/a b", "https://host/\r\nX: 1",
          "https://[::1]/", "example.com/path"}) {
        CHECK(!takt::split_https_url(url, host, target));
    }
    CHECK(host == "kept");
    const std::string long_host{"https://" + std::string(takt::kMaxHostLength + 1U, 'h') + "/"};
    CHECK(!takt::split_https_url(long_host, host, target));
    const std::string long_target{"https://host/" + std::string(takt::kMaxTargetLength, 't')};
    CHECK(!takt::split_https_url(long_target, host, target));
    const std::string longest_target{"https://host/" + std::string(takt::kMaxTargetLength - 1U, 't')};
    CHECK(takt::split_https_url(longest_target, host, target));
    CHECK(target.size() == takt::kMaxTargetLength);
}

TEST_CASE(requests_are_checked_before_they_are_sent) {
    CHECK(takt::is_header_text("Bearer abc-123 caf\xC3\xA9"));
    CHECK(!takt::is_header_text("a\r\nX-Injected: 1"));
    CHECK(!takt::is_header_text(std::string_view{"nul\0", 4U}));
    CHECK(!takt::is_header_text("del\x7F"));

    CHECK(takt::is_valid_request(api_request()));
    HttpRequest request{api_request()};
    request.second_header_value = "token\r\nX-Injected: 1";
    CHECK(!takt::is_valid_request(request));
    request = api_request();
    request.second_header_name = "Bad Name";
    CHECK(!takt::is_valid_request(request));
    request = api_request();
    request.header_name = "A:B";
    CHECK(!takt::is_valid_request(request));
    request = api_request();
    request.target = "/a b";
    CHECK(!takt::is_valid_request(request));
    request = api_request();
    const std::string long_value(takt::kMaxHeaderValueLength + 1U, 'v');
    request.second_header_value = long_value;
    CHECK(!takt::is_valid_request(request));
}

TEST_CASE(requests_name_the_host_they_go_to) {
    // A client that joins host and target to an address must not end up at another host, with the token.
    HttpRequest request{api_request()};
    for (const std::string_view target :
         {"", "@evil.example/x", ".evil.example/x", ":8443/x", "x", "?page=2", "#part", "\\evil.example/x"}) {
        request.target = target;
        CHECK(!takt::is_valid_request(request));
    }
    for (const std::string_view target : {"/", "/?page=2", "/@evil.example/x", "//evil.example/x", "/a:b"}) {
        request.target = target;
        CHECK(takt::is_valid_request(request));
    }
    request = api_request();
    for (const std::string_view host : {"", "user@evil.example", "evil.example/x", "evil.example?", "evil.example#",
                                        "host:8443", "[::1]", "a_b", "evil.example\\", "caf\xC3\xA9.example"}) {
        request.host = host;
        CHECK(!takt::is_valid_request(request));
    }
    for (const std::string_view host : {"localhost", "API-2.Example.com", "192.0.2.1"}) {
        request.host = host;
        CHECK(takt::is_valid_request(request));
    }
}

TEST_CASE(redirects_to_another_host_drop_the_extra_headers) {
    FakeTransport transport{{Answer{Status::kOk, 302, "https://objects.example.com/asset?sig=1&x=%2F", "moved"},
                             Answer{Status::kOk, 200, "", "content"}}};
    std::array<char, 16U> body{};
    HttpResponse response{};
    CHECK(takt::send_following_redirects(transport, api_request(), takt::Span<char>{body}, response) == Status::kOk);
    CHECK(response.status_code == 200);
    CHECK(std::string_view(body.data(), response.body_size) == "content");
    REQUIRE(transport.seen().size() == 2U);
    CHECK(transport.seen()[0U].second_header_value == kToken);
    CHECK(transport.seen()[1U].host == "objects.example.com");
    CHECK(transport.seen()[1U].target == "/asset?sig=1&x=%2F");
    CHECK(transport.seen()[1U].header_name.empty() && transport.seen()[1U].header_value.empty());
    CHECK(transport.seen()[1U].second_header_name.empty() && transport.seen()[1U].second_header_value.empty());
}

TEST_CASE(redirects_on_the_same_host_keep_the_extra_headers) {
    FakeTransport transport{{Answer{Status::kOk, 301, "/repos/owner/renamed/releases/assets/7", ""},
                             Answer{Status::kOk, 307, "https://API.github.com/again", ""},
                             Answer{Status::kOk, 200, "", "ok"}}};
    std::array<char, 16U> body{};
    HttpResponse response{};
    CHECK(takt::send_following_redirects(transport, api_request(), takt::Span<char>{body}, response) == Status::kOk);
    CHECK(response.status_code == 200);
    REQUIRE(transport.seen().size() == 3U);
    CHECK((transport.seen()[1U].host == "api.github.com") &&
          (transport.seen()[1U].target == "/repos/owner/renamed/releases/assets/7"));
    CHECK(transport.seen()[1U].second_header_value == kToken);
    CHECK((transport.seen()[2U].host == "API.github.com") && (transport.seen()[2U].target == "/again"));
    CHECK(transport.seen()[2U].second_header_value == kToken);
}

TEST_CASE(headers_once_dropped_do_not_come_back) {
    // To another host by a scheme-relative address, then back to the first host.
    FakeTransport transport{{Answer{Status::kOk, 302, "//cdn.example.com/a", ""},
                             Answer{Status::kOk, 303, "https://api.github.com/b", ""},
                             Answer{Status::kOk, 200, "", ""}}};
    std::array<char, 4U> body{};
    HttpResponse response{};
    CHECK(takt::send_following_redirects(transport, api_request(), takt::Span<char>{body}, response) == Status::kOk);
    REQUIRE(transport.seen().size() == 3U);
    CHECK((transport.seen()[1U].host == "cdn.example.com") && (transport.seen()[1U].target == "/a"));
    CHECK(transport.seen()[1U].second_header_value.empty());
    CHECK(transport.seen()[2U].host == "api.github.com");
    CHECK(transport.seen()[2U].second_header_value.empty());
}

TEST_CASE(redirects_that_are_not_followed_are_the_answer) {
    std::array<char, 4U> body{};
    HttpResponse response{};
    // To plain HTTP: not followed.
    FakeTransport insecure{{Answer{Status::kOk, 302, "http://example.com/a", ""}}};
    CHECK(takt::send_following_redirects(insecure, api_request(), takt::Span<char>{body}, response) == Status::kOk);
    CHECK((response.status_code == 302) && (response.location.view() == "http://example.com/a"));
    CHECK(insecure.seen().size() == 1U);
    // A redirect without a Location, and a 304 (not a redirect to follow).
    FakeTransport no_location{{Answer{Status::kOk, 302, "", ""}}};
    CHECK(takt::send_following_redirects(no_location, api_request(), takt::Span<char>{body}, response) == Status::kOk);
    CHECK((response.status_code == 302) && (no_location.seen().size() == 1U));
    FakeTransport not_modified{{Answer{Status::kOk, 304, "/a", ""}}};
    CHECK(takt::send_following_redirects(not_modified, api_request(), takt::Span<char>{body}, response) == Status::kOk);
    CHECK((response.status_code == 304) && (not_modified.seen().size() == 1U));
    // Only a GET is redirected.
    FakeTransport post{{Answer{Status::kOk, 307, "/a", ""}}};
    HttpRequest request{api_request()};
    request.method = takt::HttpMethod::kPost;
    CHECK(takt::send_following_redirects(post, request, takt::Span<char>{body}, response) == Status::kOk);
    CHECK((response.status_code == 307) && (post.seen().size() == 1U));
    // A loop stops after kMaxRedirects redirects, with the last one as the answer.
    FakeTransport loop{{Answer{Status::kOk, 302, "/loop", ""}}};
    CHECK(takt::send_following_redirects(loop, api_request(), takt::Span<char>{body}, response) == Status::kOk);
    CHECK((response.status_code == 302) && (loop.seen().size() == (takt::kMaxRedirects + 1U)));
    // A failure on the way is the result.
    FakeTransport broken{
        {Answer{Status::kOk, 302, "https://cdn.example.com/a", ""}, Answer{Status::kTimeout, 0, "", ""}}};
    CHECK(takt::send_following_redirects(broken, api_request(), takt::Span<char>{body}, response) == Status::kTimeout);
    CHECK(broken.seen().size() == 2U);
}

TEST_CASE(a_request_without_redirects_is_sent_once) {
    FakeTransport transport{{Answer{Status::kOk, 404, "", "gone"}}};
    std::array<char, 8U> body{};
    HttpResponse response{};
    CHECK(takt::send_following_redirects(transport, api_request(), takt::Span<char>{body}, response) == Status::kOk);
    CHECK((response.status_code == 404) && (response.body_size == 4U));
    REQUIRE(transport.seen().size() == 1U);
    CHECK(transport.seen()[0U].header_value == "application/octet-stream");
}
