#include <fake_irc_server.hpp>

#include <array>
#include <asio.hpp>
#include <asio/ssl.hpp>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <openssl/bio.h>
#include <openssl/buffer.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace jak::test {

namespace {

constexpr std::string_view loopbackHost = "127.0.0.1";
constexpr std::size_t readChunkSize = 4096;

struct CloseSocket {};

using OutboundOp = std::variant<std::string, CloseSocket>;
using WorkGuard = asio::executor_work_guard<asio::io_context::executor_type>;
using TcpSocket = asio::ip::tcp::socket;
using TlsStream = asio::ssl::stream<TcpSocket>;
using TransportStream = std::variant<TcpSocket, TlsStream>;

struct EvpPkeyDeleter {
    void operator()(EVP_PKEY *key) const { EVP_PKEY_free(key); }
};

struct X509Deleter {
    void operator()(X509 *cert) const { X509_free(cert); }
};

struct X509ExtensionDeleter {
    void operator()(X509_EXTENSION *ext) const { X509_EXTENSION_free(ext); }
};

struct BioDeleter {
    void operator()(BIO *bio) const { BIO_free(bio); }
};

using EvpPkeyPtr = std::unique_ptr<EVP_PKEY, EvpPkeyDeleter>;
using X509Ptr = std::unique_ptr<X509, X509Deleter>;
using X509ExtensionPtr = std::unique_ptr<X509_EXTENSION, X509ExtensionDeleter>;
using BioPtr = std::unique_ptr<BIO, BioDeleter>;

struct GeneratedCert {
    std::string certPem;
    std::string keyPem;
};

void addCertExtension(X509 *cert, int nid, const std::string &value) {
    X509V3_CTX ctx;
    X509V3_set_ctx_nodb(&ctx);
    X509V3_set_ctx(&ctx, cert, cert, nullptr, nullptr, /*flags=*/0);
    X509ExtensionPtr ext(X509V3_EXT_conf_nid(nullptr, &ctx, nid, value.c_str()));
    if (!ext || X509_add_ext(cert, ext.get(), /*loc=*/-1) != 1) {
        throw std::runtime_error("Failed to add X509 extension");
    }
}

void populateSelfSignedCert(X509 *cert, EVP_PKEY *key, const std::string &commonName) {
    X509_set_version(cert, /*version=*/2);
    ASN1_INTEGER_set(X509_get_serialNumber(cert), /*v=*/1);
    X509_gmtime_adj(X509_getm_notBefore(cert), /*adj=*/-60);
    X509_gmtime_adj(X509_getm_notAfter(cert), /*adj=*/3600);
    X509_set_pubkey(cert, key);

    X509_NAME *subject = X509_get_subject_name(cert);
    X509_NAME_add_entry_by_txt(subject, "CN", MBSTRING_ASC,
                               reinterpret_cast<const unsigned char *>(commonName.c_str()),
                               /*len=*/-1, /*loc=*/-1, /*set=*/0);
    X509_set_issuer_name(cert, subject);

    addCertExtension(cert, NID_basic_constraints, /*value=*/"critical,CA:TRUE");
    addCertExtension(cert, NID_subject_alt_name, "IP:127.0.0.1,DNS:" + commonName);
}

std::string readBioToString(BIO *bio) {
    BUF_MEM *mem = nullptr;
    BIO_get_mem_ptr(bio, &mem);
    if (mem == nullptr || mem->data == nullptr) {
        return {};
    }
    return std::string(mem->data, mem->length);
}

std::string certToPem(X509 *cert) {
    BioPtr bio(BIO_new(BIO_s_mem()));
    if (!bio || PEM_write_bio_X509(bio.get(), cert) != 1) {
        throw std::runtime_error("Failed to serialize X509 certificate");
    }
    return readBioToString(bio.get());
}

std::string keyToPem(EVP_PKEY *key) {
    BioPtr bio(BIO_new(BIO_s_mem()));
    if (!bio || PEM_write_bio_PrivateKey(bio.get(), key, nullptr, nullptr, /*klen=*/0, nullptr,
                                         nullptr) != 1) {
        throw std::runtime_error("Failed to serialize private key");
    }
    return readBioToString(bio.get());
}

GeneratedCert generateSelfSignedCert(const std::string &commonName) {
    EvpPkeyPtr key(EVP_EC_gen("P-256"));
    X509Ptr cert(X509_new());
    if (!key || !cert) {
        throw std::runtime_error("Failed to allocate OpenSSL key or certificate");
    }
    populateSelfSignedCert(cert.get(), key.get(), commonName);
    if (X509_sign(cert.get(), key.get(), EVP_sha256()) == 0) {
        throw std::runtime_error("Failed to sign X509 certificate");
    }
    return GeneratedCert{certToPem(cert.get()), keyToPem(key.get())};
}

std::string normalizeLine(std::string_view line) {
    if (line.ends_with("\r\n")) {
        line.remove_suffix(2);
    } else if (line.ends_with('\n')) {
        line.remove_suffix(1);
    }
    std::string out;
    out.reserve(line.size() + 2);
    out.append(line);
    out.append("\r\n");
    return out;
}

std::string toAsciiUpper(std::string_view text) {
    std::string upper;
    upper.reserve(text.size());
    for (const char chr : text) {
        const bool isLower = chr >= 'a' && chr <= 'z';
        upper.push_back(isLower ? static_cast<char>(chr - 'a' + 'A') : chr);
    }
    return upper;
}

}

struct FakeIrcServer::Impl {
    Impl(std::vector<ScriptStep> script, FakeServerOptions options)
        : scriptDone_(script.empty()), script_(std::move(script)),
          workGuard_(asio::make_work_guard(io_)), acceptor_(io_) {
        if (options.enableTls) {
            configureServerTls(options);
        }
        const asio::ip::tcp::endpoint endpoint(asio::ip::address_v4::loopback(), 0);
        acceptor_.open(endpoint.protocol());
        acceptor_.set_option(asio::ip::tcp::acceptor::reuse_address(true));
        acceptor_.bind(endpoint);
        acceptor_.listen();
        port_ = static_cast<std::uint16_t>(acceptor_.local_endpoint().port());

        startAccept();
        worker_ = std::thread([this]() { io_.run(); });
    }

    ~Impl() { stop(); }

    Impl(const Impl &) = delete;
    Impl &operator=(const Impl &) = delete;
    Impl(Impl &&) = delete;
    Impl &operator=(Impl &&) = delete;

    [[nodiscard]] std::uint16_t port() const { return port_; }

    [[nodiscard]] std::string certPem() const { return certPem_; }

    void sendLine(std::string_view line) {
        {
            std::lock_guard lock(mutex_);
            if (stopped_) {
                return;
            }
        }
        std::string payload = normalizeLine(line);
        asio::post(io_, [this, payload = std::move(payload)]() mutable {
            enqueueOutbound(std::move(payload));
        });
    }

    [[nodiscard]] std::vector<std::string> receivedLines() const {
        std::lock_guard lock(mutex_);
        return receivedLines_;
    }

    [[nodiscard]] bool waitForConnected(std::chrono::milliseconds timeout) const {
        std::unique_lock lock(mutex_);
        return cv_.wait_for(lock, timeout, [this]() { return connected_ || stopped_; }) &&
               connected_;
    }

    [[nodiscard]] bool waitForReceivedCount(std::size_t count,
                                            std::chrono::milliseconds timeout) const {
        std::unique_lock lock(mutex_);
        return cv_.wait_for(lock, timeout, [this, count]() {
            return receivedLines_.size() >= count || stopped_;
        }) && receivedLines_.size() >= count;
    }

    [[nodiscard]] bool waitForScriptDone(std::chrono::milliseconds timeout) const {
        std::unique_lock lock(mutex_);
        return cv_.wait_for(lock, timeout, [this]() { return scriptDone_ || stopped_; }) &&
               scriptDone_;
    }

    void stop() {
        {
            std::lock_guard lock(mutex_);
            if (stopped_) {
                return;
            }
            stopped_ = true;
        }
        cv_.notify_all();

        asio::post(io_, [this]() { shutdownOnIoThread(); });

        if (worker_.joinable()) {
            worker_.join();
        }
    }

  private:
    void configureServerTls(const FakeServerOptions &options) {
        const GeneratedCert generated = generateSelfSignedCert(options.commonName);
        certPem_ = generated.certPem;
        sslContext_.emplace(asio::ssl::context::tls_server);
        sslContext_->set_options(asio::ssl::context::default_workarounds |
                                 asio::ssl::context::no_sslv2 | asio::ssl::context::no_sslv3 |
                                 asio::ssl::context::no_tlsv1 | asio::ssl::context::no_tlsv1_1 |
                                 asio::ssl::context::single_dh_use);
        sslContext_->use_certificate_chain(
            asio::buffer(generated.certPem.data(), generated.certPem.size()));
        sslContext_->use_private_key(asio::buffer(generated.keyPem.data(), generated.keyPem.size()),
                                     asio::ssl::context::pem);
    }

    void startAccept() {
        acceptor_.async_accept(
            [this](const asio::error_code &ec, TcpSocket peer) { onAccept(ec, std::move(peer)); });
    }

    void onAccept(const asio::error_code &ec, TcpSocket peer) {
        if (closing_ || ec) {
            return;
        }
        if (sslContext_.has_value()) {
            transport_.emplace(std::in_place_type<TlsStream>, std::move(peer), *sslContext_);
            std::get<TlsStream>(*transport_)
                .async_handshake(asio::ssl::stream_base::server,
                                 [this](const asio::error_code &handshakeEc) {
                                     onHandshakeComplete(handshakeEc);
                                 });
            return;
        }
        transport_.emplace(std::in_place_type<TcpSocket>, std::move(peer));
        onClientReady();
    }

    void onHandshakeComplete(const asio::error_code &ec) {
        if (closing_) {
            return;
        }
        if (ec) {
            closeClientSocket();
            transport_.reset();
            startAccept();
            return;
        }
        onClientReady();
    }

    void onClientReady() {
        clientReady_ = true;
        {
            std::lock_guard lock(mutex_);
            connected_ = true;
        }
        cv_.notify_all();
        drainOutbound();
        advanceScript();
        startRead();
    }

    [[nodiscard]] bool hasOpenSocket() const {
        if (!transport_.has_value()) {
            return false;
        }
        return std::visit([](const auto &stream) { return stream.lowest_layer().is_open(); },
                          *transport_);
    }

    [[nodiscard]] bool canDrainOutbound() const {
        return !closing_ && clientReady_ && !writeInFlight_ && hasOpenSocket();
    }

    [[nodiscard]] bool isScriptComplete() const {
        return scriptIndex_ >= script_.size() && outboundQueue_.empty() && !writeInFlight_;
    }

    void startRead() {
        if (closing_ || !hasOpenSocket()) {
            return;
        }
        std::visit(
            [this](auto &stream) {
                stream.async_read_some(
                    asio::buffer(readChunk_),
                    [this](const asio::error_code &ec, std::size_t bytesTransferred) {
                        onReadComplete(ec, bytesTransferred);
                    });
            },
            *transport_);
    }

    void onReadComplete(const asio::error_code &ec, std::size_t bytesTransferred) {
        if (closing_) {
            return;
        }
        if (bytesTransferred > 0) {
            consumeReadBytes(bytesTransferred);
        }
        if (ec) {
            closeClientSocket();
            return;
        }
        startRead();
    }

    void consumeReadBytes(std::size_t bytesTransferred) {
        readBuffer_.append(readChunk_.data(), bytesTransferred);
        while (true) {
            const std::size_t newlinePos = readBuffer_.find('\n');
            if (newlinePos == std::string::npos) {
                break;
            }
            std::string line = readBuffer_.substr(0, newlinePos);
            readBuffer_.erase(0, newlinePos + 1);
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            handleIncomingLine(std::move(line));
        }
    }

    void handleIncomingLine(std::string line) {
        const bool matched = matchesCurrentExpectation(line);
        {
            std::lock_guard lock(mutex_);
            receivedLines_.push_back(std::move(line));
        }
        cv_.notify_all();
        if (matched) {
            ++scriptIndex_;
            advanceScript();
        }
    }

    [[nodiscard]] bool matchesCurrentExpectation(std::string_view line) const {
        if (scriptIndex_ >= script_.size()) {
            return false;
        }
        const auto *expected = std::get_if<ExpectCommand>(&script_[scriptIndex_]);
        if (expected == nullptr) {
            return false;
        }
        const auto parsed = irc::proto::parseMessage(line);
        return parsed.has_value() && parsed->command == toAsciiUpper(expected->command);
    }

    void advanceScript() {
        while (scriptIndex_ < script_.size()) {
            if (std::holds_alternative<ExpectCommand>(script_[scriptIndex_])) {
                break;
            }
            const ScriptStep &step = script_[scriptIndex_];
            ++scriptIndex_;
            executeOutboundStep(step);
        }
        updateScriptDone();
    }

    void executeOutboundStep(const ScriptStep &step) {
        if (const auto *sendLineStep = std::get_if<SendLine>(&step)) {
            enqueueOutbound(/*op=*/normalizeLine(sendLineStep->line));
        } else if (const auto *sendRawStep = std::get_if<SendRaw>(&step)) {
            enqueueOutbound(sendRawStep->bytes);
        } else if (std::holds_alternative<CloseConnection>(step)) {
            enqueueOutbound(/*op=*/CloseSocket{});
        }
    }

    void enqueueOutbound(OutboundOp op) {
        if (closing_) {
            return;
        }
        outboundQueue_.push_back(std::move(op));
        drainOutbound();
    }

    void drainOutbound() {
        if (!canDrainOutbound()) {
            return;
        }
        if (outboundQueue_.empty()) {
            updateScriptDone();
            return;
        }
        if (std::holds_alternative<CloseSocket>(outboundQueue_.front())) {
            outboundQueue_.pop_front();
            closeClientSocket();
            updateScriptDone();
            return;
        }
        startWriteFront();
    }

    void startWriteFront() {
        const auto &payload = std::get<std::string>(outboundQueue_.front());
        writeInFlight_ = true;
        std::visit(
            [this, &payload](auto &stream) {
                asio::async_write(
                    stream, asio::buffer(payload.data(), payload.size()),
                    [this](const asio::error_code &ec, std::size_t) { onWriteComplete(ec); });
            },
            *transport_);
    }

    void onWriteComplete(const asio::error_code &ec) {
        writeInFlight_ = false;
        if (!outboundQueue_.empty()) {
            outboundQueue_.pop_front();
        }
        if (closing_ || ec) {
            return;
        }
        drainOutbound();
    }

    void updateScriptDone() {
        if (!isScriptComplete()) {
            return;
        }
        {
            std::lock_guard lock(mutex_);
            if (scriptDone_) {
                return;
            }
            scriptDone_ = true;
        }
        cv_.notify_all();
    }

    void closeAcceptor() {
        if (acceptor_.is_open()) {
            asio::error_code ignore;
            acceptor_.close(ignore);
        }
    }

    void closeClientSocket() {
        clientReady_ = false;
        if (!hasOpenSocket()) {
            return;
        }
        std::visit(
            [](auto &stream) {
                asio::error_code ignore;
                stream.lowest_layer().shutdown(asio::ip::tcp::socket::shutdown_both, ignore);
                stream.lowest_layer().close(ignore);
            },
            *transport_);
    }

    void shutdownOnIoThread() {
        closing_ = true;
        closeAcceptor();
        closeClientSocket();
        outboundQueue_.clear();
        workGuard_.reset();
    }

    mutable std::mutex mutex_;
    mutable std::condition_variable cv_;
    std::vector<std::string> receivedLines_;
    bool connected_ = false;
    bool scriptDone_ = false;
    bool stopped_ = false;

    std::uint16_t port_ = 0;
    std::string certPem_;
    std::vector<ScriptStep> script_;
    std::size_t scriptIndex_ = 0;
    std::array<char, readChunkSize> readChunk_{};
    std::string readBuffer_;
    std::deque<OutboundOp> outboundQueue_;
    bool clientReady_ = false;
    bool writeInFlight_ = false;
    bool closing_ = false;

    asio::io_context io_;
    std::optional<WorkGuard> workGuard_;
    asio::ip::tcp::acceptor acceptor_;
    std::optional<asio::ssl::context> sslContext_;
    std::optional<TransportStream> transport_;
    std::thread worker_;
};

FakeIrcServer::FakeIrcServer(std::vector<ScriptStep> script)
    : FakeIrcServer(std::move(script), FakeServerOptions{}) {}

FakeIrcServer::FakeIrcServer(std::vector<ScriptStep> script, FakeServerOptions options)
    : impl_(std::make_unique<Impl>(std::move(script), std::move(options))) {}

FakeIrcServer::~FakeIrcServer() { stop(); }

std::string FakeIrcServer::host() const { return std::string(loopbackHost); }

std::uint16_t FakeIrcServer::port() const { return impl_->port(); }

std::string FakeIrcServer::certPem() const { return impl_->certPem(); }

void FakeIrcServer::sendLine(std::string_view line) { impl_->sendLine(line); }

std::vector<std::string> FakeIrcServer::receivedLines() const { return impl_->receivedLines(); }

std::vector<irc::proto::Message> FakeIrcServer::receivedMessages() const {
    const auto lines = receivedLines();
    std::vector<irc::proto::Message> messages;
    messages.reserve(lines.size());
    for (const auto &line : lines) {
        if (auto parsed = irc::proto::parseMessage(line)) {
            messages.push_back(std::move(*parsed));
        }
    }
    return messages;
}

bool FakeIrcServer::waitForConnected(std::chrono::milliseconds timeout) const {
    return impl_->waitForConnected(timeout);
}

bool FakeIrcServer::waitForReceivedCount(std::size_t count,
                                         std::chrono::milliseconds timeout) const {
    return impl_->waitForReceivedCount(count, timeout);
}

bool FakeIrcServer::waitForScriptDone(std::chrono::milliseconds timeout) const {
    return impl_->waitForScriptDone(timeout);
}

void FakeIrcServer::stop() { impl_->stop(); }

}
