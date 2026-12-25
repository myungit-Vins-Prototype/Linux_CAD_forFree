#ifndef FORGECAD_FK_ARRANGEMENT_H
#define FORGECAD_FK_ARRANGEMENT_H

#include <vector>

#include "fk_profile.h"

// Suddivisione del piano generata dai tratti di uno schizzo: le curve si
// dividono dove si incontrano e ogni regione limitata diventa una cella.
// A differenza di buildProfile i tratti possono incrociarsi, toccarsi a T e
// sovrapporsi. Geometria esatta: le celle sono delimitate da porzioni delle
// curve date, senza poligoni ne' campioni.
namespace ForgeCad::Kernel {

struct ProfileArrangement {
    // Frammento di un tratto di ingresso su uno spigolo. `fragment` e' il suo
    // posto lungo il tratto. Piu' usi: tratti sovrapposti.
    struct Use {
        int input = -1;
        int fragment = 0;
        bool reversed = false;  // percorso al contrario rispetto allo spigolo
        Interval range;
    };
    struct Edge {
        ProfileSegment segment;
        int start = -1, end = -1;  // nodi
        std::vector<Use> uses;     // il primo e' quello di `segment`
        int left = -1, right = -1; // celle ai due lati, -1 fuori da tutte
        bool bounds = false;       // falso: ponte o tratto aperto, non delimita nulla
    };
    // Spigolo percorso con la cella a sinistra.
    struct Side {
        int edge = -1;
        bool forward = true;
    };
    struct Cell {
        std::vector<std::vector<Side>> loops;  // il primo e' il contorno esterno, poi i fori
        double area = 0.0;
    };

    std::vector<ProfileSegment> inputs;
    std::vector<Vec2> nodes;
    std::vector<Edge> edges;
    std::vector<std::vector<Side>> around;  // lati uscenti da ogni nodo, in verso antiorario
    std::vector<Cell> cells;
    // Vero se i contorni si incontrano: buildProfile non basta a descriverli.
    bool branching = false;
};

// std::domain_error se un'intersezione non si risolve.
ProfileArrangement arrangeProfile(const std::vector<ProfileSegment> &segments, double tolerance);

// Unione delle celle scelte. I confini in comune spariscono e i frammenti
// consecutivi dello stesso tratto tornano un tratto solo. Celle che si toccano
// in un solo punto restano regioni distinte.
std::vector<ProfileRegion> cellRegions(const ProfileArrangement &arrangement, const std::vector<int> &cells, double tolerance);

// Punto strettamente interno alla cella.
Vec2 cellInteriorPoint(const ProfileArrangement &arrangement, int cell, double tolerance);

// Il punto (non sul contorno) sta nel materiale della regione.
bool regionContains(const ProfileRegion &region, const Vec2 &point);

}

#endif
