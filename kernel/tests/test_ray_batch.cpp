#include "fk_cancel.h"
#include "fk_parallel.h"
#include "fk_primitives.h"
#include "fk_project.h"
#include "fk_ray_batch.h"
#include "fk_test.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <new>
#include <random>

using namespace ForgeCad::Kernel;

namespace {

Body blocks(int nx, int ny, int nz, double pitch = 1.35) {
    std::vector<Body> pieces;
    for (int z = 0; z < nz; ++z)
        for (int y = 0; y < ny; ++y)
            for (int x = 0; x < nx; ++x)
                pieces.push_back(makeBox(Frame3({x * pitch, y * pitch, z * pitch}, {0, 0, 1}, {1, 0, 0}), 1, 1, 1));
    std::vector<const Body *> refs;
    for (const auto &piece : pieces) refs.push_back(&piece);
    return Body::collect(refs);
}

RayBatchOptions options(RayFilter filter) {
    RayBatchOptions result;
    result.filter = filter;
    result.collectStatistics = true;
    return result;
}

bool equalHit(const Body &body, const RayFaceIndex &index, RayBatch &batch, const Vec3 &origin,
              const Vec3 &direction, double tolerance = 1e-7, const Interval *window = nullptr) {
    double ref = -42.0, value = ref;
    FaceId expected(42), actual = expected;
    const bool a = firstRayHit(body, origin, direction, tolerance, ref, &expected, &index, window);
    const bool b = batch.firstHit(origin, direction, tolerance, value, &actual, window);
    return a == b && expected == actual && std::memcmp(&ref, &value, sizeof(value)) == 0;
}

std::atomic<unsigned> probes{0};
std::uint64_t ampleMemory() {
    ++probes;
    return 1024ull * 1024 * 1024;
}

void checkProjections(const Body &body, const std::vector<CurveSpan> &segments, const Vec3 &direction) {
    ProjectionOptions opts;
    opts.threads = 1;
    opts.rays.filter = RayFilter::Linear;
    opts.rays.maxClassifierBytes = 0;
    const auto reference = projectCurves(body, segments, direction, opts);
    FK_CHECK(!reference.empty() && !reference.front().empty());
    for (const auto mode : {RayFilter::Bvh, RayFilter::Automatic}) {
        opts.threads = 4;
        opts.rays.filter = mode;
        opts.rays.maxClassifierBytes = RayBatchOptions{}.maxClassifierBytes;
        opts.rays.availableMemory = ampleMemory;
        probes = 0;
        const auto result = projectCurves(body, segments, direction, opts);
        FK_CHECK(probes == 1);
        FK_CHECK(result.size() == reference.size());
        for (std::size_t i = 0; i < reference.size(); ++i) {
            FK_CHECK(result.at(i).size() == reference[i].size());
            for (std::size_t j = 0; j < reference[i].size(); ++j) {
                const auto &a = reference[i][j], &b = result.at(i).at(j);
                FK_CHECK(a.face == b.face && a.range.lo == b.range.lo && a.range.hi == b.range.hi);
                FK_CHECK(a.onEdge == b.onEdge && a.partialEdge == b.partialEdge && a.edgeGap == b.edgeGap);
                FK_CHECK(a.loOnEdge == b.loOnEdge && a.hiOnEdge == b.hiOnEdge && a.deviation == b.deviation);
                FK_CHECK(distance(a.loPoint, b.loPoint) == 0. && distance(a.hiPoint, b.hiPoint) == 0.);
                FK_CHECK(bool(a.fitCertificate) == bool(b.fitCertificate));
                FK_CHECK(a.curve->degree() == b.curve->degree() && a.curve->knots() == b.curve->knots());
                FK_CHECK(a.curve->weights() == b.curve->weights() && a.curve->poles().size() == b.curve->poles().size());
                for (std::size_t p = 0; p < a.curve->poles().size(); ++p)
                    FK_CHECK(distance(a.curve->poles()[p], b.curve->poles().at(p)) == 0.);
            }
        }
        FK_CHECK(RayBatch::reservedTreeBytes() == 0);
    }
}

} // namespace

FK_TEST(RayBatchDirectionAndShortLots) {
    const auto body = blocks(1, 1, 64);
    const RayFaceIndex index(body);
    const auto automatic = options(RayFilter::Automatic);
    RayBatch pile(body, index, 512, automatic), shortLot(body, index, 12, automatic), mixed(body, index, 1024, automatic);
    for (int i = 0; i < 512; ++i) {
        const Vec3 top(.5, .5, 100.), side(-1, .5, .5 + 1.35 * (i % 64));
        FK_CHECK(equalHit(body, index, pile, top, {0, 0, -2}));
        if (i < 12) FK_CHECK(equalHit(body, index, shortLot, side, {.75, 0, 0}));
        FK_CHECK(equalHit(body, index, mixed, top, {0, 0, -2}));
        FK_CHECK(equalHit(body, index, mixed, side, {.75, 0, 0}));
    }
    FK_CHECK(!pile.statistics().treeBytes && pile.statistics().linear == 512);
    FK_CHECK(!shortLot.statistics().treeBytes && shortLot.statistics().linear == 12);
    FK_CHECK(mixed.statistics().linear == 515 && mixed.statistics().bvh == 509);
}

FK_TEST(RayBatchRemainingWorkAndEarlySelectivity) {
    for (const auto &size : {std::pair<int, int>{8, 15}, {16, 23}, {32, 31}, {40, 35}}) {
        const auto body = blocks(size.first, size.first, 1);
        const RayFaceIndex index(body);
        const int threshold = size.second;
        auto opts = options(RayFilter::Automatic);
        opts.maxClassifierBytes = 0;
        opts.availableMemory = ampleMemory;
        for (int n : {threshold - 1, threshold}) {
            probes = 0;
            RayBatch batch(body, index, n, opts);
            for (int i = 0; i < n; ++i)
                FK_CHECK(equalHit(body, index, batch, {.5, .5, 2.}, {0, 0, -1}));
            const auto stats = batch.statistics();
            FK_CHECK(stats.linear == std::size_t(n < threshold ? n : 3));
            FK_CHECK(stats.bvh == std::size_t(n < threshold ? 0 : n - 3));
            FK_CHECK((stats.treeBytes > 0) == (n == threshold));
            FK_CHECK(probes == (n == threshold ? 1 : 0));
        }
        FK_CHECK(!RayBatch::reservedTreeBytes());
    }
    const auto body = blocks(8, 8, 1);
    const RayFaceIndex index(body);
    const auto opts = options(RayFilter::Automatic);
    for (int misses : {1, 2}) {
        RayBatch batch(body, index, 24, opts);
        for (int i = 0; i < 24; ++i)
            FK_CHECK(equalHit(body, index, batch, {i < misses ? -1. : .5, .5, 2.}, {0, 0, -1}));
        FK_CHECK(batch.statistics().rejected == std::size_t(misses));
        FK_CHECK((batch.statistics().treeBytes > 0) == (misses == 1));
    }
    RayBatch shared(body, index, 34, opts);
    std::atomic<int> errors{0};
    parallelFor(34, 4, [&](std::size_t) {
        if (!equalHit(body, index, shared, {.5, .5, 2.}, {0, 0, -1})) ++errors;
    });
    FK_CHECK(!errors && shared.statistics().linear == 34 && !shared.statistics().treeBytes);
    auto denied = opts;
    denied.maxTreeBytes = 1;
    RayBatch batch(body, index, 16, denied);
    for (int i = 0; i < 16; ++i)
        FK_CHECK(equalHit(body, index, batch, {.5, .5, 2.}, {0, 0, -1}));
    FK_CHECK(!batch.statistics().treeBytes && batch.statistics().linear == 16);
}

FK_TEST(RayBatchMatchesLinearWindowsAndTies) {
    const auto body = blocks(8, 8, 1);
    RayFaceIndex index(body);
    std::reverse(index.faces.begin(), index.faces.end());
    RayBatch tree(body, index, 2048, options(RayFilter::Bvh));
    RayBatch automatic(body, index, 2048, options(RayFilter::Automatic));
    std::mt19937 gen(7351);
    std::uniform_real_distribution<double> rnd(-1., 1.);
    for (int i = 0; i < 2048; ++i) {
        const Vec3 p = i % 16 == 0 ? Vec3(0, 0, 3) : Vec3(5 + rnd(gen) * 7, 5 + rnd(gen) * 7, 3);
        const Vec3 d = i % 4 == 0 ? Vec3(0, 0, -2) : Vec3(rnd(gen), rnd(gen), -.75);
        const Interval window{1., i % 2 ? 2. : 3.};
        const auto *range = i % 3 ? &window : nullptr;
        const double tol = i % 5 ? 1e-7 : 1e-5;
        FK_CHECK(equalHit(body, index, tree, p, d, tol, range));
        FK_CHECK(equalHit(body, index, automatic, p, d, tol, range));
    }
    FK_CHECK(automatic.statistics().rejected && automatic.statistics().bvh);
    const auto overlap = blocks(16, 1, 1, 0.);
    RayFaceIndex same(overlap);
    std::reverse(same.faces.begin(), same.faces.end());
    RayBatch equal(overlap, same, 1, options(RayFilter::Bvh));
    FK_CHECK(equalHit(overlap, same, equal, {.5, .5, 2}, {0, 0, -1}));
}

FK_TEST(RayBatchAdaptiveMemoryAndRelease) {
    const auto body = blocks(40, 40, 1);
    const RayFaceIndex index(body);
    FK_CHECK(index.faces.size() == 9600);
    const Vec3 p(.5, .5, 2), d(0, 0, -1);
    {
        auto opts = options(RayFilter::Automatic);
        opts.maxTreeBytes = 256 * 1024;
        RayBatch large(body, index, 64, opts);
        for (int i = 0; i < 64; ++i) FK_CHECK(equalHit(body, index, large, p, d));
        const auto stats = large.statistics();
        FK_CHECK(stats.bvh && stats.treeBytes <= opts.maxTreeBytes);
        opts.maxTreeBytes = 96 * 1024;
        RayBatch small(body, index, 64, opts);
        for (int i = 0; i < 8; ++i) FK_CHECK(equalHit(body, index, small, p, d));
        const auto compact = small.statistics();
        FK_CHECK(compact.bvh && compact.treeBytes <= opts.maxTreeBytes && compact.leaves < stats.leaves);
        FK_CHECK(RayBatch::reservedTreeBytes() == stats.treeBytes + compact.treeBytes);
        // Il limite globale ricavato da 20 MiB disponibili e' 320 KiB:
        // i due lotti vivi non lasciano spazio per una terza gerarchia.
        opts.availableMemory = []() -> std::uint64_t { return 20 * 1024 * 1024; };
        RayBatch concurrent(body, index, 64, opts);
        for (int i = 0; i < 8; ++i) FK_CHECK(equalHit(body, index, concurrent, p, d));
        FK_CHECK(!concurrent.statistics().treeBytes);
        opts.availableMemory = []() -> std::uint64_t { return 64 * 1024; };
        RayBatch pressure(body, index, 64, opts);
        for (int i = 0; i < 8; ++i) FK_CHECK(equalHit(body, index, pressure, p, d));
        FK_CHECK(!pressure.statistics().treeBytes && pressure.statistics().linear == 8);
        opts.availableMemory = []() -> std::uint64_t { throw std::bad_alloc{}; };
        RayBatch lowMemory(body, index, 64, opts);
        for (int i = 0; i < 8; ++i) FK_CHECK(equalHit(body, index, lowMemory, p, d));
        FK_CHECK(lowMemory.statistics().linear == 8 && !lowMemory.statistics().treeBytes);
        opts.maxTreeBytes = 0;
        opts.filter = RayFilter::Bvh;
        RayBatch denied(body, index, 64, opts);
        FK_CHECK(equalHit(body, index, denied, p, d) && !denied.statistics().treeBytes);
    }
    FK_CHECK(RayBatch::reservedTreeBytes() == 0);
    {
        CancellationScope cancel(std::make_shared<std::atomic<bool>>(true));
        bool stopped = false;
        try { RayBatch cancelled(body, index, 64, options(RayFilter::Bvh)); }
        catch (const OperationCancelled &) { stopped = true; }
        FK_CHECK(stopped);
    }
    FK_CHECK(RayBatch::reservedTreeBytes() == 0);
}

FK_TEST(RayBatchConcurrentPublication) {
    const auto body = blocks(16, 16, 1);
    const RayFaceIndex index(body);
    auto opts = options(RayFilter::Automatic);
    opts.availableMemory = ampleMemory;
    probes = 0;
    std::atomic<int> errors{0};
    {
        RayBatch batch(body, index, 1024, opts);
        parallelFor(1024, 8, [&](std::size_t i) {
            if (!equalHit(body, index, batch, {.5 + (i % 16) * 1.35, .5, 4}, {0, 0, -2})) ++errors;
        });
        FK_CHECK(errors == 0 && probes == 1);
        FK_CHECK(batch.statistics().bvh && batch.statistics().bvh + batch.statistics().linear == 1024);
        FK_CHECK(RayBatch::reservedTreeBytes() == batch.statistics().treeBytes);
    }
    FK_CHECK(RayBatch::reservedTreeBytes() == 0);
}

FK_TEST(RayBatchParallelProjectionAndCurvedSupport) {
    const auto grid = blocks(8, 8, 1);
    const auto line = std::make_shared<Line<3>>(Vec3(.2,.5,3), Vec3(1,0,0));
    checkProjections(grid, std::vector<CurveSpan>(8, {line, {0., 2.}}), {0, 0, -1});
    std::vector<Body> cylinders;
    for (int i = 0; i < 24; ++i)
        cylinders.push_back(makeCylinder(Frame3({0., 8.*i, 0.}, {1,0,0}, {0,1,0}), 3., 10.));
    std::vector<const Body *> refs;
    for (const auto &piece : cylinders) refs.push_back(&piece);
    const auto circle = std::make_shared<Circle<3>>(Vec3(5,0,9), Vec3(1,0,0), Vec3(0,1,0), 2.);
    checkProjections(Body::collect(refs), std::vector<CurveSpan>(4, {circle, {0., kTwoPi}}), {0,0,-1});
    FK_CHECK(projectCurves(grid, {}, {0,0,-1}).empty());
    FK_CHECK_THROWS(projectCurves(grid, {CurveSpan{}}, {0,0,-1}));
}

FK_TEST(RayBatchEmptySmallAndDense) {
    for (const auto &body : {Body(), makeBox(Frame3(), 1, 1, 1)}) {
        const RayFaceIndex index(body);
        RayBatch rays(body, index, 1000, options(RayFilter::Automatic));
        for (int i = 0; i < 32; ++i) FK_CHECK(equalHit(body, index, rays, {.2, .4, 2.}, {0, 0, -1}));
        FK_CHECK(!rays.statistics().treeBytes);
    }
    const auto body = blocks(1, 1, 64);
    const RayFaceIndex index(body);
    auto opts = options(RayFilter::Automatic);
    // Isola la decisione del BVH dalla prenotazione dei classificatori.
    opts.maxClassifierBytes = 0;
    opts.availableMemory = ampleMemory;
    probes = 0;
    RayBatch batch(body, index, 40, opts);
    for (int i = 0; i < 20; ++i) FK_CHECK(equalHit(body, index, batch, {.2, .4, 100.}, {0, 0, -1}));
    for (int i = 0; i < 20; ++i) FK_CHECK(equalHit(body, index, batch, {-1., .4, .5}, {1, 0, 0}));
    FK_CHECK(probes == 0 && !batch.statistics().treeBytes);
}
