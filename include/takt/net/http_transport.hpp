/// @file http_transport.hpp
/// @brief The interface of an HTTPS request, so that a service can be replaced by a fake in tests.
///
/// Network I/O blocks and the clients allocate internally (libcurl, WinHTTP): a transport belongs to a thread that may
/// block, never to a real-time path (CLAUDE.md, the net exception).

#ifndef TAKT_NET_HTTP_TRANSPORT_HPP
#define TAKT_NET_HTTP_TRANSPORT_HPP

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "takt/containers/span.hpp"
#include "takt/containers/static_string.hpp"
#include "takt/core/status.hpp"
#include "takt/time/clock.hpp"

namespace takt {

/// Longest host name a request may name.
inline constexpr std::size_t kMaxHostLength{63U};

/// Longest path and query of a request: room for the signed addresses that storage services redirect to (a GitHub
/// release asset's has about 1000 characters).
inline constexpr std::size_t kMaxTargetLength{2047U};

/// Longest name of an extra header of a request.
inline constexpr std::size_t kMaxHeaderNameLength{31U};

/// Longest value of an extra header of a request.
inline constexpr std::size_t kMaxHeaderValueLength{127U};

/// Longest Location header a response keeps: an absolute "https://" address of the longest host and target.
inline constexpr std::size_t kMaxLocationLength{8U + kMaxHostLength + kMaxTargetLength};

/// Most redirects send_following_redirects() follows for one request.
inline constexpr std::size_t kMaxRedirects{5U};

/// The methods of a request. The services are only read (GET).
enum class HttpMethod : std::uint8_t {
    kGet,
    kPost,
    kDelete,
};

/// "GET", "POST", "DELETE".
[[nodiscard]] const char* to_string(HttpMethod method) noexcept;

/// A header value kept from a response (an HTTP date, "Fri, 06 Nov 2026 07:46:01 GMT", has 29 characters).
using HeaderValue = StaticString<31U>;

/// The Location header of a redirect, as the server sent it (an absolute address or a path).
using Location = StaticString<kMaxLocationLength>;

/// An HTTPS request (port 443). The clients ask for gzip and decode it: the body is the decoded content.
///
/// The host is a name alone, without a port, and the target starts with a "/": see is_valid_request().
///
/// Up to two extra headers (e.g. "Accept" and "Authorization"); a name that is empty sends none. Their values must hold
/// no control character.
struct HttpRequest final {
    HttpMethod method{HttpMethod::kGet};
    std::string_view host;                 ///< e.g. "example.com", at most kMaxHostLength characters.
    std::string_view target;               ///< Path and query, e.g. "/v1/items?page=2", at most kMaxTargetLength.
    std::string_view header_name;          ///< One more request header, or empty; at most kMaxHeaderNameLength.
    std::string_view header_value;         ///< Its value, at most kMaxHeaderValueLength characters.
    std::string_view second_header_name;   ///< A second extra header, or empty; at most kMaxHeaderNameLength.
    std::string_view second_header_value;  ///< Its value, at most kMaxHeaderValueLength characters.
    std::string_view capture_header;       ///< A response header to keep (case-insensitive), or empty.
    Duration timeout{};                    ///< For each phase: resolving, connecting, sending, receiving.
};

/// What a response brought besides its body.
struct HttpResponse final {
    std::int32_t status_code{0};  ///< e.g. 200.
    std::size_t body_size{0U};    ///< Characters of the body written to the caller's buffer.
    HeaderValue captured_header;  ///< The value of HttpRequest::capture_header, empty if absent.
    Location location;  ///< The Location header (that of a redirect, status 3xx); empty if absent or too long.
};

/// Performs HTTPS requests. The implementations reuse their connection between requests.
///
/// An intermediate class of a hierarchy: a protected non-virtual destructor and no friends; the implementations are
/// final.
class HttpTransport {
public:
    /// Sends @p request and writes the (decoded) body of the response into @p body. Blocks until the response is
    /// complete or a timeout expired. A redirect is not followed: it is the answer, with its Location in @p response
    /// (send_following_redirects() follows them).
    /// @return kOk once a response arrived, whatever its status code (in @p response: a 404 is an answer, not a
    ///         failure; an answer of 300 or more whose body cannot be read or decoded comes with an empty body);
    ///         kTimeout; kDisconnected if the host could not be reached or the connection broke;
    ///         kResourceLimit if the body does not fit in @p body; kInvalidArgument for a request that
    ///         is_valid_request() refuses; kSystemError for other failures, such as a server certificate that is not
    ///         trusted (trying again would not help).
    [[nodiscard]] virtual Status send(const HttpRequest& request, Span<char> body, HttpResponse& response) noexcept = 0;

protected:
    HttpTransport() noexcept = default;
    ~HttpTransport() = default;
    HttpTransport(const HttpTransport&) = delete;
    HttpTransport(HttpTransport&&) = delete;
    HttpTransport& operator=(const HttpTransport&) = delete;
    HttpTransport& operator=(HttpTransport&&) = delete;
};

/// @return true if @p text holds no control character (C0 or DEL), so that it cannot split or break a header line.
[[nodiscard]] bool is_header_text(std::string_view text) noexcept;

/// The checks every client makes before it sends @p request, so that it goes to its host and nowhere else: the host is
/// a name of letters, digits, hyphens and dots (no port, no user name), the target starts with a "/", host, target and
/// extra headers are within their limits (kMaxHostLength, kMaxTargetLength, kMaxHeaderNameLength,
/// kMaxHeaderValueLength), and none of them holds a control character or (target, header names) a space. A fake
/// transport can apply them too.
[[nodiscard]] bool is_valid_request(const HttpRequest& request) noexcept;

/// Splits the address @p url, "https://host/path?query", into its @p host and @p target ("/" when the address has no
/// path). Only HTTPS on its default port: no other scheme, no port, no user name.
/// @return false (the outputs unchanged) if @p url is not such an address, or its host or target is too long for a
///         request (kMaxHostLength, kMaxTargetLength).
[[nodiscard]] bool split_https_url(std::string_view url, std::string_view& host, std::string_view& target) noexcept;

/// Sends @p request through @p transport and follows the redirects of a GET (status 301, 302, 303, 307 or 308), at
/// most kMaxRedirects of them, to an HTTPS address or a path on the same host. The extra headers go only to the host of
/// @p request: from the first redirect to another host on, they are dropped (a token sent to an API is not handed to
/// the storage service it redirects to). A redirect that is not followed (another scheme, a Location missing or too
/// long, a method other than GET, one redirect too many) is the answer, as HttpTransport::send() gives it.
/// @return what the last HttpTransport::send() returned; @p response and @p body are those of the last answer.
[[nodiscard]] Status send_following_redirects(HttpTransport& transport, const HttpRequest& request, Span<char> body,
                                              HttpResponse& response) noexcept;

/// Matches a received header line ("Name: value\r\n") against the header @p name, ignoring case.
/// @return true and @p value (without surrounding white space) if the line is that header.
[[nodiscard]] bool match_header(Span<const char> line, std::string_view name, Span<const char>& value) noexcept;

}  // namespace takt

#endif  // TAKT_NET_HTTP_TRANSPORT_HPP
