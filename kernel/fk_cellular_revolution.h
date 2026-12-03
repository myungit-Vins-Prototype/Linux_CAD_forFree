#ifndef FORGECAD_FK_CELLULAR_REVOLUTION_H
#define FORGECAD_FK_CELLULAR_REVOLUTION_H

#include "fk_topology.h"

#include <stdexcept>
#include <vector>

namespace ForgeCad::Kernel {

struct RevolvedCellularParameters {
    double pitch = 13.0;
    double wall = 1.15;
    double depth = 3.10;
    double pore = 1.05;
    int levels = 3;
    double seamDiameter = 0.;
};

class RevolvedCellularAssemblyError : public std::domain_error {
public:
    using std::domain_error::domain_error;
};

struct RevolvedCellularBendingEstimate {
    double secondMoment;     // I, mm^4
    double sectionModulus;   // W, mm^3
    double solidFraction;    // I rispetto alla sezione piena
    std::vector<Vec2> meridianProfile; // Campioni (raggio, quota assiale) per il disegno
};

// Sezione nominale a mezza altezza: pareti concentriche e lisce.
RevolvedCellularBendingEstimate estimateRevolvedCellularBending(
    const Body &source, const RevolvedCellularParameters &parameters);

void validateRevolvedCellularParameters(const RevolvedCellularParameters &parameters);
RevolvedCellularParameters suggestRevolvedCellular(const Body &source);

// Ricava asse e meridiano dai supporti analitici o spline e dai rifili
// circolari di un corpo a giro intero. Le calotte toroidali tra due anelli
// e i meridiani spline devono consentire livelli omotetici separati.
Body revolvedCellularSolid(const Body &source, const RevolvedCellularParameters &parameters);

} // namespace ForgeCad::Kernel
#endif
