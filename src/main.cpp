// Cutefish Mail: ventana de tres paneles (buzones, mensajes, lector).
#include <memory>
#include <vector>

#include "mail_data.h"
#include "message_list.h"
#include "reader.h"
#include "sidebar.h"
#include "ui/application.h"
#include "ui/keys.h"
#include "ui/label.h"
#include "ui/layout.h"
#include "ui/sidebar_divider.h"
#include "ui/theme.h"
#include "ui/window.h"
#include "ui/window_header.h"

using namespace cutefish::ui;

namespace {

constexpr double kSidebarMin = 140;
constexpr double kSidebarMax = 280;
constexpr double kSidebarDefault = 190;

class MailView : public Column
{
public:
    MailView()
        : m_mailboxes(mail::sampleMailboxes())
    {
        auto* header = addChild<WindowHeader>();
        header->setLayoutHints({.fillWidth = true});
        auto* title = header->setContent<Label>("Correo");
        title->setWeight(600);
        title->setTextAlignment(Label::TextAlignment::Center);
        title->setVerticallyCentered(true);

        auto* body = addChild<Row>();
        body->setLayoutHints({.fillWidth = true, .fillHeight = true});

        m_sidebar = body->addChild<mail::Sidebar>();
        m_sidebar->setLayoutHints(
            {.fillHeight = true, .preferredWidth = kSidebarDefault});

        auto* divider = body->addChild<SidebarDivider>(kSidebarMin, kSidebarMax, kSidebarDefault);
        divider->setLayoutHints({.fillHeight = true, .preferredWidth = SidebarDivider::kWidth});
        divider->onResized = [this](double width) {
            m_sidebar->setLayoutHints({.fillHeight = true, .preferredWidth = width});
        };

        m_list = body->addChild<mail::MessageListPanel>();
        m_list->setLayoutHints({.fillHeight = true, .preferredWidth = 340});

        m_reader = body->addChild<mail::Reader>();
        m_reader->setLayoutHints({.fillWidth = true, .fillHeight = true});

        m_list->onMessageSelected = [this](const mail::Message* message) {
            m_reader->show(message);
        };

        std::vector<std::string> names;
        for (const auto& box : m_mailboxes)
            names.push_back(box.name);
        m_sidebar->onMailboxSelected = [this](size_t index) {
            m_list->setMessages(&m_mailboxes[index].messages);
        };
        m_sidebar->setMailboxes(names);
    }

private:
    std::vector<mail::Mailbox> m_mailboxes;
    mail::Sidebar* m_sidebar;
    mail::MessageListPanel* m_list;
    mail::Reader* m_reader;
};

} // namespace

int main(int argc, char** argv)
{
    Application application(argc, argv);
    application.setApplicationId("cutefish-mail");

    for (const std::string& argument : application.arguments()) {
        if (argument == "--dark")
            Theme::setCurrent(Theme::dark());
    }

    Window window;
    window.setTitle("Correo");
    window.setMinimumSize({760, 460});
    window.resize({1100, 700});
    window.addShortcut(ControlModifier, key::letter('q'), [&application] { application.quit(); });
    window.setContentView(std::make_unique<MailView>());
    window.show();

    return application.run();
}
