// HttpClient on WinHTTP (Windows), with gzip decoding.

#if !defined(WIN32_LEAN_AND_MEAN)
#define WIN32_LEAN_AND_MEAN
#endif
#if !defined(NOMINMAX)
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cwchar>
#include <string_view>

#include "takt/containers/static_string.hpp"
#include "takt/net/http_client.hpp"
#include "takt/numeric/integer.hpp"

// Decompression by WinHTTP (Windows 8.1 and later): the SDK defines these only for such targets.
#if !defined(WINHTTP_OPTION_DECOMPRESSION)
#define WINHTTP_OPTION_DECOMPRESSION 118
#endif
#if !defined(WINHTTP_DECOMPRESSION_FLAG_ALL)
#define WINHTTP_DECOMPRESSION_FLAG_ALL 0x00000003
#endif

namespace takt {

namespace {

/// The first status of an answer that is not a success (redirects are not followed: they are answers).
constexpr std::int32_t kFirstErrorStatus{300};

/// The extra headers of a request: "Name: value\r\nName: value".
using HeaderLines = StaticString<(2U * (kMaxHeaderNameLength + 2U + kMaxHeaderValueLength)) + 2U>;

/// A host, a user agent, the name of the header to capture, or the extra header lines, in UTF-16.
using WideText = std::array<wchar_t, HeaderLines::capacity() + 1U>;

/// A target in UTF-16.
using WideTarget = std::array<wchar_t, kMaxTargetLength + 1U>;

/// Converts the UTF-8 @p text to NUL-terminated UTF-16 in @p out.
/// @return false if it is longer than @p out holds or not valid UTF-8.
template <std::size_t Size>
bool to_wide(const std::string_view text, std::array<wchar_t, Size>& out) noexcept {
    constexpr std::size_t kMaxLength{Size - 1U};
    out[0U] = L'\0';
    bool converted{text.empty()};
    if ((!text.empty()) && (text.size() <= kMaxLength)) {
        const int length{::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                               static_cast<int>(text.size()), out.data(),
                                               static_cast<int>(kMaxLength))};
        if (length > 0) {
            out[static_cast<std::size_t>(length)] = L'\0';
            converted = true;
        }
    }
    return converted;
}

/// Appends the extra header @p name: @p value to @p lines (nothing when @p name is empty). @return false if it does
/// not fit.
[[nodiscard]] bool add_header(const std::string_view name, const std::string_view value, HeaderLines& lines) noexcept {
    return name.empty() || (((lines.empty()) || lines.append("\r\n")) && lines.append(name) && lines.append(": ") &&
                            lines.append(value));
}

/// The verb of @p method.
const wchar_t* verb(const HttpMethod method) noexcept {
    const wchar_t* text{L"GET"};
    if (method == HttpMethod::kPost) {
        text = L"POST";
    } else if (method == HttpMethod::kDelete) {
        text = L"DELETE";
    } else {
        // GET.
    }
    return text;
}

/// Maps the error of the WinHTTP call that just failed.
Status last_error_status() noexcept {
    Status status{Status::kSystemError};
    switch (::GetLastError()) {
        case ERROR_WINHTTP_TIMEOUT:
            status = Status::kTimeout;
            break;
        case ERROR_WINHTTP_NAME_NOT_RESOLVED:
        case ERROR_WINHTTP_CANNOT_CONNECT:
        case ERROR_WINHTTP_CONNECTION_ERROR:
        case ERROR_WINHTTP_INVALID_SERVER_RESPONSE:
            status = Status::kDisconnected;
            break;
        case ERROR_NOT_ENOUGH_MEMORY:
            status = Status::kResourceLimit;
            break;
        default:
            // Other errors, such as a certificate that is not trusted (ERROR_WINHTTP_SECURE_FAILURE): keep
            // kSystemError, as with libcurl.
            break;
    }
    return status;
}

/// Milliseconds of @p duration for WinHTTP: at least 1 (0 would mean no timeout), saturated to an int.
int to_winhttp_milliseconds(const Duration duration) noexcept {
    const std::int64_t milliseconds{std::chrono::duration_cast<std::chrono::milliseconds>(duration).count()};
    return (milliseconds < 1) ? 1 : saturating_narrow<int>(milliseconds);
}

/// Copies the value of a header of @p request to @p out (in UTF-8): the header @p name with WINHTTP_QUERY_CUSTOM, or
/// the one of @p info_level with WINHTTP_HEADER_NAME_BY_INDEX. One that is absent or too long leaves @p out empty.
template <std::size_t Capacity>
void capture_header(const HINTERNET request, const DWORD info_level, const wchar_t* const name,
                    StaticString<Capacity>& out) noexcept {
    std::array<wchar_t, Capacity + 1U> value{};
    DWORD bytes{static_cast<DWORD>((value.size() - 1U) * sizeof(wchar_t))};
    if (::WinHttpQueryHeaders(request, info_level, name, value.data(), &bytes, WINHTTP_NO_HEADER_INDEX) != FALSE) {
        std::array<char, Capacity + 1U> narrow{};
        const int length{::WideCharToMultiByte(CP_UTF8, 0U, value.data(), static_cast<int>(bytes / sizeof(wchar_t)),
                                               narrow.data(), static_cast<int>(Capacity), nullptr, nullptr)};
        if (length > 0) {
            // It fits: narrow holds at most Capacity characters.
            static_cast<void>(out.assign(std::string_view{narrow.data(), static_cast<std::size_t>(length)}));
        }
    }
}

/// Reads the body of @p request into @p body. @return kOk, kResourceLimit if it does not fit, or an error.
Status read_body(const HINTERNET request, const Span<char> body, std::size_t& size) noexcept {
    Status status{Status::kOk};
    bool more{true};
    size = 0U;
    // Each round but the last reads at least one character.
    for (std::size_t round{0U}; more && is_ok(status) && (round <= body.size()); ++round) {
        const std::size_t room{body.size() - size};
        DWORD count{0U};
        if (room == 0U) {
            // Full: the body fits only if nothing is left.
            if (::WinHttpQueryDataAvailable(request, &count) == FALSE) {
                status = last_error_status();
            } else if (count == 0U) {
                more = false;
            } else {
                status = Status::kResourceLimit;
            }
        } else if (::WinHttpReadData(request, body.subspan(size).data(), saturating_narrow<DWORD>(room), &count) ==
                   FALSE) {
            status = last_error_status();
        } else if (count == 0U) {
            more = false;
        } else {
            size += count;
        }
    }
    return status;
}

}  // namespace

Status initialize_network() noexcept {
    return Status::kOk;
}

void shutdown_network() noexcept {}

HttpClient::~HttpClient() {
    close();
}

Status HttpClient::open() noexcept {
    Status status{Status::kOk};
    if (session_ == nullptr) {
        WideText agent{};
        static_cast<void>(to_wide(effective_user_agent(), agent));  // A name that is not UTF-8 is sent empty.
        // The proxy settings of the user (as the browsers use them), and TLS from the system. WinHTTP checks no
        // certificate revocation by default, which a corporate proxy's certificates can fail.
        const HINTERNET session{::WinHttpOpen(agent.data(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                              WINHTTP_NO_PROXY_BYPASS, 0U)};
        if (session == nullptr) {
            status = last_error_status();
        } else {
            // Ask for gzip and deflate and decode them: the body read is the content.
            DWORD decompression{WINHTTP_DECOMPRESSION_FLAG_ALL};
            if (::WinHttpSetOption(session, WINHTTP_OPTION_DECOMPRESSION, &decompression, sizeof(decompression)) ==
                FALSE) {
                status = last_error_status();
                static_cast<void>(::WinHttpCloseHandle(session));  // Nothing could be done about an error.
            } else {
                session_ = session;
            }
        }
    }
    return status;
}

void HttpClient::close() noexcept {
    if (connection_ != nullptr) {
        static_cast<void>(::WinHttpCloseHandle(connection_));  // Nothing could be done about an error.
        connection_ = nullptr;
    }
    if (session_ != nullptr) {
        static_cast<void>(::WinHttpCloseHandle(session_));  // Nothing could be done about an error.
        session_ = nullptr;
    }
    connected_host_.clear();
}

Status HttpClient::send(const HttpRequest& request, const Span<char> body, HttpResponse& response) noexcept {
    response = HttpResponse{};
    WideText host{};
    WideTarget target{};
    WideText header_name{};
    WideText extra_headers{};  // "Name: value\r\nName: value", or empty.
    HeaderLines headers{};
    const bool valid{is_valid_request(request) && add_header(request.header_name, request.header_value, headers) &&
                     add_header(request.second_header_name, request.second_header_value, headers) &&
                     to_wide(request.host, host) && to_wide(request.target, target) &&
                     to_wide(request.capture_header, header_name) && to_wide(headers.view(), extra_headers)};
    Status status{valid ? Status::kOk : Status::kInvalidArgument};
    if (is_ok(status)) {
        status = open();
    }
    if (is_ok(status) && ((connection_ == nullptr) || (connected_host_.view() != request.host))) {
        if (connection_ != nullptr) {
            static_cast<void>(::WinHttpCloseHandle(connection_));  // Nothing could be done about an error.
            connection_ = nullptr;
        }
        connection_ = ::WinHttpConnect(session_, host.data(), INTERNET_DEFAULT_HTTPS_PORT, 0U);
        if (connection_ == nullptr) {
            status = last_error_status();
            connected_host_.clear();
        } else {
            static_cast<void>(connected_host_.assign(request.host));  // It fits: the request was checked.
        }
    }
    HINTERNET handle{nullptr};
    if (is_ok(status)) {
        handle = ::WinHttpOpenRequest(connection_, verb(request.method), target.data(), nullptr, WINHTTP_NO_REFERER,
                                      WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        if (handle == nullptr) {
            status = last_error_status();
        }
    }
    if (is_ok(status)) {
        const int timeout{to_winhttp_milliseconds(request.timeout)};
        // A redirect is an answer, as with libcurl: WinHTTP would follow it with the extra headers.
        DWORD no_redirects{WINHTTP_DISABLE_REDIRECTS};
        if ((::WinHttpSetOption(handle, WINHTTP_OPTION_DISABLE_FEATURE, &no_redirects, sizeof(no_redirects)) ==
             FALSE) ||
            (::WinHttpSetTimeouts(handle, timeout, timeout, timeout, timeout) == FALSE) ||
            (::WinHttpSendRequest(handle, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : extra_headers.data(),
                                  static_cast<DWORD>(std::wcslen(extra_headers.data())), WINHTTP_NO_REQUEST_DATA, 0U,
                                  0U, 0U) == FALSE) ||
            (::WinHttpReceiveResponse(handle, nullptr) == FALSE)) {
            status = last_error_status();
        }
    }
    if (is_ok(status)) {
        DWORD code{0U};
        DWORD size{sizeof(code)};
        if (::WinHttpQueryHeaders(handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                  WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX) == FALSE) {
            status = last_error_status();
        } else {
            response.status_code = saturating_narrow<std::int32_t>(code);
        }
    }
    if (is_ok(status) && (!request.capture_header.empty())) {
        capture_header(handle, WINHTTP_QUERY_CUSTOM, header_name.data(), response.captured_header);
    }
    if (is_ok(status)) {
        capture_header(handle, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, response.location);
    }
    if (is_ok(status)) {
        // An error answer whose body could not be read is still an answer (some servers' 502 pages say gzip and are
        // not): its status says what happened, its body is dropped.
        const Status read{read_body(handle, body, response.body_size)};
        if ((!is_ok(read)) && (response.status_code >= kFirstErrorStatus)) {
            response.body_size = 0U;
        } else {
            status = read;
        }
    }
    if (handle != nullptr) {
        static_cast<void>(::WinHttpCloseHandle(handle));  // Nothing could be done about an error.
    }
    return status;
}

}  // namespace takt
