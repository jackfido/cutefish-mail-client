// Cutefish Mail: cliente de correo nativo para Cutefish.
#include <string>
#include <cstdio>

#include "app_controller.h"
#include "core/log.h"
#include "mail_app.h"
#include "ui/application.h"
#include "ui/theme.h"

using namespace cutefish::ui;

int main(int argc, char** argv)
{
    mailcore::installCrashHandler();
    Application application(argc, argv);
    application.setApplicationId("cutefish-mail");

    for (const std::string& argument : application.arguments()) {
        if (argument == "--dark")
            Theme::setCurrent(Theme::dark());
        else if (argument == "--debug")
            mailcore::setDebug(true); // protocolo y TLS por stderr (sin contrasenas)
    }

    mail::AppController controller(application.loop());
    std::string error;
    if (!controller.init(error)) {
        std::fprintf(stderr, "cutefish-mail: %s\n", error.c_str());
        return 1;
    }

    mail::MailApp mailApp(application, controller);
    mailApp.show();
    return application.run();
}
