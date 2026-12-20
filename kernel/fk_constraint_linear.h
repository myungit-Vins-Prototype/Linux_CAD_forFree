#ifndef FORGECAD_FK_CONSTRAINT_LINEAR_H
#define FORGECAD_FK_CONSTRAINT_LINEAR_H

#include <algorithm>
#include <cmath>
#include <numeric>
#include <vector>

// Algebra del solver: Jacobiano sparso e fattorizzazioni delle sole componenti
// accoppiate. Nessuna dipendenza dalla GUI o modifica delle tolleranze geometriche.
namespace ForgeCad::Kernel::ConstraintLinear {

struct Entry { int column; double value; };
using Row = std::vector<Entry>;
using Rows = std::vector<Row>;

inline std::vector<std::vector<int>> components(const Rows &rows, int columns) {
    std::vector<int> parent(rows.size()), owner(std::size_t(columns), -1);
    std::iota(parent.begin(), parent.end(), 0);
    const auto root = [&](int x) {
        while (parent[x] != x) { parent[x] = parent[parent[x]]; x = parent[x]; }
        return x;
    };
    for (std::size_t r = 0; r < rows.size(); ++r)
        for (const Entry &entry : rows[r]) {
            int &previous = owner[std::size_t(entry.column)];
            if (previous < 0) previous = int(r);
            else parent[root(int(r))] = root(previous);
        }
    std::vector<std::vector<int>> result;
    std::vector<int> group(rows.size(), -1);
    for (std::size_t r = 0; r < rows.size(); ++r) {
        const int key = root(int(r));
        if (group[key] < 0) { group[key] = int(result.size()); result.emplace_back(); }
        result[std::size_t(group[key])].push_back(int(r));
    }
    return result;
}

inline double dot(const Row &a, const Row &b) {
    double result = 0;
    std::size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (a[i].column < b[j].column) ++i;
        else if (b[j].column < a[i].column) ++j;
        else { result += a[i].value * b[j].value; ++i; ++j; }
    }
    return result;
}

struct Statistics {
    int components = 0, largest = 0;
    int bandedComponents = 0, reorderedComponents = 0, denseComponents = 0, bandFallbacks = 0;
    std::size_t nonZeros = 0, matrixEntries = 0;
};

// DenseComponents conserva la fattorizzazione locale precedente come riferimento
// per test e misure; l'applicazione usa Automatic.
enum class StepMode { Automatic, DenseComponents };

struct BandOrder { std::vector<int> rows; std::size_t width = 0; };

inline BandOrder bandOrder(const Rows &rows, const std::vector<int> &group, int columns) {
    const std::size_t m = group.size();
    BandOrder result{group, m - 1};
    // Le componenti piccole non ripagano la costruzione del grafo.
    if (m < 32) return result;
    std::vector<std::vector<int>> incidence{std::size_t(columns)};
    for (std::size_t i = 0; i < m; ++i)
        for (const auto &entry : rows[group[i]]) incidence[entry.column].push_back(int(i));
    std::size_t natural = 0;
    for (const auto &column : incidence) if (!column.empty()) {
        // Una colonna condivisa da molte righe impone gia' una banda larga.
        if (column.size() > m / 2) return result;
        natural = std::max(natural, std::size_t(column.back() - column.front()));
    }
    result.width = natural;
    if (natural <= 16) return result;

    // BFS deterministica a grado stimato, poi ordine inverso. Ogni colonna si
    // visita una sola volta: niente grafo delle coppie, potenzialmente quadratico.
    std::vector<std::size_t> degree(m, 0);
    for (std::size_t i = 0; i < m; ++i)
        for (const auto &entry : rows[group[i]]) degree[i] += incidence[entry.column].size() - 1;
    const auto less = [&](int a, int b) {
        return degree[a] < degree[b] || (degree[a] == degree[b] && a < b);
    };
    const int start = int(std::min_element(degree.begin(), degree.end()) - degree.begin());
    std::vector<int> order{start};
    std::vector<bool> visited(m, false), usedColumn(std::size_t(columns), false);
    visited[start] = true;
    for (std::size_t head = 0; head < order.size(); ++head) {
        std::vector<int> next;
        for (const auto &entry : rows[group[order[head]]]) {
            if (usedColumn[entry.column]) continue;
            usedColumn[entry.column] = true;
            for (int neighbor : incidence[entry.column]) if (!visited[neighbor]) {
                visited[neighbor] = true;
                next.push_back(neighbor);
            }
        }
        std::sort(next.begin(), next.end(), less);
        order.insert(order.end(), next.begin(), next.end());
    }
    if (order.size() != m) return result;
    std::reverse(order.begin(), order.end());
    std::vector<int> position(m);
    for (std::size_t i = 0; i < m; ++i) position[order[i]] = int(i);
    std::size_t width = 0;
    for (const auto &column : incidence) if (!column.empty()) {
        int first = int(m), last = 0;
        for (int row : column) { first = std::min(first, position[row]); last = std::max(last, position[row]); }
        width = std::max(width, std::size_t(last - first));
    }
    if (width < natural) {
        result.width = width;
        for (std::size_t i = 0; i < m; ++i) result.rows[i] = group[order[i]];
    }
    return result;
}

struct RowSpace { int rank = 0; std::vector<double> projection; };

// QR della trasposta con rotazioni di Givens sulle colonne del Jacobiano.
// Si ricostruiscono solo le direzioni libere. Su righe dipendenti, pivot
// deboli o classificazioni prossime alla soglia si usa il percorso originale.
inline bool projectedFreeSpace(const Rows &rows, const std::vector<int> &group,
                               const std::vector<int> &active, double largest, RowSpace &result) {
    const std::size_t n = active.size();
    if (n < 96 || group.size() > n || n - group.size() > 32) return false;
    struct Rotation { int a, b; double c, s; };
    std::vector<Rotation> rotations;
    // Il limite superiore sulla norma delle righe dell'inversa triangolare
    // (righe di partenza normalizzate) evita catene mal condizionate
    // anche quando ciascun pivot, preso da solo, e' accettabile.
    std::vector<double> inverseBound(n);
    std::vector<double> v(n);
    // Nelle catene di quote poche colonne partecipano a ciascuna riga.
    // Una rotazione non puo' influire prima del primo contatto con una
    // colonna della riga. L'ordine di somme e pivot resta quello naturale.
    std::vector<std::size_t> firstRotation(n, std::size_t(-1));
    std::vector<int> touched;
    std::vector<unsigned char> present(n);
    const auto touch = [&](int k) {
        if (present[k]) return;
        present[k] = true;
        touched.push_back(k);
    };
    for (int row : group) {
        for (int k : touched) { v[k] = 0.; present[k] = false; }
        touched.clear();
        std::size_t first = rotations.size();
        for (const auto &entry : rows[row]) {
            const int k = int(std::lower_bound(active.begin(), active.end(), entry.column) - active.begin());
            touch(k);
            v[k] = entry.value;
            first = std::min(first, firstRotation[k]);
        }
        std::sort(touched.begin(), touched.end());
        double norm2 = 0;
        for (int k : touched) norm2 += v[k] * v[k];
        if (!std::isfinite(norm2) || !(std::sqrt(norm2) > 1e-12 * std::max(largest, 1e-300))) return false;
        for (std::size_t i = first; i < rotations.size(); ++i) {
            const auto &r = rotations[i];
            const double a = v[r.a], b = v[r.b];
            if (a == 0 && b == 0) continue;
            touch(r.a);
            touch(r.b);
            v[r.a] = r.c * a + r.s * b;
            v[r.b] = r.c * b - r.s * a;
        }
        std::sort(touched.begin(), touched.end());
        double bound = std::sqrt(norm2);
        int pivot = -1;
        for (int k : touched) {
            if (v[k] == 0) continue;
            if (inverseBound[k]) {
                bound += std::abs(v[k]) * inverseBound[k];
                continue;
            }
            if (pivot < 0) { pivot = k; continue; }
            const double length = std::hypot(v[pivot], v[k]);
            firstRotation[pivot] = std::min(firstRotation[pivot], rotations.size());
            firstRotation[k] = std::min(firstRotation[k], rotations.size());
            rotations.push_back({pivot, k, v[pivot] / length, v[k] / length});
            v[pivot] = length;
        }
        if (pivot < 0 || !(std::abs(v[pivot]) > 1e-5 * std::sqrt(norm2)) || rotations.size() > 12 * n)
            return false;
        inverseBound[pivot] = bound / std::abs(v[pivot]);
        if (!(inverseBound[pivot] < 1e6)) return false;
    }
    std::vector<double> projection(n, 1.0);
    for (std::size_t k = 0; k < n; ++k) {
        if (inverseBound[k]) continue;
        std::fill(v.begin(), v.end(), 0.0);
        v[k] = 1;
        for (auto it = rotations.rbegin(); it != rotations.rend(); ++it) {
            const double a = v[it->a], b = v[it->b];
            v[it->a] = it->c * a - it->s * b;
            v[it->b] = it->c * b + it->s * a;
        }
        for (std::size_t j = 0; j < n; ++j) projection[j] -= v[j] * v[j];
    }
    for (double p : projection)
        if (!std::isfinite(p) || std::abs(p - (1 - 1e-6)) < 1e-8) return false;
    for (std::size_t j = 0; j < n; ++j) result.projection[active[j]] = std::clamp(projection[j], 0., 1.);
    result.rank += int(group.size());
    return true;
}

inline RowSpace rowSpace(const Rows &rows, int columns) {
    RowSpace result;
    result.projection.resize(std::size_t(columns), 0);
    double largest = 0;
    for (const auto &row : rows)
        for (const auto &entry : row) largest = std::max(largest, std::abs(entry.value));

    // Gram-Schmidt modificato, due passate nello stesso ordine. Gli intervalli
    // escludono solo zeri esatti. Una proiezione puo' estendere il supporto
    // del vettore di lavoro, anche durante la seconda passata.
    struct BasisVector {
        std::size_t first;
        std::vector<double> values;
    };
    for (const auto &group : components(rows, columns)) {
        std::vector<int> active;
        for (int row : group)
            for (const auto &entry : rows[row]) active.push_back(entry.column);
        std::sort(active.begin(), active.end());
        active.erase(std::unique(active.begin(), active.end()), active.end());
        if (projectedFreeSpace(rows, group, active, largest, result)) continue;
        std::vector<BasisVector> basis;
        std::vector<double> value(active.size());
        for (int row : group) {
            std::fill(value.begin(), value.end(), 0.0);
            std::size_t first = active.size(), end = 0;
            for (const auto &entry : rows[row]) {
                const std::size_t k = std::lower_bound(active.begin(), active.end(), entry.column) - active.begin();
                value[k] = entry.value;
                first = std::min(first, k);
                end = std::max(end, k + 1);
            }
            double original = 0;
            for (std::size_t k = first; k < end; ++k) original += value[k] * value[k];
            original = std::sqrt(original);
            if (!(original > 1e-12 * std::max(largest, 1e-300))) continue;
            for (int pass = 0; pass < 2; ++pass) {
                for (const auto &b : basis) {
                    const std::size_t bEnd = b.first + b.values.size();
                    if (first >= bEnd || end <= b.first) continue;
                    double d = 0;
                    const std::size_t stop = std::min(end, bEnd);
                    for (std::size_t k = std::max(first, b.first); k < stop; ++k)
                        d += b.values[k - b.first] * value[k];
                    if (d == 0) continue;
                    for (std::size_t j = 0; j < b.values.size(); ++j)
                        value[b.first + j] -= d * b.values[j];
                    first = std::min(first, b.first);
                    end = std::max(end, bEnd);
                }
            }
            double remaining = 0;
            for (std::size_t k = first; k < end; ++k) remaining += value[k] * value[k];
            remaining = std::sqrt(remaining);
            if (remaining <= 1e-8 * original) continue;
            while (first < end && value[first] == 0) ++first;
            while (first < end && value[end - 1] == 0) --end;
            for (std::size_t k = first; k < end; ++k) {
                value[k] /= remaining;
                result.projection[active[k]] += value[k] * value[k];
            }
            basis.push_back({first, {value.begin() + first, value.begin() + end}});
        }
        result.rank += int(basis.size());
    }
    return result;
}

// Non pubblica alcun passo parziale: se il riordino incontra un pivot non
// valido, il chiamante puo' riprovare la fattorizzazione piena originale.
inline bool bandSolve(const Rows &rows, const double *residuals, double mu,
                      const BandOrder &band, std::vector<double> &z) {
    const std::size_t m = band.rows.size(), stride = band.width + 1;
    // Memoria per colonne: gli aggiornamenti di una riga di lavoro sono
    // contigui. I contributi si sottraggono nello stesso ordine crescente
    // di k della fattorizzazione per righe, saltando solo fattori nulli.
    std::vector<double> lower(m * stride, 0), work(stride);
    z.resize(m);
    for (std::size_t i = 0; i < m; ++i) {
        const std::size_t first = i > band.width ? i - band.width : 0;
        const auto &row = rows[band.rows[i]];
        for (std::size_t j = first; j < i; ++j)
            work[j - first] = dot(row, rows[band.rows[j]]);
        double pivot = dot(row, row) + mu;
        double rhs = residuals[band.rows[i]];
        for (std::size_t k = first; k < i; ++k) {
            if (work[k - first] == 0) continue;
            double *column = lower.data() + k * stride;
            const double factor = work[k - first] / column[0];
            column[i - k] = factor;
            for (std::size_t j = k + 1; j < i; ++j)
                work[j - first] -= factor * column[j - k];
            pivot -= factor * factor;
            rhs -= factor * z[k];
        }
        if (!(pivot > 0) || !std::isfinite(pivot)) return false;
        lower[i * stride] = std::sqrt(pivot);
        z[i] = rhs / lower[i * stride];
    }
    for (std::size_t i = m; i-- > 0;) {
        const double *column = lower.data() + i * stride;
        double sum = z[i];
        for (std::size_t k = i + 1; k < std::min(m, i + stride); ++k)
            sum -= column[k - i] * z[k];
        z[i] = sum / column[0];
    }
    return std::all_of(z.begin(), z.end(), [](double value) { return std::isfinite(value); });
}

// Stesso passo -J^T(J J^T + mu I)^-1 r del solver originale. Il parametro
// mu e' globale: partizionare non cambia la regolarizzazione delle componenti.
inline bool minimumNormStep(const Rows &rows, const double *residuals, int columns,
                            std::vector<double> &step, Statistics *statistics = nullptr,
                            StepMode mode = StepMode::Automatic) {
    double trace = 0;
    for (const Row &row : rows) trace += dot(row, row);
    const double mu = 1e-12 * std::max(trace / std::max<std::size_t>(rows.size(), 1), 1e-300);
    const auto groups = components(rows, columns);
    Statistics stats;
    stats.components = int(groups.size());
    for (const Row &row : rows) stats.nonZeros += row.size();
    step.assign(std::size_t(columns), 0);
    for (const auto &group : groups) {
        const std::size_t m = group.size();
        stats.largest = std::max(stats.largest, int(m));
        if (mode == StepMode::Automatic && m >= 32) {
            auto band = bandOrder(rows, group, columns);
            const bool narrow = band.width + 1 <= m / 2;
            if (!narrow) {
                // In banda larga manteniamo l'ordine naturale e la matrice
                // piena. Anche qui i fattori esattamente nulli sono frequenti.
                band.rows = group;
                band.width = m - 1;
            }
            std::vector<double> z;
            if (bandSolve(rows, residuals, mu, band, z)) {
                if (narrow) ++stats.bandedComponents;
                else ++stats.denseComponents;
                if (band.rows != group) ++stats.reorderedComponents;
                stats.matrixEntries += m * (band.width + 1);
                for (std::size_t i = 0; i < m; ++i)
                    for (const Entry &entry : rows[band.rows[i]]) step[entry.column] -= entry.value * z[i];
                continue;
            }
            if (!narrow) return false;
            ++stats.bandFallbacks;
        }
        ++stats.denseComponents;
        stats.matrixEntries += m * m;
        std::vector<double> lower(m * m, 0), y(m), z(m);
        for (std::size_t i = 0; i < m; ++i)
            for (std::size_t j = 0; j <= i; ++j) {
                double sum = dot(rows[group[i]], rows[group[j]]) + (i == j ? mu : 0);
                for (std::size_t k = 0; k < j; ++k) sum -= lower[i*m+k] * lower[j*m+k];
                if (i == j) {
                    if (!(sum > 0) || !std::isfinite(sum)) return false;
                    lower[i*m+i] = std::sqrt(sum);
                } else lower[i*m+j] = sum / lower[j*m+j];
            }
        for (std::size_t i = 0; i < m; ++i) {
            double sum = residuals[group[i]];
            for (std::size_t k = 0; k < i; ++k) sum -= lower[i*m+k] * y[k];
            y[i] = sum / lower[i*m+i];
        }
        for (std::size_t i = m; i-- > 0;) {
            double sum = y[i];
            for (std::size_t k = i+1; k < m; ++k) sum -= lower[k*m+i] * z[k];
            z[i] = sum / lower[i*m+i];
        }
        for (std::size_t i = 0; i < m; ++i)
            for (const Entry &entry : rows[group[i]]) step[entry.column] -= entry.value * z[i];
    }
    if (statistics) *statistics = stats;
    return std::all_of(step.begin(), step.end(), [](double value) { return std::isfinite(value); });
}

}
#endif
