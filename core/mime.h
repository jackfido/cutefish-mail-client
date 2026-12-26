// Parseo y construccion de mensajes RFC 5322 / MIME.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mailcore {

struct Address
{
    std::string name;
    std::string email;
    std::string display() const { return name.empty() ? email : name; }
    std::string formatted() const; // "Nombre <correo>" (sin codificar)
};

struct Attachment
{
    std::string filename;
    std::string contentType;
    std::string data; // contenido ya decodificado
    std::string contentId; // Content-ID sin <>, para imagenes incrustadas (cid:)
};

struct ParsedMessage
{
    std::vector<Address> from, to, cc, replyTo;
    std::string subject;
    int64_t date = 0; // epoch UTC, 0 si no hay
    std::string messageId, inReplyTo, references;
    std::string text; // text/plain (o HTML convertido a texto)
    std::string html; // text/html original, si existe
    std::vector<Attachment> attachments;
};

// Texto que viene de la red: puede traer bytes invalidos, controles o tamanos absurdos.
// Los widgets de texto de la interfaz solo deben recibir UTF-8 valido y acotado.
std::string sanitizeUtf8(std::string_view text);                 // bytes invalidos -> U+FFFD, controles -> espacio
std::string clampUtf8(std::string text, size_t maxBytes);       // recorta en limite de caracter y agrega "..."
bool isValidUtf8(std::string_view text);

// --- utilidades -----------------------------------------------------------
std::string decodeHeader(std::string_view value); // RFC 2047 -> UTF-8
std::string encodeHeader(std::string_view value); // UTF-8 -> =?UTF-8?B?...?=
std::vector<Address> parseAddressList(std::string_view value);
int64_t parseDate(std::string_view value);
std::string base64Encode(std::string_view data, bool wrapLines);
std::string base64Decode(std::string_view data);
std::string htmlToText(std::string_view html);

// Vista previa de una linea para la lista de mensajes (como las dos lineas grises de Mail de macOS).
std::string previewFromText(std::string_view text, size_t maxBytes = 240);
// `partialRawMessage`: cabeceras (con Content-Type) + el comienzo del cuerpo; sirve un mensaje truncado.
std::string makePreview(std::string_view partialRawMessage);

// Cabeceras (sin cuerpo) -> ParsedMessage parcial. Sirve para listas.
ParsedMessage parseHeaders(std::string_view rawHeaders);
// Mensaje completo.
ParsedMessage parseMessage(std::string_view raw);

// --- construccion ---------------------------------------------------------
struct OutgoingMessage
{
    Address from;
    std::vector<Address> to, cc, bcc;
    std::string subject;
    std::string body; // texto plano UTF-8
    std::string inReplyTo, references;
    std::vector<Attachment> attachments;
};

std::string generateMessageId(const std::string& domain);
// Devuelve el mensaje RFC 5322 listo para SMTP/APPEND (con CRLF).
std::string buildMessage(const OutgoingMessage& message, const std::string& messageId);

} // namespace mailcore
