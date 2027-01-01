#pragma once
#include "fk_section_peak.h"
#include <QString>

namespace ForgeCad {
// Arrotondare anche il testo verso l'esterno. Il confronto usa sempre
// gli intervalli originali del kernel, senza il margine di stampa.
inline QString sectionPeakText(const Kernel::PeakBounds &peak) {
    if (!peak.complete) return QStringLiteral("massimo indeterminato");
    return QStringLiteral("[%1, %2] mm⁻¹")
        .arg(peak.lower*(1.-1.e-8),0,'g',9)
        .arg(peak.upper*(1.+1.e-8),0,'g',9);
}
inline QString sectionInflectionsText(const Kernel::SectionInflections &profile) {
    return profile.complete ? QString::number(profile.roots.size()) : QStringLiteral("indeterminati");
}
} // namespace ForgeCad
