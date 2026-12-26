#pragma once

namespace ForgeCad::Kernel {

// Un'impostazione per riferimento di contorno, replicata sui suoi tratti.
struct BoundaryProfile {
    int continuity = -1; // eredita dalla faccia, oppure G0/G1
    double influence = 1.;
    int direction = 0; // 0 faccia o automatica, 1..3 asse trasversale X/Y/Z
};
}
