#pragma once
#include "fk_history.h"
#include <optional>
#include <set>

namespace ForgeCad::Kernel::detail {
std::optional<Body> axialDraft(const Body &source,const std::set<int> &chosen,Vec3 origin,
                              Vec3 pull,double angle,BodyHistory *history);
// Rifila i supporti curvi con piani in avanzamento e ricostruisce
// i fori circolari che diventano conici e raggiungono un altro bordo.
std::optional<Body> draftContact(const Body &body,const std::set<int> &chosen,const Vec3 &origin,
                                 const Vec3 &pull,double angle,BodyHistory *history);
std::optional<Body> draftWallContact(const Body &source,Body &shape,const std::set<int> &moving,
                                    Vec3 pull,BodyHistory &history);
// Divisione di una lamina con piu' tracce del piano neutro.
std::optional<Body> draftSections(const Body &body, const Vec3 &origin, const Vec3 &pull,
                                  double angle, BodyHistory &history);
// Restituisce nullopt se il corpo richiede la rifilatura generale dei supporti.
std::optional<Body> draftProfile(const Body &body, const std::set<int> &chosen,
                                 const Vec3 &origin, const Vec3 &pull, double angle, BodyHistory *history);
}
