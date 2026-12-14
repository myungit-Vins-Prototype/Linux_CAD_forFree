#include "cad_bgfx_displacement.h"
#include "cad_bgfx_render_images.h"
#include "kernel/fk_parallel.h"

#include <QHash>
#include <QQuaternion>
#include <QSet>
#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <queue>
#include <vector>

namespace ForgeCad::Gui {
namespace {
using Vertex = ViewportFrame::Vertex;

struct WeldPoint {
    qint64 x, y, z;
    bool operator==(const WeldPoint &) const = default;
    friend size_t qHash(const WeldPoint &p, size_t seed) { return qHashMulti(seed, p.x, p.y, p.z); }
};

float heightAt(const QImage &image, float u, float v) {
    const auto coordinate = [](float value, int size) {
        return (value - std::floor(value)) * size - .5f;
    };
    const float x = coordinate(u, image.width()), y = coordinate(v, image.height());
    const int firstX = int(std::floor(x)), firstY = int(std::floor(y));
    const auto sample = [&](int col, int row) {
        col = (col + image.width()) % image.width();
        row = (row + image.height()) % image.height();
        return image.constScanLine(row)[col] / 255.f;
    };
    const float a = std::lerp(sample(firstX, firstY), sample(firstX + 1, firstY), x - firstX);
    const float b = std::lerp(sample(firstX, firstY + 1), sample(firstX + 1, firstY + 1), x - firstX);
    return std::lerp(a, b, y - firstY);
}

float triplanarHeight(const QImage &image, const QVector3D &point, const QVector3D &normal) {
    const float x = normal.x() * normal.x(), y = normal.y() * normal.y(), z = normal.z() * normal.z();
    return (x*x * heightAt(image, point.y(), point.z()) + y*y * heightAt(image, point.x(), point.z())
            + z*z * heightAt(image, point.x(), point.y())) / std::max(x*x + y*y + z*z, 1.e-8f);
}

struct MeshPoint {
    QVector3D position;
    QVector3D normal;
};

struct Corner {
    int point;
    QVector3D normal;
};
using Face = std::array<Corner, 3>;

using EdgeKey = quint64;
EdgeKey edgeKey(int a, int b) {
    return (quint64(std::min(a, b)) << 32) | quint32(std::max(a, b));
}
std::pair<int, int> endpoints(EdgeKey key) { return {int(key >> 32), int(quint32(key))}; }

struct Edge {
    int incidence = 0;
    int firstCorner = -1;
    int midpoint = -1;
    bool sharp = false;
};

QHash<EdgeKey, Edge> meshEdges(const std::vector<Face> &faces, bool classifyCreases) {
    QHash<EdgeKey, Edge> edges;
    edges.reserve(qsizetype(faces.size()) * 3 / 2);
    for (size_t f = 0; f < faces.size(); ++f) for (int i = 0; i < 3; ++i) {
        const auto &a = faces[f][i], &b = faces[f][(i + 1) % 3];
        if (a.point == b.point) continue;
        auto &edge = edges[edgeKey(a.point, b.point)];
        if (classifyCreases && edge.incidence == 1) {
            const auto &first = faces[size_t(edge.firstCorner / 3)];
            const auto &p = first[edge.firstCorner % 3], &q = first[(edge.firstCorner + 1) % 3];
            const bool sameOrder = a.point == p.point;
            constexpr float creaseCosine = .8660254f;
            edge.sharp = QVector3D::dotProduct(a.normal, sameOrder ? p.normal : q.normal) < creaseCosine
                      || QVector3D::dotProduct(b.normal, sameOrder ? q.normal : p.normal) < creaseCosine;
        }
        if (edge.incidence++ == 0) edge.firstCorner = int(3 * f + i);
    }
    return edges;
}

// Gli spigoli selezionati vengono spezzati in tutte le facce incidenti allo
// stesso giro, anche quando si esaurisce il budget dei triangoli.
void splitFace(const Face &face, const std::array<int, 3> &middle, std::vector<Face> &out) {
    const int count = int(middle[0] >= 0) + int(middle[1] >= 0) + int(middle[2] >= 0);
    if (!count) {
        out.push_back(face);
        return;
    }
    const auto mid = [&](int i) -> Corner {
        return {middle[i], (face[i].normal + face[(i + 1) % 3].normal).normalized()};
    };
    if (count == 3) {
        const auto ab = mid(0), bc = mid(1), ca = mid(2);
        out.push_back({face[0], ab, ca});
        out.push_back({ab, face[1], bc});
        out.push_back({ca, bc, face[2]});
        out.push_back({ab, bc, ca});
        return;
    }
    int start = 0;
    while (middle[start] < 0 || (count == 2 && middle[(start + 1) % 3] < 0)) ++start;
    const auto a = face[start], b = face[(start + 1) % 3], c = face[(start + 2) % 3];
    const auto ab = mid(start);
    out.push_back({a, ab, c});
    if (count == 1) out.push_back({ab, b, c});
    else {
        const auto bc = mid((start + 1) % 3);
        out.push_back({ab, b, bc});
        out.push_back({ab, bc, c});
    }
}

void refineMesh(std::vector<MeshPoint> &points, std::vector<Face> &faces, QSet<EdgeKey> &protectedEdges,
                QHash<EdgeKey, Edge> &edges, int allowance, float target) {
    const float limit = target * target;
    for (int pass = 0; pass < 16 && allowance > 0; ++pass) {
        std::vector<std::pair<float, EdgeKey>> candidates;
        for (auto it = edges.cbegin(); it != edges.cend(); ++it) {
            const auto [a, b] = endpoints(it.key());
            const float length = (points[a].position - points[b].position).lengthSquared();
            const float score = protectedEdges.contains(it.key()) ? 2.f * length : length;
            if (score > limit && it->incidence <= allowance) candidates.emplace_back(score, it.key());
        }
        if (candidates.empty()) return;
        std::sort(candidates.begin(), candidates.end(), std::greater<>());
        const int before = allowance;
        for (const auto &[score, key] : candidates) {
            auto &edge = edges[key];
            if (edge.incidence > allowance) continue;
            const auto [a, b] = endpoints(key);
            edge.midpoint = int(points.size());
            points.push_back({(points[a].position + points[b].position) * .5f,
                              (points[a].normal + points[b].normal).normalized()});
            if (protectedEdges.remove(key)) {
                protectedEdges.insert(edgeKey(a, edge.midpoint));
                protectedEdges.insert(edgeKey(edge.midpoint, b));
            }
            allowance -= edge.incidence;
            if (allowance == 0) break;
        }
        std::vector<Face> refined;
        refined.reserve(faces.size() + size_t(before - allowance));
        for (const auto &face : faces) {
            const auto midpoint = [&](int i) {
                const auto iEdge = edges.constFind(edgeKey(face[i].point, face[(i + 1) % 3].point));
                return iEdge == edges.cend() ? -1 : iEdge->midpoint;
            };
            splitFace(face, {midpoint(0), midpoint(1), midpoint(2)}, refined);
        }
        faces = std::move(refined);
        edges = meshEdges(faces, false);
    }
}

std::vector<float> boundaryWeights(const std::vector<MeshPoint> &points, const QHash<EdgeKey, Edge> &edges,
                                   const QSet<EdgeKey> &protectedEdges, float width) {
    if (protectedEdges.isEmpty()) return std::vector<float>(points.size(), 1.f);
    // Distanza lungo la mesh. Un bordo non influenza pareti vicine ma disgiunte.
    std::vector<size_t> offsets(points.size() + 1);
    for (auto it = edges.cbegin(); it != edges.cend(); ++it) {
        const auto [a, b] = endpoints(it.key());
        ++offsets[size_t(a) + 1];
        ++offsets[size_t(b) + 1];
    }
    std::partial_sum(offsets.begin(), offsets.end(), offsets.begin());
    auto cursor = offsets;
    std::vector<int> neighbors(offsets.back());
    for (auto it = edges.cbegin(); it != edges.cend(); ++it) {
        const auto [a, b] = endpoints(it.key());
        neighbors[cursor[a]++] = b;
        neighbors[cursor[b]++] = a;
    }
    std::vector<float> distance(points.size(), width);
    using Entry = std::pair<float, int>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> pending;
    for (const auto edge : protectedEdges) {
        const auto [a, b] = endpoints(edge);
        for (const int p : {a, b}) if (distance[p] != 0.f) {
            distance[p] = 0.f;
            pending.emplace(0.f, p);
        }
    }
    while (!pending.empty()) {
        const auto [d, p] = pending.top();
        pending.pop();
        if (d != distance[p]) continue;
        for (size_t i = offsets[p]; i < offsets[size_t(p) + 1]; ++i) {
            const int next = neighbors[i];
            const float candidate = d + (points[p].position - points[next].position).length();
            if (candidate < distance[next]) {
                distance[next] = candidate;
                pending.emplace(candidate, next);
            }
        }
    }
    for (auto &value : distance) {
        const float t = value / width;
        value = t*t * (3.f - 2.f*t);
    }
    return distance;
}

QVector<Vertex> displacedMesh(const QVector<Vertex> &base, const RenderTexture &texture,
                             const QVector4D &projection, int extraTriangles) {
    const auto image = decodeRenderColorTexture(texture.image).convertToFormat(QImage::Format_Grayscale8);
    if (image.isNull() || base.isEmpty() || !std::isfinite(projection.w()) || projection.w() <= 0.f) return base;
    const float inverseRadius = 1.f / projection.w();
    const auto center = projection.toVector3D();
    const size_t baseFaces = size_t(base.size() / 3);
    std::vector<MeshPoint> points;
    std::vector<Face> faces;
    {
        QHash<WeldPoint, int> ids;
        ids.reserve(base.size() / 3);
        faces.reserve(baseFaces);
        for (size_t f = 0; f < baseFaces; ++f) {
            Face face;
            for (int i = 0; i < 3; ++i) {
                const auto &vertex = base[qsizetype(f * 3 + i)];
                const auto v = (vertex.position - center) * (inverseRadius * 1.e6f);
                const WeldPoint key{qRound64(v.x()), qRound64(v.y()), qRound64(v.z())};
                auto entry = ids.find(key);
                if (entry == ids.end()) {
                    entry = ids.insert(key, int(points.size()));
                    points.push_back({vertex.position, {}});
                }
                points[*entry].normal += vertex.normal;
                face[i] = {*entry, vertex.normal.normalized()};
            }
            faces.push_back(face);
        }
    }
    for (auto &point : points) point.normal.normalize();
    auto edges = meshEdges(faces, true);
    QSet<EdgeKey> protectedEdges;
    for (auto it = edges.cbegin(); it != edges.cend(); ++it)
        if (it->incidence != 2 || it->sharp) protectedEdges.insert(it.key());
    const float period = 2.f * projection.w() / texture.repeat;
    const float target = period / std::clamp(.5f * std::max(image.width(), image.height()), 32.f, 192.f);
    refineMesh(points, faces, protectedEdges, edges, extraTriangles, target);
    const float fade = std::max(2.f * target, std::min(2.f * texture.displacement, period / 16.f));
    const auto weights = boundaryWeights(points, edges, protectedEdges, fade);
    edges.clear();
    std::vector<QVector3D> displaced(points.size());
    Kernel::parallelFor(points.size(), points.size() >= 4096 ? std::min(8u, Kernel::threadCount(0)) : 1u, [&](size_t i) {
        const auto &point = points[i];
        if (weights[i] == 0.f) {
            displaced[i] = point.position;
            return;
        }
        const auto uv = (point.position - center) * (.5f * texture.repeat * inverseRadius) + QVector3D(.5f, .5f, .5f);
        const float height = (2.f * triplanarHeight(image, uv, point.normal) - 1.f) * texture.displacement;
        displaced[i] = point.position + (weights[i] * height) * point.normal;
    });

    // La rotazione media di ciascun gruppo liscio corregge le normali CAD
    // senza introdurre una normale diversa per ogni microtriangolo.
    struct NormalGroup {
        int next;
        QVector3D reference, before, after;
    };
    std::vector<int> heads(points.size(), -1), groupsByCorner;
    groupsByCorner.reserve(faces.size() * 3);
    std::vector<NormalGroup> groups;
    groups.reserve(points.size());
    for (const auto &face : faces) {
        const int a = face[0].point, b = face[1].point, c = face[2].point;
        const auto normal = [&](const QVector3D &p, const QVector3D &q, const QVector3D &r) {
            return QVector3D::crossProduct(q - p, r - p);
        };
        const auto before = normal(points[a].position, points[b].position, points[c].position);
        const auto after = normal(displaced[a], displaced[b], displaced[c]);
        for (const auto &corner : face) {
            int group = heads[corner.point];
            while (group >= 0 && QVector3D::dotProduct(groups[group].reference, corner.normal) < .98f)
                group = groups[group].next;
            if (group < 0) {
                group = int(groups.size());
                groups.push_back({heads[corner.point], corner.normal, {}, {}});
                heads[corner.point] = group;
            }
            groups[group].before += before;
            groups[group].after += after;
            groupsByCorner.push_back(group);
        }
    }
    std::vector<QQuaternion> rotations;
    rotations.reserve(groups.size());
    for (const auto &group : groups)
        rotations.push_back(QQuaternion::rotationTo(group.before.normalized(), group.after.normalized()));
    QVector<Vertex> result;
    result.reserve(qsizetype(groupsByCorner.size()));
    const auto style = base.front();
    for (const auto &face : faces) for (const auto &corner : face) {
        const auto &rotation = rotations[groupsByCorner[size_t(result.size())]];
        result.append({displaced[corner.point], rotation.rotatedVector(corner.normal), style.color, style.clipped, style.material});
    }
    return result;
}
} // namespace

std::vector<RenderFloorVertex> renderFloorMesh(const RenderTexture &texture, float radius) {
    const auto image = decodeRenderColorTexture(texture.image).convertToFormat(QImage::Format_Grayscale8);
    if (image.isNull() || radius <= 0.f) return {};
    // Campionamento fitto nella zona del modello, celle più ampie verso l’orizzonte.
    constexpr int half = 128, side = 2 * half + 1;
    const auto coordinate = [](int i) {
        const float t = float(i - half) / half;
        const float t2 = t * t, t4 = t2 * t2;
        return t * (2.f + (renderFloorSpan - 2.f) * t4 * t4);
    };
    std::vector<RenderFloorVertex> grid(side * side);
    const auto at = [&](int x, int y) -> RenderFloorVertex & { return grid[size_t(y * side + x)]; };
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            const float u = coordinate(x), v = coordinate(y);
            const float h = heightAt(image, .5f + .5f * texture.repeat * u, .5f + .5f * texture.repeat * v);
            at(x, y).position = {u, v, (2.f * h - 1.f) * texture.displacement / radius};
        }
    }
    std::vector<RenderFloorVertex> mesh;
    mesh.reserve(6 * (side - 1) * (side - 1));
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            const auto dx = at(std::min(x + 1, side - 1), y).position - at(std::max(0, x - 1), y).position;
            const auto dy = at(x, std::min(y + 1, side - 1)).position - at(x, std::max(0, y - 1)).position;
            at(x, y).normal = QVector3D::normal(dx, dy);
            if (!x || !y) continue;
            const auto &a = at(x - 1, y - 1), &b = at(x, y - 1), &c = at(x, y), &d = at(x - 1, y);
            mesh.insert(mesh.end(), {a, b, c, a, c, d});
        }
    }
    return mesh;
}

void applyRenderDisplacement(ViewportFrame::Geometry &geometry, const RenderTexture &texture,
                             const QVector4D &projection, int extraTriangles) {
    geometry.key.heightMap = texture.image.constData();
    geometry.key.heightProjection = projection;
    geometry.key.heightScale = texture.displacement;
    geometry.key.heightRepeat = texture.repeat;
    geometry.key.heightTriangleBudget = extraTriangles;
    geometry.pack = [pack = std::move(geometry.pack), texture, projection, extraTriangles] {
        return displacedMesh(pack(), texture, projection, extraTriangles);
    };
}

} // namespace ForgeCad::Gui
