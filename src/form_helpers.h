// Pequenos ayudantes para armar formularios con el toolkit.
#pragma once

#include <cctype>
#include <string>

#include "ui/label.h"
#include "ui/layout.h"
#include "ui/text_field.h"
#include "ui/theme.h"

namespace mail {

using namespace cutefish::ui;

inline std::string trimmed(const std::string& text)
{
    size_t b = 0, e = text.size();
    while (b < e && std::isspace(static_cast<unsigned char>(text[b])))
        ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(text[e - 1])))
        --e;
    return text.substr(b, e - b);
}

inline std::string lowered(std::string text)
{
    for (char& c : text)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

inline Row* addFormRow(Column* form, const std::string& label, double labelWidth = 120)
{
    auto* row = form->addChild<Row>();
    row->setSpacing(8);
    row->setLayoutHints({.fillWidth = true});
    auto* text = row->addChild<Label>(label);
    text->setColor(Theme::current().disabledText);
    text->setVerticallyCentered(true);
    text->setLayoutHints({.preferredWidth = labelWidth});
    return row;
}

inline TextField* addTextField(Column* form, const std::string& label, double labelWidth = 120,
                               bool password = false)
{
    Row* row = addFormRow(form, label, labelWidth);
    auto* field = row->addChild<TextField>();
    field->setLayoutHints({.fillWidth = true});
    if (password)
        field->setEchoMode(TextField::EchoMode::Password);
    return field;
}

inline std::string contentTypeFor(const std::string& filename)
{
    const size_t dot = filename.find_last_of('.');
    std::string ext = dot == std::string::npos ? std::string() : filename.substr(dot + 1);
    for (char& c : ext)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    if (ext == "pdf") return "application/pdf";
    if (ext == "png") return "image/png";
    if (ext == "jpg" || ext == "jpeg") return "image/jpeg";
    if (ext == "gif") return "image/gif";
    if (ext == "txt" || ext == "md") return "text/plain";
    if (ext == "html" || ext == "htm") return "text/html";
    if (ext == "zip") return "application/zip";
    if (ext == "csv") return "text/csv";
    if (ext == "docx") return "application/vnd.openxmlformats-officedocument.wordprocessingml.document";
    if (ext == "xlsx") return "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet";
    if (ext == "odt") return "application/vnd.oasis.opendocument.text";
    return "application/octet-stream";
}

} // namespace mail
