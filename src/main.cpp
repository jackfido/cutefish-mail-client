// Cutefish Mail: cliente de correo nativo para Cutefish.
#include <vector>
#include <string>
#include <cstdio>

#include "app_controller.h"
#include "glyphs.h"
#include "core/i18n.h"
#include "core/log.h"
#include "mail_app.h"
#include "ui/application.h"
#include "ui/theme.h"

using namespace cutefish::ui;

int main(int argc, char** argv)
{
    mailcore::installCrashHandler();
    // Idioma: el guardado en ajustes; por omision, ingles. --lang=es|en lo fuerza solo para esta ejecucion.
    mailcore::i18n::setLanguage(mailcore::i18n::loadSavedLanguage());
    std::vector<std::string> relaunchArguments;
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        if (argument.rfind("--lang=", 0) == 0)
            mailcore::i18n::setLanguage(mailcore::i18n::fromCode(argument.substr(7), mailcore::i18n::language()));
        else
            relaunchArguments.push_back(argument); // al reiniciar se usa el idioma recien guardado
    }
    Application application(argc, argv);
    application.setApplicationId("cutefish-mail");

    for (const std::string& argument : application.arguments()) {
        if (argument == "--dark")
            Theme::setCurrent(Theme::dark());
        else if (argument == "--debug")
            mailcore::setDebug(true); // protocolo y TLS por stderr (sin contrasenas)
    }

    mail::registerGlyphs(); // iconos propios de la interfaz

    mail::AppController controller(application.loop());
    std::string error;
    if (!controller.init(error)) {
        std::fprintf(stderr, "cutefish-mail: %s\n", error.c_str());
        return 1;
    }

    mail::MailApp mailApp(application, controller);
    mailApp.setLaunchArguments(relaunchArguments);
    mailApp.show();
    return application.run();
}
