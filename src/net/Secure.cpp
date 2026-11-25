// End-to-end encryption for connections relayed by cyeip-relay.
//
// Handshake (inside the relayed WebSocket):
//   client -> SECURE_INIT   { client X25519 public key, client nonce }
//   host   -> SECURE_ACCEPT { host X25519 public key, host nonce, confirmation }
// Keys: HKDF-SHA256(salt = SHA-256("cyeip-e2e-v1" || token), ikm = X25519 secret,
//                   info = SHA-256(transcript)) -> client key, host key, confirmation key.
// The confirmation (HMAC of the transcript) proves to the client that the host knows
// the token; the host learns the same about the client when the first sealed message
// opens. Messages: 8-byte counter || AES-256-GCM(ciphertext) || 16-byte tag, the
// counter being the nonce and the associated data. A sliding window rejects replays.

#include "Internal.h"

#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/kdf.h>
#include <openssl/rand.h>

#include <array>
#include <atomic>
#include <bitset>
#include <mutex>

namespace cyeip::net {

// Handshake messages (named namespace: reflection needs types with linkage).
struct SecureInitMeta {
    std::uint32_t version = 1;
    std::string publicKey; // hex
    std::string nonce;     // hex
};
struct SecureAcceptMeta {
    std::uint32_t version = 1;
    std::string publicKey;
    std::string nonce;
    std::string confirmation;
};


namespace {

constexpr std::size_t keyBytes = 32;
constexpr std::size_t tagBytes = 16;
constexpr std::size_t counterBytes = 8;
constexpr std::uint64_t replayWindow = 4096;

using Key = std::array<unsigned char, keyBytes>;

std::string hex(const unsigned char *data, std::size_t size) {
    static const char *digits = "0123456789abcdef";
    std::string out;
    out.reserve(size * 2);
    for (std::size_t i = 0; i < size; ++i) {
        out += digits[data[i] >> 4];
        out += digits[data[i] & 15];
    }
    return out;
}

bool unhex(const std::string &text, std::vector<unsigned char> &out, std::size_t expected) {
    if (text.size() != expected * 2)
        return false;
    out.resize(expected);
    auto value = [](char c) -> int {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        return -1;
    };
    for (std::size_t i = 0; i < expected; ++i) {
        const int hi = value(text[2 * i]), lo = value(text[2 * i + 1]);
        if (hi < 0 || lo < 0)
            return false;
        out[i] = static_cast<unsigned char>(hi * 16 + lo);
    }
    return true;
}

struct PkeyFree {
    void operator()(EVP_PKEY *k) const { EVP_PKEY_free(k); }
};
struct PkeyCtxFree {
    void operator()(EVP_PKEY_CTX *c) const { EVP_PKEY_CTX_free(c); }
};
struct CipherFree {
    void operator()(EVP_CIPHER_CTX *c) const { EVP_CIPHER_CTX_free(c); }
};
using Pkey = std::unique_ptr<EVP_PKEY, PkeyFree>;

Pkey generateKey() {
    std::unique_ptr<EVP_PKEY_CTX, PkeyCtxFree> ctx(EVP_PKEY_CTX_new_id(EVP_PKEY_X25519, nullptr));
    EVP_PKEY *key = nullptr;
    if (!ctx || EVP_PKEY_keygen_init(ctx.get()) <= 0 || EVP_PKEY_keygen(ctx.get(), &key) <= 0)
        return nullptr;
    return Pkey(key);
}

std::vector<unsigned char> publicKey(EVP_PKEY *key) {
    std::vector<unsigned char> out(32);
    std::size_t len = out.size();
    if (EVP_PKEY_get_raw_public_key(key, out.data(), &len) <= 0)
        return {};
    out.resize(len);
    return out;
}

std::vector<unsigned char> sharedSecret(EVP_PKEY *mine, const std::vector<unsigned char> &theirs) {
    Pkey peer(EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, nullptr, theirs.data(), theirs.size()));
    std::unique_ptr<EVP_PKEY_CTX, PkeyCtxFree> ctx(EVP_PKEY_CTX_new(mine, nullptr));
    if (!peer || !ctx || EVP_PKEY_derive_init(ctx.get()) <= 0 || EVP_PKEY_derive_set_peer(ctx.get(), peer.get()) <= 0)
        return {};
    std::vector<unsigned char> out(32);
    std::size_t len = out.size();
    if (EVP_PKEY_derive(ctx.get(), out.data(), &len) <= 0)
        return {};
    out.resize(len);
    return out;
}

std::array<unsigned char, 32> sha256(const std::vector<unsigned char> &data) {
    std::array<unsigned char, 32> md{};
    unsigned int len = 0;
    EVP_Digest(data.data(), data.size(), md.data(), &len, EVP_sha256(), nullptr);
    return md;
}

struct Keys {
    Key clientToHost{};
    Key hostToClient{};
    Key confirm{};
    std::array<unsigned char, 32> transcript{};
};

bool deriveKeys(const std::string &token, const std::vector<unsigned char> &secret,
                const std::vector<unsigned char> &transcript, Keys &out) {
    std::vector<unsigned char> saltInput{'c', 'y', 'e', 'i', 'p', '-', 'e', '2', 'e', '-', 'v', '1'};
    saltInput.insert(saltInput.end(), token.begin(), token.end());
    const auto salt = sha256(saltInput);
    out.transcript = sha256(transcript);
    std::unique_ptr<EVP_PKEY_CTX, PkeyCtxFree> ctx(EVP_PKEY_CTX_new_id(EVP_PKEY_HKDF, nullptr));
    std::array<unsigned char, keyBytes * 3> material{};
    std::size_t len = material.size();
    if (!ctx || EVP_PKEY_derive_init(ctx.get()) <= 0 || EVP_PKEY_CTX_set_hkdf_md(ctx.get(), EVP_sha256()) <= 0 ||
        EVP_PKEY_CTX_set1_hkdf_salt(ctx.get(), salt.data(), static_cast<int>(salt.size())) <= 0 ||
        EVP_PKEY_CTX_set1_hkdf_key(ctx.get(), secret.data(), static_cast<int>(secret.size())) <= 0 ||
        EVP_PKEY_CTX_add1_hkdf_info(ctx.get(), out.transcript.data(), static_cast<int>(out.transcript.size())) <= 0 ||
        EVP_PKEY_derive(ctx.get(), material.data(), &len) <= 0)
        return false;
    std::copy_n(material.begin(), keyBytes, out.clientToHost.begin());
    std::copy_n(material.begin() + keyBytes, keyBytes, out.hostToClient.begin());
    std::copy_n(material.begin() + 2 * keyBytes, keyBytes, out.confirm.begin());
    return true;
}

std::string confirmation(const Keys &keys) {
    std::vector<unsigned char> data{'h', 'o', 's', 't'};
    data.insert(data.end(), keys.transcript.begin(), keys.transcript.end());
    unsigned char mac[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    HMAC(EVP_sha256(), keys.confirm.data(), static_cast<int>(keys.confirm.size()), data.data(), data.size(), mac, &len);
    return hex(mac, len);
}

// A connection whose messages are sealed with AES-256-GCM.
class SealedConnection final : public Connection, public std::enable_shared_from_this<SealedConnection> {
public:
    // peerUnproven: the other side has not yet shown that it knows the token (host side,
    // until the first message opens).
    SealedConnection(std::shared_ptr<Connection> inner, const Key &sendKey, const Key &recvKey, bool peerUnproven)
        : inner_(std::move(inner)), sendKey_(sendKey), recvKey_(recvKey), sendCtx_(EVP_CIPHER_CTX_new()),
          recvCtx_(EVP_CIPHER_CTX_new()), peerUnproven_(peerUnproven) {}

    void start(MessageHandler onMessage, CloseHandler onClose) override {
        std::weak_ptr<SealedConnection> weak = shared_from_this();
        inner_->start(
            [weak, onMessage = std::move(onMessage)](Bytes &&sealed) {
                auto self = weak.lock();
                if (!self)
                    return;
                Bytes plain;
                if (!self->open(sealed, plain)) {
                    self->inner_->close("end-to-end decryption failed: the client does not have the access token");
                    return;
                }
                self->peerUnproven_ = false;
                onMessage(std::move(plain));
            },
            [weak, onClose = std::move(onClose)](const Error &e) {
                if (!onClose)
                    return;
                auto self = weak.lock();
                if (self && self->peerUnproven_)
                    // A client with the wrong token detects it first and leaves without a word.
                    onClose(Error{ErrorCode::unauthenticated,
                                  "the client left the end-to-end handshake (wrong access token?): " + e.message});
                else
                    onClose(e);
            });
    }

    void send(Bytes message, Priority priority, std::function<void()> onWritten) override {
        Bytes sealed;
        {
            std::lock_guard lock(sendMutex_);
            if (!seal(message, sealed))
                return;
        }
        inner_->send(std::move(sealed), priority, std::move(onWritten));
    }

    void close(const std::string &reason) override { inner_->close(reason); }
    bool isOpen() const override { return inner_->isOpen(); }
    std::string remoteAddress() const override { return inner_->remoteAddress(); }
    bool secure() const override { return true; }
    std::string peerFingerprint() const override { return inner_->peerFingerprint(); }

private:
    static void nonceFor(std::uint64_t counter, unsigned char *nonce) {
        std::fill_n(nonce, 4, 0);
        for (int i = 0; i < 8; ++i)
            nonce[4 + i] = static_cast<unsigned char>(counter >> (56 - 8 * i));
    }

    bool seal(const Bytes &plain, Bytes &out) {
        const std::uint64_t counter = ++sendCounter_;
        unsigned char nonce[12];
        nonceFor(counter, nonce);
        out.resize(counterBytes + plain.size() + tagBytes);
        std::copy_n(nonce + 4, counterBytes, reinterpret_cast<unsigned char *>(out.data()));
        auto *ctx = sendCtx_.get();
        int len = 0;
        if (EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1 ||
            EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 12, nullptr) != 1 ||
            EVP_EncryptInit_ex(ctx, nullptr, nullptr, sendKey_.data(), nonce) != 1 ||
            EVP_EncryptUpdate(ctx, nullptr, &len, nonce + 4, counterBytes) != 1)
            return false;
        auto *dst = reinterpret_cast<unsigned char *>(out.data()) + counterBytes;
        if (!plain.empty() && EVP_EncryptUpdate(ctx, dst, &len, reinterpret_cast<const unsigned char *>(plain.data()),
                                                static_cast<int>(plain.size())) != 1)
            return false;
        if (EVP_EncryptFinal_ex(ctx, dst + plain.size(), &len) != 1 ||
            EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, tagBytes, dst + plain.size()) != 1)
            return false;
        return true;
    }

    bool open(const Bytes &sealed, Bytes &plain) {
        if (sealed.size() < counterBytes + tagBytes)
            return false;
        const auto *in = reinterpret_cast<const unsigned char *>(sealed.data());
        std::uint64_t counter = 0;
        for (std::size_t i = 0; i < counterBytes; ++i)
            counter = (counter << 8) | in[i];
        if (counter == 0 || !freshCounter(counter, false))
            return false;
        unsigned char nonce[12];
        nonceFor(counter, nonce);
        const std::size_t size = sealed.size() - counterBytes - tagBytes;
        plain.resize(size);
        auto *ctx = recvCtx_.get();
        int len = 0;
        unsigned char tag[tagBytes];
        std::copy_n(in + counterBytes + size, tagBytes, tag);
        if (EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1 ||
            EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 12, nullptr) != 1 ||
            EVP_DecryptInit_ex(ctx, nullptr, nullptr, recvKey_.data(), nonce) != 1 ||
            EVP_DecryptUpdate(ctx, nullptr, &len, in, counterBytes) != 1)
            return false;
        if (size && EVP_DecryptUpdate(ctx, reinterpret_cast<unsigned char *>(plain.data()), &len, in + counterBytes,
                                      static_cast<int>(size)) != 1)
            return false;
        if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, tagBytes, tag) != 1)
            return false;
        unsigned char final[16];
        if (EVP_DecryptFinal_ex(ctx, final, &len) <= 0)
            return false;
        freshCounter(counter, true);
        return true;
    }

    // Messages may be reordered by send priorities, never replayed.
    bool freshCounter(std::uint64_t counter, bool record) {
        if (counter > highest_) {
            if (record) {
                const std::uint64_t shift = counter - highest_;
                seen_ = shift >= replayWindow ? std::bitset<replayWindow>() : seen_ << shift;
                seen_.set(0);
                highest_ = counter;
            }
            return true;
        }
        const std::uint64_t age = highest_ - counter;
        if (age >= replayWindow || seen_.test(age))
            return false;
        if (record)
            seen_.set(age);
        return true;
    }

    std::shared_ptr<Connection> inner_;
    Key sendKey_, recvKey_;
    std::unique_ptr<EVP_CIPHER_CTX, CipherFree> sendCtx_, recvCtx_;
    std::mutex sendMutex_;
    std::uint64_t sendCounter_ = 0;
    std::uint64_t highest_ = 0;
    std::bitset<replayWindow> seen_;
    std::atomic<bool> peerUnproven_;
};

struct Handshake {
    std::shared_ptr<Connection> conn;
    ConnectHandler done;
    std::shared_ptr<void> timer;
    std::mutex mutex;
    bool finished = false;
    void finish(Result<std::shared_ptr<Connection>> r) {
        ConnectHandler cb;
        {
            std::lock_guard lock(mutex);
            if (finished)
                return;
            finished = true;
            cb = std::move(done);
            timer.reset();
        }
        if (!r)
            conn->close(r.error().message);
        cb(std::move(r));
    }
};

std::vector<unsigned char> randomBytes(std::size_t n) {
    std::vector<unsigned char> out(n);
    RAND_bytes(out.data(), static_cast<int>(n));
    return out;
}

} // namespace

void secureClient(IoThread &io, std::shared_ptr<Connection> inner, const std::string &token, ConnectHandler done,
                  std::chrono::milliseconds timeout) {
    auto hs = std::make_shared<Handshake>();
    hs->conn = inner;
    hs->done = std::move(done);
    auto key = std::shared_ptr<EVP_PKEY>(generateKey().release(), EVP_PKEY_free);
    if (!key) {
        hs->finish(Error{ErrorCode::internal, "cannot create an X25519 key"});
        return;
    }
    const auto myPublic = publicKey(key.get());
    const auto myNonce = randomBytes(32);
    inner->start(
        [hs, key, myPublic, myNonce, token](Bytes &&message) {
            auto frame = decodeFrame(message);
            if (!frame || frame->type != MessageType::secureAccept) {
                hs->finish(Error{ErrorCode::unauthenticated, "the host did not answer the end-to-end handshake "
                                                             "(is end-to-end encryption enabled on both sides?)"});
                return;
            }
            auto meta = readMeta<SecureAcceptMeta>(*frame);
            std::vector<unsigned char> theirPublic, theirNonce;
            if (!meta || meta->version != 1 || !unhex(meta->publicKey, theirPublic, 32) ||
                !unhex(meta->nonce, theirNonce, 32)) {
                hs->finish(Error{ErrorCode::invalidArgument, "invalid end-to-end handshake from the host"});
                return;
            }
            std::vector<unsigned char> transcript;
            for (const std::vector<unsigned char> *part : {&myPublic, &myNonce, static_cast<const std::vector<unsigned char> *>(&theirPublic), static_cast<const std::vector<unsigned char> *>(&theirNonce)})
                transcript.insert(transcript.end(), part->begin(), part->end());
            Keys keys;
            const auto secret = sharedSecret(key.get(), theirPublic);
            if (secret.empty() || !deriveKeys(token, secret, transcript, keys)) {
                hs->finish(Error{ErrorCode::internal, "end-to-end key derivation failed"});
                return;
            }
            if (!constantTimeEquals(confirmation(keys), meta->confirmation)) {
                hs->finish(Error{ErrorCode::unauthenticated,
                                 "end-to-end key confirmation failed: wrong token, or the relay tampered with the "
                                 "connection"});
                return;
            }
            hs->finish(std::shared_ptr<Connection>(
                std::make_shared<SealedConnection>(hs->conn, keys.clientToHost, keys.hostToClient, false)));
        },
        [hs](const Error &e) {
            hs->finish(Error{ErrorCode::unavailable, "connection closed during the end-to-end handshake: " + e.message});
        });
    inner->sendFrame(makeFrame(MessageType::secureInit, 0,
                               SecureInitMeta{1, hex(myPublic.data(), myPublic.size()), hex(myNonce.data(), myNonce.size())}),
                     Priority::control);
    auto timer = io.schedule(timeout, [hs] { hs->finish(Error{ErrorCode::timeout, "end-to-end handshake timeout"}); });
    std::lock_guard lock(hs->mutex);
    if (!hs->finished)
        hs->timer = std::move(timer);
}

void secureServer(IoThread &io, std::shared_ptr<Connection> inner, const std::string &token, ConnectHandler done,
                  std::chrono::milliseconds timeout) {
    auto hs = std::make_shared<Handshake>();
    hs->conn = inner;
    hs->done = std::move(done);
    inner->start(
        [hs, token](Bytes &&message) {
            auto frame = decodeFrame(message);
            if (!frame || frame->type != MessageType::secureInit) {
                hs->finish(Error{ErrorCode::unauthenticated,
                                 "the client did not start the end-to-end handshake (enabled on one side only?)"});
                return;
            }
            auto meta = readMeta<SecureInitMeta>(*frame);
            std::vector<unsigned char> theirPublic, theirNonce;
            if (!meta || meta->version != 1 || !unhex(meta->publicKey, theirPublic, 32) ||
                !unhex(meta->nonce, theirNonce, 32)) {
                hs->finish(Error{ErrorCode::invalidArgument, "invalid end-to-end handshake from the client"});
                return;
            }
            Pkey key = generateKey();
            if (!key) {
                hs->finish(Error{ErrorCode::internal, "cannot create an X25519 key"});
                return;
            }
            const auto myPublic = publicKey(key.get());
            const auto myNonce = randomBytes(32);
            std::vector<unsigned char> transcript;
            for (const std::vector<unsigned char> *part : {static_cast<const std::vector<unsigned char> *>(&theirPublic), static_cast<const std::vector<unsigned char> *>(&theirNonce), static_cast<const std::vector<unsigned char> *>(&myPublic), static_cast<const std::vector<unsigned char> *>(&myNonce)})
                transcript.insert(transcript.end(), part->begin(), part->end());
            Keys keys;
            const auto secret = sharedSecret(key.get(), theirPublic);
            if (secret.empty() || !deriveKeys(token, secret, transcript, keys)) {
                hs->finish(Error{ErrorCode::internal, "end-to-end key derivation failed"});
                return;
            }
            auto sealed = std::make_shared<SealedConnection>(hs->conn, keys.hostToClient, keys.clientToHost, true);
            // The accept goes out in clear, before the sealed connection takes over the handlers.
            hs->conn->sendFrame(makeFrame(MessageType::secureAccept, 0,
                                          SecureAcceptMeta{1, hex(myPublic.data(), myPublic.size()),
                                                           hex(myNonce.data(), myNonce.size()), confirmation(keys)}),
                                Priority::control);
            hs->finish(std::shared_ptr<Connection>(sealed));
        },
        [hs](const Error &e) {
            hs->finish(Error{ErrorCode::unavailable, "connection closed during the end-to-end handshake: " + e.message});
        });
    auto timer = io.schedule(timeout, [hs] { hs->finish(Error{ErrorCode::timeout, "end-to-end handshake timeout"}); });
    std::lock_guard lock(hs->mutex);
    if (!hs->finished)
        hs->timer = std::move(timer);
}

} // namespace cyeip::net
