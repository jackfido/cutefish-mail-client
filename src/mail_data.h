// Modelo de datos. Por ahora son datos de prueba; luego se reemplaza por
// la caché SQLite alimentada por IMAP.
#pragma once

#include <string>
#include <vector>

namespace mail {

struct Message
{
    std::string from;
    std::string subject;
    std::string preview;
    std::string date;
    std::string body;
    bool unread = false;
};

struct Mailbox
{
    std::string name;
    std::vector<Message> messages;
};

inline std::vector<Mailbox> sampleMailboxes()
{
    std::vector<Mailbox> boxes;

    Mailbox inbox{"Entrada", {}};
    inbox.messages = {
        {"Reion Wong", "Bienvenido a Cutefish",
         "Gracias por probar el escritorio...", "10:42",
         "Hola,\n\nGracias por probar Cutefish Mail.\n\nEste es un mensaje de prueba "
         "para ver como se ve el lector.\n\nSaludos.",
         true},
        {"Soporte", "Tu factura de diciembre",
         "Adjuntamos el detalle de tu consumo...", "Ayer",
         "Estimado cliente:\n\nAdjuntamos el detalle de tu consumo del mes.\n\nGracias.",
         true},
        {"Ana Garcia", "Re: Reunion del jueves",
         "Perfecto, nos vemos a las 10.", "Mar",
         "Perfecto, nos vemos a las 10.\n\nAna", false},
        {"GitHub", "[cutefish-toolkit] nuevo issue",
         "Se abrio un issue en tu repositorio...", "Lun",
         "Se abrio un issue en tu repositorio.", false},
    };
    for (int i = 0; i < 40; ++i) {
        inbox.messages.push_back({"Boletin " + std::to_string(i + 1),
                                  "Novedades de la semana " + std::to_string(i + 1),
                                  "Mensaje de relleno para probar el desplazamiento.",
                                  "Dic", "Mensaje de relleno.", false});
    }
    boxes.push_back(std::move(inbox));

    boxes.push_back({"Destacados", {}});
    boxes.push_back({"Borradores", {}});
    boxes.push_back({"Enviados",
                     {{"Yo", "Reunion del jueves", "Nos vemos a las 10?", "Mar",
                       "Nos vemos a las 10?", false}}});
    boxes.push_back({"Spam", {}});
    boxes.push_back({"Papelera", {}});
    return boxes;
}

} // namespace mail
