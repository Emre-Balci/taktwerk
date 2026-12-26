#include "takt/net/http_transport.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "takt/protocol/text.hpp"

namespace takt {

namespace {

// Letters are compared through these tables, never by their numerical values (MISRA C++:2023 Rule 7.0.3).
constexpr std::string_view kUpperCase{"ABCDEFGHIJKLMNOPQRSTUVWXYZ"};
constexpr std::string_view kLowerCase{"abcdefghijklmnopqrstuvwxyz"};

/// The C0 control characters and DEL: none may be in a header line. Characters are only compared for equality
/// (std::string_view::find()), so the numerical value of a character is never used (MISRA C++:2023 Rule 7.0.3).
constexpr std::size_t kControlCount{33U};
constexpr std::string_view kControlCharacters{
    "\x00\x01\x02\x03\x04\x05\x06\x07\x08\x09\x0A\x0B\x0C\x0D\x0E\x0F\x10\x11\x12\x13\x14\x15\x16\x17\x18\x19\x1A\x1B"
    "\x1C\x1D\x1E\x1F\x7F",
    kControlCount};

/// The characters of a host name (letters, digits, hyphens and dots; no port, no user name, no IPv6 literal).
constexpr std::string_view kHostCharacters{"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-."};

constexpr std::string_view kScheme{"https://"};

/// The redirects send_following_redirects() follows: moved permanently, found, see other, temporary and permanent
/// redirects.
constexpr std::array<std::int32_t, 5U> kRedirectStatuses{{301, 302, 303, 307, 308}};

[[nodiscard]] char to_lower(const char character) noexcept {
    const std::size_t upper{kUpperCase.find(character)};
    return (upper != std::string_view::npos) ? kLowerCase[upper] : character;
}

/// @return true if @p left and @p right are the same text, ignoring the case of ASCII letters.
[[nodiscard]] bool equal_ignoring_case(const std::string_view left, const std::string_view right) noexcept {
    bool equal{left.size() == right.size()};
    for (std::size_t index{0U}; equal && (index < left.size()); ++index) {
        equal = to_lower(left[index]) == to_lower(right[index]);
    }
    return equal;
}

/// @return true if @p text holds no control character and no space.
[[nodiscard]] bool is_token_text(const std::string_view text) noexcept {
    return is_header_text(text) && (text.find(' ') == std::string_view::npos);
}

/// @return true if @p host is a host name that fits a request, and nothing else: no port, user name or path.
[[nodiscard]] bool is_valid_host(const std::string_view host) noexcept {
    return (!host.empty()) && (host.size() <= kMaxHostLength) &&
           (host.find_first_not_of(kHostCharacters) == std::string_view::npos);
}

/// @return true if @p target is a path that fits a request. It starts with a "/", so that it cannot change the host
///         that it follows in an address ("@other.host/", ".other.host/", ":8443/").
[[nodiscard]] bool is_valid_target(const std::string_view target) noexcept {
    return (!target.empty()) && (target.front() == '/') && (target.size() <= kMaxTargetLength) && is_token_text(target);
}

/// @return true if the extra header @p name: @p value fits and cannot split or break the header lines.
[[nodiscard]] bool is_valid_header(const std::string_view name, const std::string_view value) noexcept {
    return (name.size() <= kMaxHeaderNameLength) && (value.size() <= kMaxHeaderValueLength) && is_token_text(name) &&
           (name.find(':') == std::string_view::npos) && is_header_text(value);
}

[[nodiscard]] bool is_redirect(const std::int32_t status_code) noexcept {
    bool redirect{false};
    for (const std::int32_t candidate : kRedirectStatuses) {
        redirect = redirect || (status_code == candidate);
    }
    return redirect;
}

/// Makes the absolute address of the redirect to @p location from a request to @p host: an absolute "https://"
/// address, a "//host/path" one (HTTPS kept) or a "/path" on the same host.
/// @return false if @p location is none of these, or the address does not fit a request.
[[nodiscard]] bool redirect_address(const std::string_view host, const std::string_view location,
                                    Location& address) noexcept {
    address.clear();
    bool formed{false};
    if ((location.size() >= 2U) && (location.substr(0U, 2U) == "//")) {
        formed = address.append("https:") && address.append(location);
    } else if ((!location.empty()) && (location.front() == '/')) {
        formed = address.append(kScheme) && address.append(host) && address.append(location);
    } else {
        formed = address.assign(location);
    }
    std::string_view next_host{};
    std::string_view next_target{};
    return formed && split_https_url(address.view(), next_host, next_target);
}

}  // namespace

const char* to_string(const HttpMethod method) noexcept {
    const char* text{"GET"};
    switch (method) {
        case HttpMethod::kGet:
            break;
        case HttpMethod::kPost:
            text = "POST";
            break;
        case HttpMethod::kDelete:
            text = "DELETE";
            break;
    }
    return text;
}

bool is_header_text(const std::string_view text) noexcept {
    bool valid{true};
    for (const char character : text) {
        valid = valid && (kControlCharacters.find(character) == std::string_view::npos);
    }
    return valid;
}

bool is_valid_request(const HttpRequest& request) noexcept {
    return is_valid_host(request.host) && is_valid_target(request.target) &&
           is_valid_header(request.header_name, request.header_value) &&
           is_valid_header(request.second_header_name, request.second_header_value) &&
           is_token_text(request.capture_header);
}

bool split_https_url(const std::string_view url, std::string_view& host, std::string_view& target) noexcept {
    bool valid{(url.size() > kScheme.size()) && equal_ignoring_case(url.substr(0U, kScheme.size()), kScheme)};
    std::string_view url_host{};
    std::string_view url_target{"/"};
    if (valid) {
        const std::string_view rest{url.substr(kScheme.size())};
        const std::size_t end{rest.find_first_of("/?#")};
        url_host = rest.substr(0U, end);
        if (end != std::string_view::npos) {
            std::string_view path{rest.substr(end)};
            path = path.substr(0U, path.find('#'));  // A fragment is not sent.
            // A query without a path ("https://host?x") would need a "/" that the address does not hold.
            valid = path.empty() || (path.front() == '/');
            if (!path.empty()) {
                url_target = path;
            }
        }
        valid = valid && is_valid_host(url_host) && is_valid_target(url_target);
    }
    if (valid) {
        host = url_host;
        target = url_target;
    }
    return valid;
}

Status send_following_redirects(HttpTransport& transport, const HttpRequest& request, const Span<char> body,
                                HttpResponse& response) noexcept {
    HttpRequest hop{request};
    Location address{};  // After the first redirect, hop.host and hop.target are parts of it.
    Location next{};
    bool other_host{false};
    Status status{transport.send(hop, body, response)};
    bool follow{true};
    for (std::size_t redirects{0U}; follow && (redirects < kMaxRedirects); ++redirects) {
        follow = is_ok(status) && (request.method == HttpMethod::kGet) && is_redirect(response.status_code) &&
                 redirect_address(hop.host, response.location.view(), next);
        if (follow) {
            address = next;
            // Cannot fail: redirect_address() split it.
            static_cast<void>(split_https_url(address.view(), hop.host, hop.target));
            // Once the request left its host, its extra headers stay behind, even if a redirect comes back.
            other_host = other_host || (!equal_ignoring_case(hop.host, request.host));
            if (other_host) {
                hop.header_name = std::string_view{};
                hop.header_value = std::string_view{};
                hop.second_header_name = std::string_view{};
                hop.second_header_value = std::string_view{};
            }
            status = transport.send(hop, body, response);
        }
    }
    return status;
}

bool match_header(const Span<const char> line, const std::string_view name, Span<const char>& value) noexcept {
    bool matches{(!name.empty()) && (line.size() > name.size()) && (line[name.size()] == ':')};
    for (std::size_t index{0U}; matches && (index < name.size()); ++index) {
        matches = to_lower(line[index]) == to_lower(name[index]);
    }
    if (matches) {
        value = trim(line.subspan(name.size() + 1U));
    }
    return matches;
}

}  // namespace takt
