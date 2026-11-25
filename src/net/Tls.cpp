#include "Internal.h"

#include <boost/beast/core/error.hpp>

#include <openssl/bio.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <memory>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincrypt.h>
#else
#include <sys/stat.h>
#endif

namespace cyeip::net {

namespace {

struct BioFree {
    void operator()(BIO *b) const { BIO_free_all(b); }
};
struct X509Free {
    void operator()(X509 *x) const { X509_free(x); }
};
struct PkeyFree {
    void operator()(EVP_PKEY *k) const { EVP_PKEY_free(k); }
};

std::string hexFingerprint(const unsigned char *md, unsigned int len) {
    static const char *digits = "0123456789ABCDEF";
    std::string out = "sha256:";
    for (unsigned i = 0; i < len; ++i) {
        if (i)
            out += ':';
        out += digits[md[i] >> 4];
        out += digits[md[i] & 15];
    }
    return out;
}

std::string fingerprintOfX509(X509 *x) {
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    if (!x || X509_digest(x, EVP_sha256(), md, &len) != 1)
        return {};
    return hexFingerprint(md, len);
}

void restrictPermissions(const std::filesystem::path &path) {
#if !defined(_WIN32)
    ::chmod(path.string().c_str(), S_IRUSR | S_IWUSR);
#else
    (void)path;
#endif
}

} // namespace

std::string normalizeFingerprint(std::string_view text) {
    if (text.size() >= 7 && (text.substr(0, 7) == "sha256:" || text.substr(0, 7) == "SHA256:"))
        text = text.substr(7);
    std::string hex;
    for (char c : text)
        if (std::isxdigit(static_cast<unsigned char>(c)))
            hex += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    std::string out = "sha256:";
    for (std::size_t i = 0; i + 1 < hex.size(); i += 2) {
        if (i)
            out += ':';
        out += hex.substr(i, 2);
    }
    return out;
}

Result<std::string> certificateFingerprint(const std::string &certFile) {
    std::unique_ptr<BIO, BioFree> bio(BIO_new_file(certFile.c_str(), "rb"));
    if (!bio)
        return Error{ErrorCode::notFound, "cannot open certificate " + certFile};
    std::unique_ptr<X509, X509Free> x(PEM_read_bio_X509(bio.get(), nullptr, nullptr, nullptr));
    if (!x)
        return Error{ErrorCode::invalidArgument, "invalid PEM certificate " + certFile};
    return fingerprintOfX509(x.get());
}

namespace {
std::string environment(const char *name) {
#if defined(_MSC_VER)
    char *buffer = nullptr;
    std::size_t size = 0;
    if (_dupenv_s(&buffer, &size, name) != 0 || !buffer)
        return {};
    std::string out(buffer);
    std::free(buffer);
    return out;
#else
    const char *v = std::getenv(name);
    return v ? std::string(v) : std::string();
#endif
}
} // namespace

std::string defaultCertificateDirectory(const std::string &appId) {
    namespace fs = std::filesystem;
    fs::path base;
#if defined(_WIN32)
    base = environment("APPDATA");
#elif defined(__APPLE__)
    if (auto home = environment("HOME"); !home.empty())
        base = fs::path(home) / "Library" / "Application Support";
#else
    base = environment("XDG_CONFIG_HOME");
    if (base.empty())
        if (auto home = environment("HOME"); !home.empty())
            base = fs::path(home) / ".config";
#endif
    if (base.empty()) {
        std::error_code ec;
        base = fs::temp_directory_path(ec);
    }
    std::string safe;
    for (char c : appId)
        safe += (std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == '_') ? c : '_';
    return (base / "cyeip" / safe).string();
}

Result<CertificateFiles> ensureSelfSignedCertificate(const std::string &directory, const std::string &commonName) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(directory, ec);
    CertificateFiles files;
    files.certFile = (fs::path(directory) / "cyeip-cert.pem").string();
    files.keyFile = (fs::path(directory) / "cyeip-key.pem").string();
    if (fs::exists(files.certFile, ec) && fs::exists(files.keyFile, ec)) {
        auto fp = certificateFingerprint(files.certFile);
        if (fp) {
            files.fingerprint = *fp;
            return files;
        }
    }

    std::unique_ptr<EVP_PKEY, PkeyFree> key(EVP_EC_gen("P-256"));
    if (!key)
        return Error{ErrorCode::internal, "cannot generate a TLS key"};
    std::unique_ptr<X509, X509Free> x(X509_new());
    X509_set_version(x.get(), 2);
    unsigned char serial[16];
    RAND_bytes(serial, sizeof(serial));
    serial[0] &= 0x7f;
    BIGNUM *bn = BN_bin2bn(serial, sizeof(serial), nullptr);
    BN_to_ASN1_INTEGER(bn, X509_get_serialNumber(x.get()));
    BN_free(bn);
    X509_gmtime_adj(X509_getm_notBefore(x.get()), -3600);
    X509_gmtime_adj(X509_getm_notAfter(x.get()), 60L * 60 * 24 * 365 * 10);
    X509_set_pubkey(x.get(), key.get());
    X509_NAME *name = X509_get_subject_name(x.get());
    X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char *>(commonName.c_str()),
                               -1, -1, 0);
    X509_set_issuer_name(x.get(), name);
    if (X509_sign(x.get(), key.get(), EVP_sha256()) == 0)
        return Error{ErrorCode::internal, "cannot sign the TLS certificate"};

    {
        std::unique_ptr<BIO, BioFree> out(BIO_new_file(files.keyFile.c_str(), "wb"));
        if (!out || PEM_write_bio_PrivateKey(out.get(), key.get(), nullptr, nullptr, 0, nullptr, nullptr) != 1)
            return Error{ErrorCode::providerError, "cannot write " + files.keyFile};
    }
    restrictPermissions(files.keyFile);
    {
        std::unique_ptr<BIO, BioFree> out(BIO_new_file(files.certFile.c_str(), "wb"));
        if (!out || PEM_write_bio_X509(out.get(), x.get()) != 1)
            return Error{ErrorCode::providerError, "cannot write " + files.certFile};
    }
    files.fingerprint = fingerprintOfX509(x.get());
    return files;
}

std::string randomSecret(std::size_t bytes) {
    std::vector<unsigned char> raw(std::max<std::size_t>(bytes, 16));
    RAND_bytes(raw.data(), static_cast<int>(raw.size()));
    static const char *alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    unsigned buffer = 0;
    int bits = 0;
    for (unsigned char c : raw) {
        buffer = (buffer << 8) | c;
        bits += 8;
        while (bits >= 6) {
            out += alphabet[(buffer >> (bits - 6)) & 63];
            bits -= 6;
        }
    }
    if (bits > 0)
        out += alphabet[(buffer << (6 - bits)) & 63];
    return out;
}

bool constantTimeEquals(std::string_view a, std::string_view b) {
    if (a.size() != b.size())
        return false;
    return CRYPTO_memcmp(a.data(), b.data(), a.size()) == 0;
}

namespace detail {

Error toError(const boost::system::error_code &ec, std::string_view what) {
    std::string message = std::string(what) + ": " + ec.message();
    if (ec == asio::error::operation_aborted)
        return Error{ErrorCode::cancelled, message};
    if (ec == asio::error::timed_out || ec == boost::beast::error::timeout)
        return Error{ErrorCode::timeout, message};
    return Error{ErrorCode::unavailable, message};
}

std::string fingerprintOf(SSL *ssl) {
    if (!ssl)
        return {};
    X509 *peer = SSL_get1_peer_certificate(ssl);
    std::string fp = fingerprintOfX509(peer);
    X509_free(peer);
    return fp;
}

namespace {

void loadSystemRoots(ssl::context &ctx) {
    ctx.set_default_verify_paths();
#if defined(_WIN32)
    HCERTSTORE store = CertOpenSystemStoreW(0, L"ROOT");
    if (!store)
        return;
    X509_STORE *x509store = SSL_CTX_get_cert_store(ctx.native_handle());
    PCCERT_CONTEXT cert = nullptr;
    while ((cert = CertEnumCertificatesInStore(store, cert)) != nullptr) {
        const unsigned char *data = cert->pbCertEncoded;
        X509 *x = d2i_X509(nullptr, &data, static_cast<long>(cert->cbCertEncoded));
        if (x) {
            X509_STORE_add_cert(x509store, x);
            X509_free(x);
        }
    }
    CertCloseStore(store, 0);
#else
    static const char *bundles[] = {"/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt",
                                    "/etc/ssl/cert.pem", "/etc/ssl/ca-bundle.pem",
                                    "/usr/local/etc/openssl@3/cert.pem", "/opt/homebrew/etc/openssl@3/cert.pem"};
    boost::system::error_code ec;
    if (const char *env = std::getenv("SSL_CERT_FILE"))
        ctx.load_verify_file(env, ec);
    for (const char *path : bundles) {
        std::error_code fec;
        if (std::filesystem::exists(path, fec))
            ctx.load_verify_file(path, ec);
    }
#endif
}

} // namespace

Result<std::shared_ptr<ssl::context>> makeClientContext(const ClientTls &tls) {
    try {
        auto ctx = std::make_shared<ssl::context>(ssl::context::tls_client);
        ctx->set_options(ssl::context::default_workarounds | ssl::context::no_sslv2 | ssl::context::no_sslv3 |
                         ssl::context::no_tlsv1 | ssl::context::no_tlsv1_1);
        if (tls.insecureSkipVerify || !tls.fingerprint.empty()) {
            // Pinned certificates are checked after the handshake (fingerprintOf).
            ctx->set_verify_mode(ssl::verify_none);
        } else {
            loadSystemRoots(*ctx);
            if (!tls.caFile.empty()) {
                boost::system::error_code ec;
                ctx->load_verify_file(tls.caFile, ec);
                if (ec)
                    return Error{ErrorCode::invalidArgument, "cannot load CA file " + tls.caFile + ": " + ec.message()};
            }
            ctx->set_verify_mode(ssl::verify_peer);
        }
        return ctx;
    } catch (const std::exception &e) {
        return Error{ErrorCode::internal, std::string("TLS client setup failed: ") + e.what()};
    }
}

Result<std::shared_ptr<ssl::context>> makeServerContext(const ServerTls &tls, std::string *fingerprintOut) {
    std::string certFile = tls.certFile, keyFile = tls.keyFile;
    std::string fingerprint;
    if (certFile.empty()) {
        if (tls.certDirectory.empty())
            return Error{ErrorCode::invalidArgument, "TLS needs a certificate or a certificate directory"};
        auto files = ensureSelfSignedCertificate(tls.certDirectory, tls.commonName);
        if (!files)
            return files.error();
        certFile = files->certFile;
        keyFile = files->keyFile;
        fingerprint = files->fingerprint;
    } else {
        auto fp = certificateFingerprint(certFile);
        if (!fp)
            return fp.error();
        fingerprint = *fp;
    }
    try {
        auto ctx = std::make_shared<ssl::context>(ssl::context::tls_server);
        ctx->set_options(ssl::context::default_workarounds | ssl::context::no_sslv2 | ssl::context::no_sslv3 |
                         ssl::context::no_tlsv1 | ssl::context::no_tlsv1_1 | ssl::context::single_dh_use);
        boost::system::error_code ec;
        ctx->use_certificate_chain_file(certFile, ec);
        if (ec)
            return Error{ErrorCode::invalidArgument, "cannot load certificate " + certFile + ": " + ec.message()};
        ctx->use_private_key_file(keyFile, ssl::context::pem, ec);
        if (ec)
            return Error{ErrorCode::invalidArgument, "cannot load key " + keyFile + ": " + ec.message()};
        if (fingerprintOut)
            *fingerprintOut = fingerprint;
        return ctx;
    } catch (const std::exception &e) {
        return Error{ErrorCode::internal, std::string("TLS server setup failed: ") + e.what()};
    }
}

} // namespace detail
} // namespace cyeip::net
