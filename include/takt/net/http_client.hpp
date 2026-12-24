/// @file http_client.hpp
/// @brief The HTTPS client of the operating system's network: libcurl on Linux and macOS, WinHTTP on Windows, with
///        gzip decoding. Blocking and allocating: for the initialisation phase and non-real-time threads.

#ifndef TAKT_NET_HTTP_CLIENT_HPP
#define TAKT_NET_HTTP_CLIENT_HPP

#include <cstddef>
#include <string_view>

#include "takt/containers/span.hpp"
#include "takt/containers/static_string.hpp"
#include "takt/core/status.hpp"
#include "takt/net/http_transport.hpp"

namespace takt {

/// Prepares the network library for the process: call it once from main() before any thread uses an HttpClient
/// (libcurl's global initialisation is not thread-safe). Nothing to do on Windows.
/// @return kOk, or kSystemError.
[[nodiscard]] Status initialize_network() noexcept;

/// Releases what initialize_network() acquired, once no HttpClient is open any more.
void shutdown_network() noexcept;

/// An HttpTransport over the operating system's network: libcurl (with the system's TLS and CA certificates) on
/// Linux and macOS, WinHTTP (with the user's proxy settings) on Windows. It asks for gzip (Accept-Encoding) and gives
/// the decoded body, and keeps its connection open between requests, so that later requests to the same host skip the
/// TCP and TLS handshakes. Its User-Agent is "takt" unless set_user_agent() names the application (services often
/// ask for one that says who is calling, e.g. "myapp/1.2").
///
/// Neither library follows a redirect: it is the answer, with its Location in HttpResponse::location, on every
/// platform. send_following_redirects() follows them, without handing the extra headers (a token) to another host.
///
/// The handles are created by the first request (or open()) and released by close() or the destructor. One thread at
/// a time: the client belongs to the thread that makes the requests. Both libraries allocate internally: use it in the
/// initialisation phase or on a non-real-time thread.
///
/// Windows: WinHTTP applies HttpRequest::timeout to each phase (resolve, connect, send, receive); libcurl applies it
/// to connecting and to the whole request (a heatmap of 19 MB needs a timeout of a minute or more).
class HttpClient final : public HttpTransport {
public:
    HttpClient() noexcept = default;

    /// Closes the client.
    ~HttpClient();

    HttpClient(const HttpClient&) = delete;
    HttpClient(HttpClient&&) = delete;
    HttpClient& operator=(const HttpClient&) = delete;
    HttpClient& operator=(HttpClient&&) = delete;

    /// Longest User-Agent set_user_agent() takes.
    static constexpr std::size_t kMaxUserAgentLength{63U};

    /// The User-Agent of the requests from the next open() on: the handles keep the one they were created with, so
    /// call close() first on an open client. An empty text restores the default, "takt".
    /// @return false (nothing changes) if @p user_agent is longer than kMaxUserAgentLength or holds a control
    ///         character (a header line must not be split).
    [[nodiscard]] bool set_user_agent(std::string_view user_agent) noexcept;

    /// Creates the handles if they do not exist yet. @return kOk, kResourceLimit or kSystemError.
    [[nodiscard]] Status open() noexcept;

    /// Closes the connection and releases the handles; the next request opens them again.
    void close() noexcept;

    [[nodiscard]] bool is_open() const noexcept {
        return session_ != nullptr;
    }

    /// See HttpTransport::send(). Opens the client first if needed.
    [[nodiscard]] Status send(const HttpRequest& request, Span<char> body, HttpResponse& response) noexcept override;

private:
    /// What the requests say they come from when set_user_agent() was not called.
    static constexpr std::string_view kDefaultUserAgent{"takt"};

    /// The User-Agent the handles are created with.
    [[nodiscard]] std::string_view effective_user_agent() const noexcept {
        return user_agent_.empty() ? kDefaultUserAgent : user_agent_.view();
    }

    void* session_{nullptr};  ///< CURL* (Linux) or the WinHTTP session HINTERNET (Windows).
#if defined(_WIN32)
    void* connection_{nullptr};  ///< The WinHTTP connection to connected_host_.
#endif
    StaticString<kMaxHostLength> connected_host_;
    StaticString<kMaxUserAgentLength> user_agent_;  ///< Empty: "takt".
};

}  // namespace takt

#endif  // TAKT_NET_HTTP_CLIENT_HPP
