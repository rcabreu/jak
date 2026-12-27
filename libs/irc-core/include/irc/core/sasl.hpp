#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace irc::core {

struct SaslCredentials {
    std::string username;
    std::string password;
    std::string authzid;
    bool operator==(const SaslCredentials &) const = default;
};

enum class SaslState {
    Disabled,
    NegotiatingCap,
    Authenticating,
    Succeeded,
    Failed,
};

[[nodiscard]] std::string base64Encode(std::string_view input);
[[nodiscard]] std::string encodeSaslPlain(const SaslCredentials &credentials);
[[nodiscard]] std::vector<std::string> chunkSaslPayload(std::string_view encoded);

}
