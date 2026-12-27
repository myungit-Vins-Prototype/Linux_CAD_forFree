#ifndef FORGECAD_FK_SHELL_DRAFT_H
#define FORGECAD_FK_SHELL_DRAFT_H

#include "fk_shell.h"
#include <optional>

namespace ForgeCad::Kernel::detail {
// Recupero di rifilo o tangenza nell'offset cucito. Richiede un prisma
// convesso sformato con due basi piane e raccordi tangenti verificabili.
std::optional<Body> draftedShell(const Body &solid, const std::vector<FaceId> &removed, double thickness, BodyHistory *history);
}

#endif
