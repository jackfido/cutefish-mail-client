// Cliente IMAP4rev1 sincronico (se usa desde un hilo de trabajo).
#pragma once

#include <utility>
#include <cstdint>
#include <string>
#include <vector>

#include "net.h"

namespace mailcore {

enum MessageFlag : int {
    FlagSeen = 1,
    FlagFlagged = 2,
    FlagAnswered = 4,
    FlagDeleted = 8,
    FlagDraft = 16,
};

enum class FolderRole { None, Inbox, Sent, Drafts, Trash, Junk, Archive };

struct ImapFolder
{
    std::string path; // nombre en UTF-8 tal como se usa en comandos (tras decodificar)
    std::string delimiter;
    FolderRole role = FolderRole::None;
    bool selectable = true;
};

struct ImapHeaderInfo
{
    uint32_t uid = 0;
    int flags = 0;
    uint32_t size = 0;
    int64_t internalDate = 0;
    std::string rawHeaders;
    std::string partialText; // primeros bytes del cuerpo, para la vista previa
};

struct SelectInfo
{
    uint32_t uidValidity = 0;
    uint32_t uidNext = 0;
    uint32_t exists = 0;
};

struct ImapOptions
{
    std::string host;
    uint16_t port = 993;
    Security security = Security::Tls;
    bool acceptInvalidCertificate = false;
    bool allowPlaintextLogin = false; // solo para pruebas locales
};

class ImapClient
{
public:
    bool connect(const ImapOptions& options, std::string& error);
    bool login(const std::string& user, const std::string& password, std::string& error);
    void logout();
    bool isConnected() const { return m_socket.isOpen(); }

    bool listFolders(std::vector<ImapFolder>& out, std::string& error);
    bool select(const std::string& folder, SelectInfo& info, std::string& error);

    // Encabezados de los UIDs [from, to] (to = 0 significa "*").
    bool fetchHeaders(uint32_t fromUid, uint32_t toUid, std::vector<ImapHeaderInfo>& out, std::string& error);
    bool fetchHeaderSet(const std::string& uidSet, std::vector<ImapHeaderInfo>& out, std::string& error);
    
    // Cabeceras de los ultimos `count` mensajes de la carpeta seleccionada.
    bool fetchLatestHeaders(uint32_t count, uint32_t exists, std::vector<ImapHeaderInfo>& out, std::string& error);
    // Flags actuales de un rango de UIDs.
    bool fetchFlags(uint32_t fromUid, uint32_t toUid, std::vector<std::pair<uint32_t, int>>& out, std::string& error);
    bool fetchRaw(uint32_t uid, std::string& raw, std::string& error);

    bool setFlag(uint32_t uid, MessageFlag flag, bool on, std::string& error);
    bool moveMessage(uint32_t uid, const std::string& destination, std::string& error);
    bool deleteMessage(uint32_t uid, std::string& error); // \Deleted + EXPUNGE
    bool append(const std::string& folder, const std::string& rawMessage, int flags, std::string& error);

private:
    struct Untagged
    {
        std::string line;                  // los literales aparecen como \x01
        std::vector<std::string> literals;
    };
    struct Response
    {
        bool ok = false;
        std::string status; // texto del OK/NO/BAD final
        std::vector<Untagged> untagged;
    };

    bool command(const std::string& text, Response& response, std::string& error);
    bool readResponse(const std::string& tag, Response& response, std::string& error);
    bool hasCapability(const std::string& name) const;
    void parseCapability(const std::string& line);
    static std::string quote(const std::string& text);
    static void parseFetchHeaders(const Untagged& u, ImapHeaderInfo& info);

    TlsSocket m_socket;
    std::string m_host;
    int m_tagCounter = 0;
    std::vector<std::string> m_capabilities;
};

std::string utf7Decode(const std::string& in); // IMAP modified UTF-7 -> UTF-8
std::string utf7Encode(const std::string& in); // UTF-8 -> modified UTF-7

} // namespace mailcore
