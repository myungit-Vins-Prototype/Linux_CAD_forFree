#ifndef FORGECAD_FK_DRAFT_H
#define FORGECAD_FK_DRAFT_H
#include "fk_topology.h"

namespace ForgeCad::Kernel {
class BodyHistory;
// Selezione automatica del comando Tutti i fianchi. Nei prismi curvi
// e nelle rivoluzioni riconosciute esclude le basi anche con tiro obliquo.
std::vector<FaceId> draftSideFaces(const Body &body,const Vec3 &pullDirection);

// Sformo a piano neutro: angolo in radianti rispetto alla direzione di
// estrazione (normale al piano). Positivo: restringe nella direzione data.
// Facce piane su solidi anche concavi con supporti curvi; cilindri/coni
// coassiali all'estrazione. Rifilatura dei supporti mantenendo le adiacenze.
// Ricostruisce le adiacenze nei poliedri convessi e segue i contatti
// tra contorni esterni e fori nei prismi concavi. I piani di appoggio
// possono tagliare una parete estrusa e i fori conici possono unirsi.
// Divide le lamine con piu' tracce neutre in pareti con creste comuni,
// anche quando le tracce entrano o escono da un rifilo laterale.
// Ricostruisce contatti tra fianchi spline e fori, reti di tracce
// rettilinee, paraboloidi con sezione circolare e fasce di rivoluzione
// anche parziali con piu' tracce neutre assiali o oblique. Le componenti
// solide separate occupano regioni distinte nel corpo risultante.
// In assenza di cambiamenti conserva gli ID su poliedri e lamine piane;
// sui solidi misti la genealogia registra gli ID ricostruiti.
// Lamine con bordi curvi, pareti estruse da profili misti e pezze NURBS
// rifilate con sezione neutra trasversale. Propaga lo sformo ai fianchi
// tangenti del profilo e approssima le superfici curve con fit adattivo.
// Rifiuta facce parallele al piano neutro, collassi e casi non supportati.
Body draftFaces(const Body &body, const std::vector<FaceId> &faces,
                const Vec3 &neutralPoint, const Vec3 &pullDirection, double angle, BodyHistory *history = nullptr);
// Recupera la guida fra gli appoggi piani, esegue lo sformo e
// ricostruisce i raccordi con i raggi originali. Rifiuta casi ambigui.
Body draftConstantRadius(const Body &body, const std::vector<FaceId> &faces,
                         const Vec3 &neutralPoint, const Vec3 &pullDirection, double angle, BodyHistory *history = nullptr);
}
#endif
