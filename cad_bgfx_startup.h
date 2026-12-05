#ifndef FORGECAD_BGFX_STARTUP_H
#define FORGECAD_BGFX_STARTUP_H

#include <QByteArray>
#include <QStringList>
#include <optional>

namespace ForgeCad::Gui {

// Se l'avvio è quello della sonda, restituisce il codice di uscita.
std::optional<int> configureBgfxStartup(const QStringList &arguments);
QByteArray effectiveRendererRequest();
bool automaticVulkanUsesNvidia();

}
#endif
