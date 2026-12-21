// Acceso a la traduccion desde la interfaz. Se declara en el namespace mail para que
// prevalezca sobre el tr() de gettext del toolkit (cutefish::ui::tr).
#pragma once

#include "core/i18n.h"

namespace mail {
using ::mailcore::tr;
} // namespace mail
