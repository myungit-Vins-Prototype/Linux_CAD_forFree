#ifndef FORGECAD_FK_SHELL_DRAFT_H
#define FORGECAD_FK_SHELL_DRAFT_H

#include "fk_offset.h"
#include "fk_shell.h"
#include <optional>

namespace ForgeCad::Kernel::detail {
// Mantiene le parallele procedurali certificate sui supporti liberi.
OffsetResult offsetShellFaces(const Body &body,const std::vector<FaceOffset> &faces,double tolerance);
// Il prisma ausiliario di Svuota sceglie la legge di canale sul
// profilo esterno. Per lo sformo diretto la profondità è zero.
Body draftParallel(const Body &input, const std::vector<FaceId> &faces,
                   const Vec3 &origin, const Vec3 &direction, double angle, BodyHistory *history, double depth);

// Rifilo delle sezioni assiali e degli arresti conici. La lamina
// restituita deve superare la normale cucitura e i controlli di Sformo.
std::optional<OffsetResult> retryDraftTrims(const Body &input, std::vector<FaceOffset> specs);

// Recupero di rifilo o tangenza nell'offset cucito. Richiede un prisma
// convesso sformato con due basi piane e raccordi tangenti verificabili.
std::optional<Body> draftedShell(const Body &solid, const std::vector<FaceId> &removed, double thickness, BodyHistory *history);
}

#endif
