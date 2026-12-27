#include <irc/core/sasl.hpp>

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace irc::core {

namespace {

constexpr std::string_view base64Alphabet =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr std::size_t saslChunkSize = 400;

unsigned int byteAt(std::string_view chunk, std::size_t index) {
    return index < chunk.size() ? static_cast<unsigned char>(chunk[index]) : 0U;
}

void appendBase64Triple(std::string &out, std::string_view chunk) {
    const unsigned int b0 = byteAt(chunk, /*index=*/0);
    const unsigned int b1 = byteAt(chunk, /*index=*/1);
    const unsigned int b2 = byteAt(chunk, /*index=*/2);
    const unsigned int triple = (b0 << 16U) | (b1 << 8U) | b2;
    out.push_back(base64Alphabet[(triple >> 18U) & 0x3FU]);
    out.push_back(base64Alphabet[(triple >> 12U) & 0x3FU]);
    out.push_back(chunk.size() > 1 ? base64Alphabet[(triple >> 6U) & 0x3FU] : '=');
    out.push_back(chunk.size() > 2 ? base64Alphabet[triple & 0x3FU] : '=');
}

}

std::string base64Encode(std::string_view input) {
    std::string encoded;
    encoded.reserve(((input.size() + 2) / 3) * 4);
    for (std::size_t offset = 0; offset < input.size(); offset += 3) {
        const std::size_t count = std::min<std::size_t>(3, input.size() - offset);
        appendBase64Triple(encoded, input.substr(offset, count));
    }
    return encoded;
}

std::string encodeSaslPlain(const SaslCredentials &credentials) {
    std::string payload;
    payload.reserve(credentials.authzid.size() + credentials.username.size() +
                    credentials.password.size() + 2);
    payload.append(credentials.authzid);
    payload.push_back('\0');
    payload.append(credentials.username);
    payload.push_back('\0');
    payload.append(credentials.password);
    return base64Encode(payload);
}

std::vector<std::string> chunkSaslPayload(std::string_view encoded) {
    std::vector<std::string> chunks;
    for (std::size_t offset = 0; offset < encoded.size(); offset += saslChunkSize) {
        chunks.emplace_back(encoded.substr(offset, saslChunkSize));
    }
    if (encoded.empty() || encoded.size() % saslChunkSize == 0) {
        chunks.emplace_back("+");
    }
    return chunks;
}

}
