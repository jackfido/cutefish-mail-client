#include "net.h"

#include <netdb.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

namespace mailcore {

namespace {
constexpr int kTimeoutSeconds = 30;

std::string sslError()
{
    char text[256];
    unsigned long code = ERR_get_error();
    if (code == 0)
        return "error TLS desconocido";
    ERR_error_string_n(code, text, sizeof(text));
    return text;
}
} // namespace

TlsSocket::~TlsSocket() { close(); }

void TlsSocket::close()
{
    if (m_ssl) {
        SSL_shutdown(m_ssl);
        SSL_free(m_ssl);
        m_ssl = nullptr;
    }
    if (m_ctx) {
        SSL_CTX_free(m_ctx);
        m_ctx = nullptr;
    }
    if (m_fd >= 0) {
        ::close(m_fd);
        m_fd = -1;
    }
    m_buffer.clear();
}

bool TlsSocket::connect(const std::string& host, uint16_t port, Security security,
                        bool acceptInvalidCertificate, std::string& error)
{
    close();
    m_host = host;
    m_acceptInvalid = acceptInvalidCertificate;

    addrinfo hints{};
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* results = nullptr;
    const int rc = getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &results);
    if (rc != 0) {
        error = "No se pudo resolver " + host + ": " + gai_strerror(rc);
        return false;
    }
    for (addrinfo* ai = results; ai; ai = ai->ai_next) {
        int fd = ::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        timeval tv{kTimeoutSeconds, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        if (::connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) {
            m_fd = fd;
            break;
        }
        error = std::string("No se pudo conectar: ") + std::strerror(errno);
        ::close(fd);
    }
    freeaddrinfo(results);
    if (m_fd < 0) {
        if (error.empty())
            error = "No se pudo conectar a " + host;
        return false;
    }
    if (security == Security::Tls && !handshake(error)) {
        close();
        return false;
    }
    return true;
}

bool TlsSocket::startTls(std::string& error)
{
    if (m_fd < 0) {
        error = "Sin conexion";
        return false;
    }
    m_buffer.clear();
    if (!handshake(error)) {
        close();
        return false;
    }
    return true;
}

bool TlsSocket::handshake(std::string& error)
{
    m_ctx = SSL_CTX_new(TLS_client_method());
    if (!m_ctx) {
        error = sslError();
        return false;
    }
    SSL_CTX_set_min_proto_version(m_ctx, TLS1_2_VERSION);
    if (m_acceptInvalid) {
        SSL_CTX_set_verify(m_ctx, SSL_VERIFY_NONE, nullptr);
    } else {
        SSL_CTX_set_default_verify_paths(m_ctx);
        SSL_CTX_set_verify(m_ctx, SSL_VERIFY_PEER, nullptr);
    }
    m_ssl = SSL_new(m_ctx);
    if (!m_ssl) {
        error = sslError();
        return false;
    }
    SSL_set_fd(m_ssl, m_fd);
    SSL_set_tlsext_host_name(m_ssl, m_host.c_str());
    if (!m_acceptInvalid)
        SSL_set1_host(m_ssl, m_host.c_str());
    if (SSL_connect(m_ssl) != 1) {
        const long verify = SSL_get_verify_result(m_ssl);
        error = verify != X509_V_OK
                    ? std::string("Certificado no valido: ") + X509_verify_cert_error_string(verify)
                    : "Fallo el handshake TLS: " + sslError();
        return false;
    }
    return true;
}

bool TlsSocket::writeAll(std::string_view data)
{
    size_t sent = 0;
    while (sent < data.size()) {
        long n = m_ssl ? SSL_write(m_ssl, data.data() + sent, int(data.size() - sent))
                       : ::send(m_fd, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
        if (n <= 0)
            return false;
        sent += size_t(n);
    }
    return true;
}

long TlsSocket::readSome(char* buffer, size_t size)
{
    if (m_ssl)
        return SSL_read(m_ssl, buffer, int(size));
    return ::recv(m_fd, buffer, size, 0);
}

bool TlsSocket::readLine(std::string& line)
{
    for (;;) {
        const size_t pos = m_buffer.find('\n');
        if (pos != std::string::npos) {
            line = m_buffer.substr(0, pos);
            m_buffer.erase(0, pos + 1);
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            return true;
        }
        char chunk[16384];
        const long n = readSome(chunk, sizeof(chunk));
        if (n <= 0)
            return false;
        m_buffer.append(chunk, size_t(n));
    }
}

bool TlsSocket::readExact(size_t count, std::string& out)
{
    while (m_buffer.size() < count) {
        char chunk[16384];
        const long n = readSome(chunk, sizeof(chunk));
        if (n <= 0)
            return false;
        m_buffer.append(chunk, size_t(n));
    }
    out = m_buffer.substr(0, count);
    m_buffer.erase(0, count);
    return true;
}

} // namespace mailcore
