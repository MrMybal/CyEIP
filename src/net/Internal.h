#pragma once

// Implementation details of CyEIP::Net shared by the transport and TLS sources.

#include <cyeip/Net.h>

#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>

#include <memory>

namespace cyeip::net::detail {

namespace asio = boost::asio;
namespace ssl = boost::asio::ssl;

asio::io_context &context(IoThread &io);

// Client TLS context: system roots + optional CA file, or fingerprint pinning, or no verification.
Result<std::shared_ptr<ssl::context>> makeClientContext(const ClientTls &tls);
// Server TLS context from PEM files or a self-signed certificate.
Result<std::shared_ptr<ssl::context>> makeServerContext(const ServerTls &tls, std::string *fingerprintOut);

// "sha256:AB:CD:..." of the certificate presented on this connection, empty if none.
std::string fingerprintOf(SSL *ssl);

Error toError(const boost::system::error_code &ec, std::string_view what);

} // namespace cyeip::net::detail
