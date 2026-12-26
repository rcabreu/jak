#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include <irc/proto/message.hpp>

using irc::proto::Message;
using irc::proto::ParseError;
using irc::proto::parseMessage;
using irc::proto::Prefix;
using irc::proto::SerializeError;
using irc::proto::serializeMessage;
using irc::proto::Tag;

namespace {

struct ParseSuccessCase {
    std::string_view name;
    std::string_view input;
    Message expected;
};

struct ParseErrorCase {
    std::string_view name;
    std::string input;
    ParseError expected;
};

struct SerializeErrorCase {
    std::string_view name;
    Message input;
    SerializeError expected;
};

std::string randomString(std::mt19937 &rng, std::string_view alphabet, std::size_t minLen,
                         std::size_t maxLen) {
    std::uniform_int_distribution<std::size_t> lenDist(minLen, maxLen);
    std::uniform_int_distribution<std::size_t> charDist(0, alphabet.size() - 1);
    std::size_t length = lenDist(rng);
    std::string result;
    result.reserve(length);
    for (std::size_t idx = 0; idx < length; ++idx) {
        result.push_back(alphabet[charDist(rng)]);
    }
    return result;
}

Message randomValidMessage(std::mt19937 &rng) {
    constexpr std::string_view kKeyChars =
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-";
    constexpr std::string_view kVendorChars = "abcdefghijklmnopqrstuvwxyz0123456789.-";
    constexpr std::string_view kTagValChars = "abcXYZ012;: \\s\r\n=+/_-";
    constexpr std::string_view kIdentChars = "abcXYZ012_-[]";
    constexpr std::string_view kHostChars = "abc012.-:";
    constexpr std::string_view kAlphaUpper = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    constexpr std::string_view kDigits = "0123456789";
    constexpr std::string_view kMidParamChars = "abcXYZ012#&+_-/=";
    constexpr std::string_view kTrailChars = "abcXYZ012 :;#@!+-_";

    std::uniform_int_distribution<int> tagCountDist(0, 4);
    std::uniform_int_distribution<int> tagKindDist(0, 2);
    std::uniform_int_distribution<int> boolDist(0, 1);
    std::uniform_int_distribution<int> prefixKindDist(0, 4);
    std::uniform_int_distribution<int> paramCountDist(0, 5);

    Message msg;

    int tagCount = tagCountDist(rng);
    for (int idx = 0; idx < tagCount; ++idx) {
        std::string key;
        if (boolDist(rng) == 1) {
            key.push_back('+');
        }
        if (boolDist(rng) == 1) {
            key += randomString(rng, kVendorChars, /*minLen=*/1, /*maxLen=*/8);
            key.push_back('/');
        }
        key += randomString(rng, kKeyChars, /*minLen=*/1, /*maxLen=*/8);

        std::optional<std::string> value;
        int kind = tagKindDist(rng);
        if (kind == 1) {
            value = std::string{};
        } else if (kind == 2) {
            value = randomString(rng, kTagValChars, /*minLen=*/1, /*maxLen=*/16);
        }
        msg.tags.push_back(Tag{std::move(key), std::move(value)});
    }

    int prefixKind = prefixKindDist(rng);
    if (prefixKind > 0) {
        Prefix prefix;
        prefix.name = randomString(rng, kIdentChars, /*minLen=*/1, /*maxLen=*/10);
        if (prefixKind == 2 || prefixKind == 4) {
            prefix.user = randomString(rng, kIdentChars, /*minLen=*/1, /*maxLen=*/8);
        }
        if (prefixKind == 3 || prefixKind == 4) {
            prefix.host = randomString(rng, kHostChars, /*minLen=*/1, /*maxLen=*/12);
        }
        msg.prefix = std::move(prefix);
    }

    if (boolDist(rng) == 0) {
        msg.command = randomString(rng, kAlphaUpper, /*minLen=*/1, /*maxLen=*/10);
    } else {
        msg.command = randomString(rng, kDigits, /*minLen=*/3, /*maxLen=*/3);
    }

    int paramCount = paramCountDist(rng);
    for (int idx = 0; idx < paramCount; ++idx) {
        if (idx + 1 < paramCount) {
            msg.params.push_back(randomString(rng, kMidParamChars, /*minLen=*/1, /*maxLen=*/10));
        } else {
            msg.params.push_back(randomString(rng, kTrailChars, /*minLen=*/0, /*maxLen=*/24));
        }
    }

    return msg;
}

}

TEST_CASE("parseMessage parses valid IRC lines", "[parser][table]") {
    const std::vector<ParseSuccessCase> cases = {
        {
            "bare command",
            "QUIT\r\n",
            Message{{}, std::nullopt, "QUIT", {}},
        },
        {
            "lowercase alpha command normalized to uppercase",
            "ping :irc.example.org\r\n",
            Message{{}, std::nullopt, "PING", {"irc.example.org"}},
        },
        {
            "line without CRLF and with LF only",
            "PONG token\n",
            Message{{}, std::nullopt, "PONG", {"token"}},
        },
        {
            "bare line without line ending",
            "JOIN #bitchx",
            Message{{}, std::nullopt, "JOIN", {"#bitchx"}},
        },
        {
            "trailing single token matches non-trailing form",
            "JOIN :#bitchx\r\n",
            Message{{}, std::nullopt, "JOIN", {"#bitchx"}},
        },
        {
            "numeric reply with server prefix and trailing text",
            ":irc.libera.chat 001 alice :Welcome to Libera.Chat\r\n",
            Message{
                {},
                Prefix{"irc.libera.chat", std::nullopt, std::nullopt},
                "001",
                {"alice", "Welcome to Libera.Chat"},
            },
        },
        {
            "full nick!user@host prefix and PRIVMSG",
            ":bob!~bob@host.example PRIVMSG #jak :hello: world  with spaces\r\n",
            Message{
                {},
                Prefix{"bob", "~bob", "host.example"},
                "PRIVMSG",
                {"#jak", "hello: world  with spaces"},
            },
        },
        {
            "prefix with nick@host only",
            ":bob@host.example PART #jak :bye\r\n",
            Message{
                {},
                Prefix{"bob", std::nullopt, "host.example"},
                "PART",
                {"#jak", "bye"},
            },
        },
        {
            "prefix with nick!user only",
            ":bob!~bob NICK :bobby\r\n",
            Message{
                {},
                Prefix{"bob", "~bob", std::nullopt},
                "NICK",
                {"bobby"},
            },
        },
        {
            "empty trailing parameter preserved",
            "TOPIC #jak :\r\n",
            Message{{}, std::nullopt, "TOPIC", {"#jak", ""}},
        },
        {
            "trailing parameter starting with colon",
            "PRIVMSG #jak :::)\r\n",
            Message{{}, std::nullopt, "PRIVMSG", {"#jak", "::)"}},
        },
        {
            "multiple spaces between tokens and trailing spaces ignored",
            ":srv   MODE   #jak   +nt   \r\n",
            Message{
                {},
                Prefix{"srv", std::nullopt, std::nullopt},
                "MODE",
                {"#jak", "+nt"},
            },
        },
        {
            "IRCv3 tags with flag, empty value, vendor prefix, and escapes",
            "@aaa=bbb;ccc;+example.com/ddd=;msg=a\\:b\\sc\\\\d\\re\\nf\\x\\ :nick!u@h PRIVMSG #c "
            ":hi\r\n",
            Message{
                {
                    Tag{"aaa", "bbb"},
                    Tag{"ccc", std::nullopt},
                    Tag{"+example.com/ddd", ""},
                    Tag{"msg", std::string("a;b c\\d\re\nfx")},
                },
                Prefix{"nick", "u", "h"},
                "PRIVMSG",
                {"#c", "hi"},
            },
        },
        {
            "tags without prefix",
            "@time=2026-12-26T00:00:00.000Z PING :12345\r\n",
            Message{
                {Tag{"time", "2026-12-26T00:00:00.000Z"}},
                std::nullopt,
                "PING",
                {"12345"},
            },
        },
    };

    for (const auto &testCase : cases) {
        INFO(testCase.name);
        auto parsed = parseMessage(testCase.input);
        REQUIRE(parsed.has_value());
        REQUIRE(*parsed == testCase.expected);
    }
}

TEST_CASE("parseMessage rejects malformed IRC lines with typed errors", "[parser][table]") {
    const std::vector<ParseErrorCase> cases = {
        {"empty string", "", ParseError::EmptyMessage},
        {"only CRLF", "\r\n", ParseError::EmptyMessage},
        {"only spaces", "    \r\n", ParseError::EmptyMessage},
        {"embedded NUL", std::string("PING \0foo\r\n", 11), ParseError::InvalidControlChar},
        {"embedded CR", "PING foo\rbar\r\n", ParseError::InvalidControlChar},
        {"embedded LF", "PING foo\nbar\r\n", ParseError::InvalidControlChar},
        {"trailing bare CR", "PING foo\r", ParseError::InvalidControlChar},
        {"double CR before LF", "PING foo\r\r\n", ParseError::InvalidControlChar},
        {"empty tag block", "@ PING\r\n", ParseError::InvalidTag},
        {"tag block only", "@a=1\r\n", ParseError::MissingCommand},
        {"leading semicolon in tags", "@;a=1 PING\r\n", ParseError::InvalidTag},
        {"trailing semicolon in tags", "@a=1; PING\r\n", ParseError::InvalidTag},
        {"empty tag key before equals", "@=val PING\r\n", ParseError::InvalidTag},
        {"invalid char in tag key", "@bad$key=1 PING\r\n", ParseError::InvalidTag},
        {"empty vendor in tag key", "@/key=1 PING\r\n", ParseError::InvalidTag},
        {"empty key after vendor slash", "@vendor/=1 PING\r\n", ParseError::InvalidTag},
        {"multiple slashes in tag key", "@a/b/c=1 PING\r\n", ParseError::InvalidTag},
        {"empty prefix", ": PING\r\n", ParseError::InvalidPrefix},
        {"prefix only without command", ":nick!u@h\r\n", ParseError::MissingCommand},
        {"prefix with empty nick before bang", ":!user@host PING\r\n", ParseError::InvalidPrefix},
        {"prefix with empty user", ":nick!@host PING\r\n", ParseError::InvalidPrefix},
        {"prefix with empty host", ":nick!user@ PING\r\n", ParseError::InvalidPrefix},
        {"prefix with duplicate at", ":nick@a@b PING\r\n", ParseError::InvalidPrefix},
        {"prefix with bang after at", ":nick@host!user PING\r\n", ParseError::InvalidPrefix},
        {"two-digit numeric command", "01 alice\r\n", ParseError::InvalidCommand},
        {"four-digit numeric command", "0001 alice\r\n", ParseError::InvalidCommand},
        {"mixed alphanumeric command", "PING1\r\n", ParseError::InvalidCommand},
        {"punctuation command", "!\r\n", ParseError::InvalidCommand},
    };

    for (const auto &testCase : cases) {
        INFO(testCase.name);
        auto parsed = parseMessage(testCase.input);
        REQUIRE_FALSE(parsed.has_value());
        REQUIRE(parsed.error() == testCase.expected);
    }
}

TEST_CASE("serializeMessage formats canonical wire lines", "[parser][serialize]") {
    Message msg{
        {
            Tag{"+vendor/k", "a;b c\\d\re\n"},
            Tag{"flag", std::nullopt},
            Tag{"empty", ""},
        },
        Prefix{"alice", "~alice", "example.org"},
        "privmsg",
        {"#jak", "hello world"},
    };

    auto wire = serializeMessage(msg);
    REQUIRE(wire.has_value());
    REQUIRE(*wire ==
            "@+vendor/k=a\\:b\\sc\\\\d\\re\\n;flag;empty= :alice!~alice@example.org PRIVMSG #jak "
            ":hello world\r\n");

    Message emptyTrailing{{}, std::nullopt, "TOPIC", {"#jak", ""}};
    auto topicWire = serializeMessage(emptyTrailing);
    REQUIRE(topicWire.has_value());
    REQUIRE(*topicWire == "TOPIC #jak :\r\n");

    Message colonTrailing{{}, std::nullopt, "PRIVMSG", {"#jak", ":)"}};
    auto colonWire = serializeMessage(colonTrailing);
    REQUIRE(colonWire.has_value());
    REQUIRE(*colonWire == "PRIVMSG #jak ::)\r\n");
}

TEST_CASE("serializeMessage rejects invalid messages with typed errors", "[parser][serialize]") {
    const std::vector<SerializeErrorCase> cases = {
        {
            "empty tag key",
            Message{{Tag{"", "1"}}, std::nullopt, "PING", {}},
            SerializeError::InvalidTagKey,
        },
        {
            "NUL in tag value",
            Message{{Tag{"k", std::string("a\0b", 3)}}, std::nullopt, "PING", {}},
            SerializeError::InvalidTagValue,
        },
        {
            "empty prefix name",
            Message{{}, Prefix{"", std::nullopt, std::nullopt}, "PING", {}},
            SerializeError::InvalidPrefix,
        },
        {
            "space in prefix name",
            Message{{}, Prefix{"bad nick", std::nullopt, std::nullopt}, "PING", {}},
            SerializeError::InvalidPrefix,
        },
        {
            "empty prefix user",
            Message{{}, Prefix{"nick", "", std::nullopt}, "PING", {}},
            SerializeError::InvalidPrefix,
        },
        {
            "empty command",
            Message{{}, std::nullopt, "", {}},
            SerializeError::InvalidCommand,
        },
        {
            "invalid command digits",
            Message{{}, std::nullopt, "12", {}},
            SerializeError::InvalidCommand,
        },
        {
            "space in middle param",
            Message{{}, std::nullopt, "PRIVMSG", {"#bad chan", "hi"}},
            SerializeError::InvalidParam,
        },
        {
            "empty middle param",
            Message{{}, std::nullopt, "PRIVMSG", {"", "hi"}},
            SerializeError::InvalidParam,
        },
        {
            "colon-prefixed middle param",
            Message{{}, std::nullopt, "PRIVMSG", {":#chan", "hi"}},
            SerializeError::InvalidParam,
        },
        {
            "newline in trailing param",
            Message{{}, std::nullopt, "PRIVMSG", {"#chan", "line1\nline2"}},
            SerializeError::InvalidParam,
        },
        {
            "NUL in trailing param",
            Message{{}, std::nullopt, "PRIVMSG", {"#chan", std::string("a\0b", 3)}},
            SerializeError::InvalidParam,
        },
    };

    for (const auto &testCase : cases) {
        INFO(testCase.name);
        auto wire = serializeMessage(testCase.input);
        REQUIRE_FALSE(wire.has_value());
        REQUIRE(wire.error() == testCase.expected);
    }
}

TEST_CASE("round-trip property holds across 500 seeded messages", "[parser][property]") {
    constexpr unsigned int kSeed = 0x5EED1234U;
    std::mt19937 rng(kSeed);

    for (int iteration = 0; iteration < 500; ++iteration) {
        Message original = randomValidMessage(rng);
        auto wire = serializeMessage(original);
        REQUIRE(wire.has_value());
        REQUIRE(wire->ends_with("\r\n"));

        auto parsed = parseMessage(*wire);
        REQUIRE(parsed.has_value());
        REQUIRE(*parsed == original);

        auto reserialized = serializeMessage(*parsed);
        REQUIRE(reserialized.has_value());
        REQUIRE(*reserialized == *wire);
    }
}

TEST_CASE("parseMessage handles adversarial inputs and truncations safely", "[parser][property]") {
    const std::string_view sample =
        "@k1=v\\:1;+v.org/k2 :nick!u@host.org PRIVMSG #chan :hello :world\r\n";
    constexpr std::size_t kStart = 0;
    for (std::size_t len = 0; len <= sample.size(); ++len) {
        auto result = parseMessage(sample.substr(kStart, len));
        (void)result;
    }

    constexpr unsigned int kNoiseSeed = 0xBADC0FFEU;
    std::mt19937 rng(kNoiseSeed);
    std::uniform_int_distribution<int> byteDist(0, 255);
    std::uniform_int_distribution<std::size_t> lenDist(0, 128);

    for (int iteration = 0; iteration < 500; ++iteration) {
        std::size_t len = lenDist(rng);
        std::string noise(len, '\0');
        for (std::size_t idx = 0; idx < len; ++idx) {
            noise[idx] = static_cast<char>(byteDist(rng));
        }
        auto result = parseMessage(noise);
        if (result.has_value()) {
            auto reserialized = serializeMessage(*result);
            REQUIRE(reserialized.has_value());
        }
    }
}
