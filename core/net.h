// Socket TCP con TLS (OpenSSL): TLS directo o STARTTLS, verificacion de
// certificado y de hostname.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

typedef struct ssl_ctx_st SSL_CTX;
typedef struct ssl_st SSL;

namespace mailcore {

enum class Security
{
    None,     // sin cifrar (solo para pruebas locales)
    StartTls, // puerto 143 / 587
    Tls,      // puerto 993 / 465
};

class TlsSocket
{
public:
    TlsSocket() = default;
    ~TlsSocket();
    TlsSocket(const TlsSocket&) = delete;
    TlsSocket& operator=(const TlsSocket&) = delete;

    // Con Security::Tls hace el handshake de inmediato. Con StartTls queda en
    // claro hasta llamar a startTls().
    bool connect(const std::string& host, uint16_t port, Security security,
                 bool acceptInvalidCertificate, std::string& error);
    bool startTls(std::string& error);

    bool writeAll(std::string_view data);
    bool readLine(std::string& line);              // sin CRLF
    bool readExact(size_t count, std::string& out);
    void close();
    bool isOpen() const { return m_fd >= 0; }
    bool isEncrypted() const { return m_ssl != nullptr; }

private:
    bool handshake(std::string& error);
    long readSome(char* buffer, size_t size);

    int m_fd = -1;
    SSL_CTX* m_ctx = nullptr;
    SSL* m_ssl = nullptr;
    std::string m_host;
    bool m_acceptInvalid = false;
    std::string m_buffer;
};

} // namespace mailcore
