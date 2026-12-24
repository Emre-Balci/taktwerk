#include "takt/net/http_client.hpp"

#include <string_view>

#include "takt/net/http_transport.hpp"

namespace takt {

bool HttpClient::set_user_agent(const std::string_view user_agent) noexcept {
    const bool valid{(user_agent.size() <= kMaxUserAgentLength) && is_header_text(user_agent)};
    if (valid) {
        // Cannot fail: the length was checked.
        static_cast<void>(user_agent_.assign(user_agent));
    }
    return valid;
}

}  // namespace takt
