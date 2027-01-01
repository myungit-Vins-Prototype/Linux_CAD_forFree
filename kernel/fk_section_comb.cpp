#include "fk_section_comb.h"
#include "fk_surface_algo.h"
#include "fk_intersect.h"
#include <algorithm>
#include <cmath>

#include <stdexcept>

namespace ForgeCad::Kernel {
bool FairingPlane::valid() const {
    if (!std::isfinite(coordinate) || std::abs(coordinate)>1e9) return false;
    if (axis>=0 && axis<3) return azimuth==0 && elevation==0;
    return axis==3 && std::abs(azimuth)<=180 && std::abs(elevation)<=90;
}

Vec3 sectionNormal(const FairingPlane &plane) {
    if (!plane.valid()) throw std::domain_error("Piano di sezione non valido.");
    Vec3 n{};
    if (plane.axis!=3) {
        n[plane.axis]=1;
        return n;
    }
    const auto sinDeg=[](double degrees) {
        if (degrees==0 || std::abs(degrees)==180) return 0.;
        return std::sin(kPi*degrees/180);
    };
    const auto cosDeg=[](double degrees) {
        return std::abs(degrees)==90 ? 0. : std::cos(kPi*degrees/180);
    };
    const double r=cosDeg(plane.elevation);
    return normalized(Vec3{r*cosDeg(plane.azimuth),r*sinDeg(plane.azimuth),sinDeg(plane.elevation)});
}

Frame3 sectionFrame(const FairingPlane &plane,const Box &bounds) {
    const auto n=sectionNormal(plane);
    auto origin=.5*(bounds.lo+bounds.hi);
    Vec3 along{};
    if (plane.axis!=3) {
        origin[plane.axis]=plane.coordinate;
        along[(plane.axis+1)%3]=1;
    } else {
        origin+=(plane.coordinate-dot(n,origin))*n;
        along=std::abs(n.z())<.9 ? Vec3{0,0,1} : Vec3{1,0,0};
    }
    return Frame3(origin,n,along);
}

bool surfaceCurvature(const Surface &s, double u, double v, SurfaceCurvature &out) {
    out = {};
    try {
        Vec3 d[9]; s.evaluate(u, v, 2, d);
        const Vec3 a = d[3], b = d[1], n = cross(a,b);
        const double E = dot(a,a), F = dot(a,b), G = dot(b,b), det = squaredNorm(n);
        if (!(det > 1e-24 * E * G) || !std::isfinite(det) || det == 0) return false;
        out.normal = n / std::sqrt(det);
        const double e = dot(out.normal,d[6]), f = dot(out.normal,d[4]), g = dot(out.normal,d[2]);
        const double H = (e*G - 2*f*F + g*E)/(2*det), K = (e*g-f*f)/det;
        const double q = std::sqrt(std::max(0.0,H*H-K));
        out.minimum = H-q; out.maximum = H+q;
        const Vec3 au = (a*G-b*F)/det, bv = (b*E-a*F)/det;
        for (int i=0;i<3;++i) for (int j=0;j<3;++j) {
            out.tensor[i][j] = e*au[i]*au[j]+f*(au[i]*bv[j]+bv[i]*au[j])+g*bv[i]*bv[j];
            if (!std::isfinite(out.tensor[i][j])) return false;
        }
        return std::isfinite(out.minimum) && std::isfinite(out.maximum);
    } catch (const std::exception &) { return false; }
}

// La curva d'intersezione serve a trovare i punti, non a stimare la
// curvatura dalle derivate del fit. La curvatura normale è la proiezione
// della curvatura della sezione sulla normale della superficie (Meusnier).
bool sectionTooth(const Surface &surface, const Vec3 &point, const Vec3 &axis,
                  double tolerance, SectionTooth &sample) {
    SurfaceProjection uv;
    SurfaceCurvature s;
    if (!isFinite(point) || !projectPointWithin(surface,point,tolerance,uv) ||
        !surfaceCurvature(surface,uv.u,uv.v,s)) return false;
    const Vec3 tangent = cross(axis,s.normal);
    const double sine = norm(tangent);
    if (!(sine > 1e-8)) return false; // piano tangente, direzione indeterminata
    const Vec3 t = tangent/sine;
    double normal = 0;
    for (int i=0; i<3; ++i) for (int j=0; j<3; ++j)
        normal += t[i]*s.tensor[i][j]*t[j];
    sample = {point, cross(t,axis), normal/sine,Vec2(uv.u,uv.v)};
    return std::isfinite(sample.curvature);
}

// Il fit del kernel può contenere migliaia di nodi anche su un solo
// tratto regolare. Distribuiamo i denti per lunghezza di corda cumulata,
// addensandoli alle estremità. I punti sono poi valutati sulla curva.
std::vector<double> sectionStations(const BodySectionCurve &piece, int count) {
    if (!piece.curve || count<1) return {};
    auto params = piece.curve->breakpoints(piece.range);
    for (int i=0; i<=count; ++i)
        params.push_back(piece.range.lo + piece.range.length()*(double(i)/count));
    std::sort(params.begin(),params.end());
    params.erase(std::unique(params.begin(),params.end()),params.end());
    std::vector<double> length(params.size());
    auto last = piece.curve->point(params.front());
    for (size_t i=1; i<params.size(); ++i) {
        const auto p = piece.curve->point(params[i]);
        length[i] = length[i-1]+distance(p,last);
        last = p;
    }
    std::vector<double> result;
    if (!(length.back()>0) || !std::isfinite(length.back())) return result;
    for (int i=0; i<=count; ++i) {
        const double f = (i+.01)/(count+.02);
        const double target = .5*(1-std::cos(kPi*f))*length.back();
        const auto it = std::upper_bound(length.begin(),length.end(),target);
        if (it==length.end()) break;
        const auto j = size_t(it-length.begin());
        const double u = (target-length[j-1])/(length[j]-length[j-1]);
        result.push_back(params[j-1]+u*(params[j]-params[j-1]));
    }
    return result;
}

// Isteresi locale solo per i marcatori. Nessuna modifica delle misure
// né delle tolleranze geometriche. Un pianerottolo conta una sola volta.
bool markSectionChanges(std::vector<SectionTooth> &path, int &turns, int &flips) {
    double peak = 0;
    for (const auto &q : path) peak = std::max(peak,std::abs(q.curvature));
    double length = 0;
    for (size_t i=1; i<path.size(); ++i) length+=distance(path[i].point,path[i-1].point);
    // Per un arco quasi rettilineo la freccia è circa |κ| L² / 8.
    // Evita di amplificare altezze sotto la risoluzione del documento.
    if (!(length>0) || peak*length*length<=8*linearResolution()) return false;
    const double band = std::max(8*linearResolution()/(length*length),peak*1e-5);
    int trend = 0, sign = 0;
    size_t high = 0, low = 0, last = 0;
    for (size_t i=0; i<path.size(); ++i) {
        const double k = path[i].curvature;
        if (std::abs(k)>band) {
            const int next = k>0 ? 1 : -1;
            if (sign && next!=sign) {
                ++flips;
                path[std::abs(path[last].curvature)<std::abs(k) ? last : i].inflection = true;
            }
            sign = next;
            last = i;
        }
        if (k>path[high].curvature) high=i;
        if (k<path[low].curvature) low=i;
        if (trend>=0 && path[high].curvature-k>band) {
            if (trend>0) { path[high].extremum=true; ++turns; }
            trend=-1;
            low=i;
        } else if (trend<=0 && k-path[low].curvature>band) {
            if (trend<0) { path[low].extremum=true; ++turns; }
            trend=1;
            high=i;
        }
    }
    return true;
}

} // namespace ForgeCad::Kernel
