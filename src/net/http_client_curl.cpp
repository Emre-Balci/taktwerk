// HttpClient on libcurl (Linux and macOS), with gzip decoding.

#include <curl/curl.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>

#include "takt/containers/static_string.hpp"
#include "takt/net/http_client.hpp"
#include "takt/numeric/integer.hpp"

namespace takt {

namespace {

/// The first status of an answer that is not a success (redirects are not followed: they are answers).
constexpr long kFirstErrorStatus{300L};

/// "https://" + host + target.
using Url = StaticString<8U + kMaxHostLength + kMaxTargetLength>;

/// Where the write callback puts the body.
struct BodySink final {
    Span<char> buffer;
    std::size_t size{0U};
    bool overflow{false};
};

/// Where the header callback keeps the captured header and the Location of a redirect.
struct HeaderSink final {
    std::string_view name;
    HttpResponse* response{nullptr};
};

constexpr std::string_view kLocation{"location"};

// libcurl calls these with C linkage conventions, which C++ functions without exceptions share on the supported
// platforms.
// NOLINTNEXTLINE(readability-non-const-parameter): libcurl's CURLOPT_WRITEFUNCTION signature.
std::size_t write_body(char* const data, const std::size_t size, const std::size_t count,
                       void* const context) noexcept {
    BodySink& sink{*static_cast<BodySink*>(context)};
    const std::size_t length{size * count};  // libcurl guarantees size == 1.
    std::size_t taken{0U};
    if (sink.buffer.in_bounds(sink.size, length)) {
        for (std::size_t index{0U}; index < length; ++index) {
            sink.buffer[sink.size + index] = data[index];
        }
        sink.size += length;
        taken = length;
    } else {
        sink.overflow = true;  // Taking less than offered makes libcurl stop with CURLE_WRITE_ERROR.
    }
    return taken;
}

std::size_t read_header(char* const data, const std::size_t size, const std::size_t count,
                        void* const context) noexcept {
    HeaderSink& sink{*static_cast<HeaderSink*>(context)};
    const std::size_t length{size * count};
    Span<const char> value{};
    const Span<const char> line{data, length};
    if (match_header(line, sink.name, value)) {
        sink.response->captured_header.clear();
        static_cast<void>(sink.response->captured_header.append(value));  // One that is too long stays empty.
    }
    if (match_header(line, kLocation, value)) {
        // One that is too long stays empty: a redirect without a usable Location.
        sink.response->location.clear();
        static_cast<void>(sink.response->location.append(value));  // See above: it then stays empty.
    }
    return length;
}

/// "Name: value" of an extra header of a request.
using HeaderLine = StaticString<kMaxHeaderNameLength + 2U + kMaxHeaderValueLength>;

/// Forms the line of the extra header @p name: @p value in @p line (empty when @p name is). @return false if it does
/// not fit.
[[nodiscard]] bool form_header(const std::string_view name, const std::string_view value, HeaderLine& line) noexcept {
    line.clear();
    return name.empty() || (line.append(name) && line.append(": ") && line.append(value));
}

/// Appends @p line, if it is not empty, to the header list @p headers (libcurl copies it into a list it allocates; the
/// client is not on a real-time path). @return kOk, or kResourceLimit.
[[nodiscard]] Status add_header(const HeaderLine& line, curl_slist*& headers) noexcept {
    Status status{Status::kOk};
    if (!line.empty()) {
        curl_slist* const extended{::curl_slist_append(headers, line.c_str())};
        if (extended == nullptr) {
            status = Status::kResourceLimit;  // The list is unchanged and still owned by the caller.
        } else {
            headers = extended;
        }
    }
    return status;
}

/// Selects @p method for the next request; a POST sends an empty body.
void set_method(CURL* const curl, const HttpMethod method) noexcept {
    // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg,hicpp-vararg): libcurl's interface.
    switch (method) {
        case HttpMethod::kGet:
            // Fails only for an option that libcurl does not know.
            static_cast<void>(::curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L));
            break;
        case HttpMethod::kPost:
            // Fails only for an option that libcurl does not know.
            static_cast<void>(::curl_easy_setopt(curl, CURLOPT_POST, 1L));
            // Fails only for an option that libcurl does not know.
            static_cast<void>(::curl_easy_setopt(curl, CURLOPT_POSTFIELDS, ""));
            // Fails only for an option that libcurl does not know.
            static_cast<void>(::curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, 0L));
            break;
        case HttpMethod::kDelete:
            // Fails only for an option that libcurl does not know.
            static_cast<void>(::curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L));
            break;
    }
    // A GET or POST resets a custom method; DELETE is one.
    static_cast<void>(
        ::curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, (method == HttpMethod::kDelete) ? "DELETE" : nullptr));
    // NOLINTEND(cppcoreguidelines-pro-type-vararg,hicpp-vararg)
}

/// Milliseconds of @p duration for libcurl: at least 1 (0 would mean no timeout), saturated to a long.
long to_curl_milliseconds(const Duration duration) noexcept {
    const std::int64_t milliseconds{std::chrono::duration_cast<std::chrono::milliseconds>(duration).count()};
    return (milliseconds < 1) ? 1L : saturating_narrow<long>(milliseconds);
}

/// The libcurl errors that mean the host could not be reached or the connection broke.
constexpr std::array<CURLcode, 7U> kDisconnections{{CURLE_COULDNT_RESOLVE_PROXY, CURLE_COULDNT_RESOLVE_HOST,
                                                    CURLE_COULDNT_CONNECT, CURLE_SSL_CONNECT_ERROR, CURLE_GOT_NOTHING,
                                                    CURLE_SEND_ERROR, CURLE_RECV_ERROR}};

// An if-chain rather than a switch: -Wswitch-enum would ask for each of the many CURLcodes.
Status to_status(const CURLcode code, const bool overflow) noexcept {
    Status status{Status::kSystemError};
    if (code == CURLE_OK) {
        status = Status::kOk;
    } else if (code == CURLE_WRITE_ERROR) {
        status = overflow ? Status::kResourceLimit : Status::kSystemError;
    } else if (code == CURLE_OPERATION_TIMEDOUT) {
        status = Status::kTimeout;
    } else {
        for (const CURLcode disconnection : kDisconnections) {
            if (code == disconnection) {
                status = Status::kDisconnected;
            }
        }
    }
    return status;
}

}  // namespace

Status initialize_network() noexcept {
    return (::curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK) ? Status::kOk : Status::kSystemError;
}

void shutdown_network() noexcept {
    ::curl_global_cleanup();
}

HttpClient::~HttpClient() {
    close();
}

Status HttpClient::open() noexcept {
    Status status{Status::kOk};
    if (session_ == nullptr) {
        CURL* const curl{::curl_easy_init()};
        if (curl == nullptr) {
            status = Status::kResourceLimit;
        } else {
            // libcurl copies the strings it is given (CURLOPT_USERAGENT included).
            StaticString<kMaxUserAgentLength> agent{};
            static_cast<void>(agent.assign(effective_user_agent()));  // It fits: set_user_agent() checks the length.
            // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg,hicpp-vararg): libcurl's interface.
            // No signals: timeouts must not use SIGALRM in a multi-threaded process.
            static_cast<void>(::curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L));
            // Without memory for it, none is sent.
            static_cast<void>(::curl_easy_setopt(curl, CURLOPT_USERAGENT, agent.c_str()));
            // Every encoding libcurl decodes (gzip, deflate...), decoded before write_body sees the body.
            static_cast<void>(::curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, ""));
            // Fails only for an option that libcurl does not know.
            static_cast<void>(::curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &write_body));
            // Fails only for an option that libcurl does not know.
            static_cast<void>(::curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, &read_header));
            // NOLINTEND(cppcoreguidelines-pro-type-vararg,hicpp-vararg)
            session_ = curl;
        }
    }
    return status;
}

void HttpClient::close() noexcept {
    if (session_ != nullptr) {
        ::curl_easy_cleanup(session_);  // CURL is void.
        session_ = nullptr;
    }
    connected_host_.clear();
}

Status HttpClient::send(const HttpRequest& request, const Span<char> body, HttpResponse& response) noexcept {
    response = HttpResponse{};
    Url url{};
    HeaderLine first_header{};
    HeaderLine second_header{};
    const bool valid{is_valid_request(request) && url.append("https://") && url.append(request.host) &&
                     url.append(request.target) &&
                     form_header(request.header_name, request.header_value, first_header) &&
                     form_header(request.second_header_name, request.second_header_value, second_header)};
    Status status{valid ? Status::kOk : Status::kInvalidArgument};
    if (is_ok(status)) {
        status = open();
    }
    curl_slist* headers{nullptr};
    if (is_ok(status)) {
        status = add_header(first_header, headers);
    }
    if (is_ok(status)) {
        status = add_header(second_header, headers);
    }
    if (is_ok(status)) {
        CURL* const curl{session_};  // CURL is void.
        BodySink body_sink{body, 0U, false};
        HeaderSink header_sink{request.capture_header, &response};
        const long timeout{to_curl_milliseconds(request.timeout)};
        // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg,hicpp-vararg): libcurl's interface.
        static_cast<void>(::curl_easy_setopt(curl, CURLOPT_URL, url.c_str()));
        set_method(curl, request.method);
        // Fails only for an option that libcurl does not know.
        static_cast<void>(::curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers));
        // Fails only for an option that libcurl does not know.
        static_cast<void>(::curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body_sink));
        // Fails only for an option that libcurl does not know.
        static_cast<void>(::curl_easy_setopt(curl, CURLOPT_HEADERDATA, &header_sink));
        // Fails only for an option that libcurl does not know.
        static_cast<void>(::curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, timeout));
        // Fails only for an option that libcurl does not know.
        static_cast<void>(::curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, timeout));
        const CURLcode performed{::curl_easy_perform(curl)};
        long code{0L};
        // code stays 0 if there was no answer.
        static_cast<void>(::curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code));
        // An error answer whose body could not be taken is still an answer (some servers' 502 pages say gzip and are
        // not: CURLE_BAD_CONTENT_ENCODING): its status says what happened, its body is dropped.
        const bool error_answer{(performed != CURLE_OK) && (code >= kFirstErrorStatus)};
        status = error_answer ? Status::kOk : to_status(performed, body_sink.overflow);
        if (is_ok(status)) {
            response.status_code = saturating_narrow<std::int32_t>(code);
            response.body_size = error_answer ? 0U : body_sink.size;
        }
        // The sinks and the header list live on this stack frame only.
        static_cast<void>(::curl_easy_setopt(curl, CURLOPT_HTTPHEADER, nullptr));
        // Fails only for an option that libcurl does not know.
        static_cast<void>(::curl_easy_setopt(curl, CURLOPT_WRITEDATA, nullptr));
        // Fails only for an option that libcurl does not know.
        static_cast<void>(::curl_easy_setopt(curl, CURLOPT_HEADERDATA, nullptr));
        // NOLINTEND(cppcoreguidelines-pro-type-vararg,hicpp-vararg)
        static_cast<void>(connected_host_.assign(request.host));
    }
    ::curl_slist_free_all(headers);  // Accepts nullptr.
    return status;
}

}  // namespace takt
