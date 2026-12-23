#pragma once

#include "fk_sew.h"

namespace ForgeCad::Kernel::detail {

// Spessore lungo la normale. Per orientare il guscio unico si può
// utilizzare una coppia di facce piane alla distanza richiesta.
SewResult sewThickening(const std::vector<const Body *> &layers, double tolerance, double thickness, BodyHistory *history);

// Solo per una cavita' chiusa con un guscio. Il volume e' riusabile
// se positivo e riferito esattamente al corpo restituito, senza ritagli.
SewResult sewCavity(const Body &sheet, double tolerance, BodyHistory &history, double &volume);
double cavityOrientation(const Body &body, ShellId shell, double tolerance, double &volume);

}
