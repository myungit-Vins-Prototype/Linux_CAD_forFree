#include "fk_boolean_boundary.h"
#include "fk_bspline_surface.h"
#include "fk_pcurve.h"
#include "fk_pcurve_checks.h"
#include "fk_bspline.h"
#include "fk_classify_uv.h"
#include "fk_body_check.h"
#include "fk_body_io.h"
#include "fk_cancel.h"
#include "fk_cache_budget.h"
#include "fk_parallel.h"
#include "fk_precision.h"
#include "fk_primitives.h"
#include "fk_instance.h"
#include "fk_history.h"
#include "fk_ray_batch.h"
#include "fk_test.h"
#include "fk_vertex_edges.h"

#include <algorithm>
#include <atomic>
#include <memory_resource>
#include <limits>
#include <random>
#include <type_traits>

using namespace ForgeCad::Kernel;

namespace {

Body plate(int side) {
    std::vector<std::vector<Vec2>> holes;
    for (int i = 0; i < side; ++i)
        for (int j = 0; j < side; ++j) {
            double x = 2*i+1, y = 2*j+1;
            holes.push_back({{x,y},{x,y+1},{x+1,y+1},{x+1,y}});
        }
    const double n = 2*side+1;
    return makePrism(Frame3(), {{0,0},{n,0},{n,n},{0,n}}, holes, 1.5);
}

FaceId top(const Body &b) {
    double t;
    FaceId f;
    FK_CHECK(firstRayHit(b, {.25,.25,3}, {0,0,-1}, 1e-7, t, &f));
    return f;
}

RayBatchOptions tracked() {
    RayBatchOptions opts;
    opts.filter = RayFilter::Linear;
    opts.collectStatistics = true;
    return opts;
}

} // namespace

FK_TEST(FaceLoopsMutationAndOwnership) {
    static_assert(std::is_nothrow_move_constructible_v<FaceLoops>);
    static_assert(std::is_nothrow_move_assignable_v<FaceLoops>);
    FaceLoops ids;
    FK_CHECK(ids.empty() && ids.capacity() == 1 && ids.begin() == ids.end());
    FK_CHECK_THROWS(ids.at(0));
    ids.push_back(LoopId(9));
    ids.push_back(ids.front());
    FK_CHECK(ids.capacity() >= 2 && ids.back() == LoopId(9));
    ids.front() = LoopId(11);
    auto it = ids.erase(ids.begin());
    FK_CHECK(ids.capacity() == 1 && it == ids.begin() && *it == LoopId(9));
    ids = {LoopId(1), LoopId(), LoopId(3)};
    FaceLoops copy = ids;
    FK_CHECK(copy == ids);
    std::swap(copy.front(), copy.back());
    FK_CHECK(copy != ids);
    std::swap(copy.front(), copy.back());
    ids.clear();
    FK_CHECK(copy != ids);
    FK_CHECK(copy.size() == 3 && !copy.at(1).valid());
    ids = std::move(copy);
    FK_CHECK(copy.empty() && ids.back() == LoopId(3));
    copy.push_back(LoopId(42));
    FK_CHECK(ids.front() == LoopId(1));
    std::vector<LoopId> ref(ids.begin(), ids.end());
    std::mt19937 rnd(20122026);
    for (int i = 0; i < 4096; ++i) {
        switch (rnd() % 5) {
        case 0: {
            auto n = rnd() % 24;
            ids.resize(n);
            ref.resize(n);
            break;
        }
        case 1:
            if (!ref.empty()) {
                auto from = rnd() % ref.size(), to = from + rnd() % (ref.size() + 1 - from);
                auto next = ids.erase(ids.begin()+from, ids.begin()+to);
                ref.erase(ref.begin()+from, ref.begin()+to);
                FK_CHECK(next == ids.begin()+from);
            }
            break;
        case 2:
            copy = ids;
            if (!copy.empty()) copy.front() = LoopId(87);
            break;
        default:
            ids.push_back(LoopId(i));
            ref.push_back(LoopId(i));
        }
        FK_CHECK(std::equal(ids.begin(), ids.end(), ref.begin(), ref.end()));
        FK_CHECK((ids.capacity() == 1) == (ids.size() <= 1));
    }
}

FK_TEST(FaceLoopsEulerBinaryAndSnapshots) {
    Body body = plate(1);
    const auto face = top(body);
    const auto ring = body.face(face).loops.back();
    const auto before = writeBodyBinary(body);
    const Body undo = body;
    const auto split = body.mfkrh(ring);
    FK_CHECK(body.face(face).loops.capacity() == 1);
    FK_CHECK(body.face(split).loops.front() == ring && body.loop(ring).face == split);
    body.kfmrh(split, face);
    FK_CHECK(!body.contains(split) && body.loop(ring).face == face);
    FK_CHECK(body.face(face).loops.size() == 2 && body.face(face).loops.back() == ring);
    const auto after = writeBodyBinary(body);
    const Body redo = body;
    body = undo;
    FK_CHECK(writeBodyBinary(body) == before && !body.contains(split));
    body = redo;
    FK_CHECK(writeBodyBinary(body) == after);
    Body restored = readBodyBinary(after);
    FK_CHECK(!restored.contains(split) && restored.face(face).loops.back() == ring);
    FK_CHECK(writeBodyBinary(restored) == after);
    FK_CHECK(restored.mfkrh(ring).index > split.index);
    const auto many = plate(16);
    const auto original = writeBodyBinary(many);
    const auto loaded = readBodyBinary(original);
    FK_CHECK(loaded.face(top(loaded)).loops.size() == 257 && writeBodyBinary(loaded) == original);
}

FK_TEST(AdaptiveClassifierThresholdAndPrecision) {
    const auto b = plate(2);
    const auto f = top(b);
    const RayFaceIndex index(b);
    const Vec3 point(.25,.25,1.5);
    RayBatch batch(b,index,100,tracked());
    for (int i=0; i<2; ++i) FK_CHECK(batch.classify(f, point, 1e-7) == PointLocation::Inside);
    FK_CHECK(batch.statistics().classifiers == 0);
    FK_CHECK(batch.classify(f, point, 1e-7) == PointLocation::Inside);
    FK_CHECK(batch.statistics().classifiers == 1 && batch.statistics().classifierHits == 0);
    for (const Vec3 p : {Vec3(1.,1.5,1.5), Vec3(1.5,1.5,1.5), Vec3(1.-1e-6,1.5,1.5), point}) {
        for (double tol : {1e-7,1e-5})
            FK_CHECK(batch.classify(f,p,tol) == classifyPointOnFace(b,f,p,tol));
        PrecisionScope scope(1e-9);
        FK_CHECK(batch.classify(f,p,1e-7) == classifyPointOnFace(b,f,p,1e-7));
    }
    FK_CHECK(batch.statistics().classifierHits == 4);
    FK_CHECK(batch.statistics().classifierBytes == RayBatch::reservedClassifierBytes());
    RayBatch shortBatch(b,index,2,tracked());
    for (int i=0; i<4; ++i) FK_CHECK(shortBatch.classify(f,point,1e-7) == PointLocation::Inside);
    FK_CHECK(shortBatch.statistics().classifierBytes == 0);
}

FK_TEST(AdaptiveClassifierBudgetAndLifetime) {
    const auto b = plate(8);
    const auto f = top(b);
    const RayFaceIndex index(b);
    FK_CHECK(RayBatch::reservedClassifierBytes() == 0);
    for (std::size_t limit : {0u,1u,512u,4096u}) {
        auto opts = tracked();
        opts.maxClassifierBytes = limit;
        RayBatch batch(b,index,40,opts);
        for (int i=0; i<10; ++i)
            FK_CHECK(batch.classify(f,{.25,.25,1.5},1e-7) == PointLocation::Inside);
        FK_CHECK(batch.statistics().classifiers == 0 && batch.statistics().classifierBytes <= limit);
        FK_CHECK(RayBatch::reservedClassifierBytes() == batch.statistics().classifierBytes);
    }
    FK_CHECK(RayBatch::reservedClassifierBytes() == 0);
    {
        RayBatch normal(b,index,40,tracked());
        for (int i=0;i<8;++i) FK_CHECK(normal.classify(f,{.25,.25,1.5},1e-7) == PointLocation::Inside);
        FK_CHECK(normal.statistics().classifiers == 1);
        auto opts = tracked();
        opts.availableMemory = []() -> std::uint64_t { return 64*1024; };
        RayBatch limited(b,index,40,opts);
        for (int i=0;i<8;++i) FK_CHECK(limited.classify(f,{.25,.25,1.5},1e-7) == PointLocation::Inside);
        FK_CHECK(limited.statistics().classifierBytes == 0);
        FK_CHECK(RayBatch::reservedClassifierBytes() == normal.statistics().classifierBytes);
    }
    FK_CHECK(RayBatch::reservedClassifierBytes() == 0);
    FK_CHECK_THROWS(FaceClassifier(b,f,1e-7,*std::pmr::null_memory_resource()));
}

FK_TEST(AdaptiveClassifierConcurrencyAndCancellation) {
    const auto b = plate(8);
    const auto face = top(b);
    const RayFaceIndex index(b);
    std::atomic<int> errors{0};
    {
        auto opts = tracked();
        opts.filter = RayFilter::Automatic;
        RayBatch batch(b,index,1024,opts);
        parallelFor(1024,8,[&](std::size_t i) {
            const Vec3 origin(.25+2.*(i%8),.25,3);
            double distance = 0.;
            FaceId found;
            if (!batch.firstHit(origin,{0,0,-1},1e-7,distance,&found) ||
                found != face || distance != 1.5) ++errors;
        });
        FK_CHECK(errors == 0 && batch.statistics().classifiers == 1 && batch.statistics().classifierHits > 0);
        bool stopped = false;
        try {
            CancellationScope scope(std::make_shared<std::atomic<bool>>(true));
            batch.classify(face,{.25,.25,1.5},1e-7);
        } catch (const OperationCancelled &) { stopped = true; }
        FK_CHECK(stopped);
    }
    FK_CHECK(RayBatch::reservedClassifierBytes() == 0 && RayBatch::reservedTreeBytes() == 0);
}

FK_TEST(AdaptiveClassifierPublishedCollisions) {
    // Le facce superiori di 12 cubi contendono 11 posizioni. Le impronte
    // disgiunte rendono osservabile anche uno scambio fra due piani identici.
    std::vector<Body> cubes;
    std::vector<const Body *> parts;
    for (int i = 0; i < 12; ++i)
        cubes.push_back(makeBox(Frame3({2. * i, 0, 0}, {0, 0, 1}, {1, 0, 0}), 1, 1, 1));
    for (const auto &cube : cubes) parts.push_back(&cube);
    const auto body = Body::collect(parts);
    const RayFaceIndex index(body);
    std::vector<FaceId> faces;
    std::vector<Vec3> points;
    const auto before = RayBatch::reservedClassifierBytes();
    {
        RayBatch batch(body, index, 8192, tracked());
        for (int i = 0; i < 12; ++i) {
            double t;
            FaceId face;
            const double x = 2. * i + .25;
            FK_CHECK(firstRayHit(body, {x,.25,2}, {0,0,-1}, 1e-7, t, &face));
            faces.push_back(face);
            points.emplace_back(x,.25,1.);
            for (int j = 0; j < 3; ++j)
                FK_CHECK(batch.classify(face, points.back(), 1e-7) == PointLocation::Inside);
        }
        const auto initial = batch.statistics();
        FK_CHECK(initial.classifiers == faces.size() && initial.classifierHits == 0);
        std::atomic<int> errors{0};
        parallelFor(4096, 8, [&](std::size_t k) {
            const auto i = k % faces.size();
            if (batch.classify(faces[i], points[i], 1e-7) != PointLocation::Inside ||
                batch.classify(faces[i], points[(i+1) % faces.size()], 1e-7) != PointLocation::Outside)
                ++errors;
        });
        const auto end = batch.statistics();
        FK_CHECK(errors == 0 && end.classifierHits == 8192);
        FK_CHECK(end.classifiers == initial.classifiers && end.classifierBytes == initial.classifierBytes);
        FK_CHECK(RayBatch::reservedClassifierBytes() == before + initial.classifierBytes);
    }
    FK_CHECK(RayBatch::reservedClassifierBytes() == before);
}

FK_TEST(AdaptiveClassifierSparsePlanes) {
    const auto b = makeBox(Frame3(),1,1,1);
    const auto face = top(b);
    const RayFaceIndex index(b);
    RayBatch batch(b,index,8,tracked());
    for (int i=0;i<5;++i) FK_CHECK(batch.classify(face,{.25,.25,1.},1e-7) == PointLocation::Inside);
    FK_CHECK(!batch.statistics().classifiers && !batch.statistics().classifierBytes);
    for (int i=0;i<3;++i) FK_CHECK(batch.classify(face,{.25,.25,1.},1e-7) == PointLocation::Inside);
    FK_CHECK(batch.statistics().classifiers == 1 && batch.statistics().classifierHits == 2);
    RayBatch dense(b,index,64,tracked());
    for (int i=0;i<3;++i) FK_CHECK(dense.classify(face,{.25,.25,1.},1e-7) == PointLocation::Inside);
    FK_CHECK(dense.statistics().classifiers == 1);
}

FK_TEST(AdaptiveClassifierConcurrentLots) {
    const auto b = plate(8);
    const auto face = top(b);
    const RayFaceIndex index(b);
    auto opts = tracked();
    opts.availableMemory = []() -> std::uint64_t { return 16*1024*1024; };
    const auto shared = 16*1024*1024/128;
    std::vector<std::unique_ptr<RayBatch>> batches;
    std::atomic<int> errors{0};
    for (int i=0;i<8;++i) batches.emplace_back(std::make_unique<RayBatch>(b,index,64,opts));
    parallelFor(batches.size(),8,[&](std::size_t i) {
        for (int j=0;j<20;++j) {
            if (batches[i]->classify(face,{.25,.25,1.5},1e-7) != PointLocation::Inside ||
                RayBatch::reservedClassifierBytes() > shared) ++errors;
        }
    });
    std::size_t sum = 0, built = 0;
    for (const auto &batch : batches) {
        sum += batch->statistics().classifierBytes;
        built += batch->statistics().classifiers;
    }
    FK_CHECK(errors == 0 && sum <= shared && sum == RayBatch::reservedClassifierBytes());
    FK_CHECK(built < batches.size());
    batches.clear();
    FK_CHECK(!RayBatch::reservedClassifierBytes());
}

namespace {

// Sonda dei campionamenti durante la preparazione, mai usata come
// approssimazione delle curve nella classificazione.
struct CountEvaluations final : Curve<2> {
    CurvePtr<2> original;
    mutable int evaluations = 0;
    explicit CountEvaluations(CurvePtr<2> curve) : original(std::move(curve)) {}
    CurveType type() const override { return CurveType::Other; }
    Interval domain() const override { return original->domain(); }
    void evaluate(double t, int order, Vec2 *out) const override {
        ++evaluations;
        original->evaluate(t, order, out);
    }
};

struct TestMemory final : std::pmr::memory_resource {
    std::size_t active = 0, calls = 0;
    void *do_allocate(std::size_t n, std::size_t alignment) override {
        void *ptr = std::pmr::new_delete_resource()->allocate(n, alignment);
        active += n;
        ++calls;
        return ptr;
    }
    void do_deallocate(void *ptr, std::size_t n, std::size_t alignment) override {
        std::pmr::new_delete_resource()->deallocate(ptr, n, alignment);
        active -= n;
    }
    bool do_is_equal(const std::pmr::memory_resource &other) const noexcept override { return this == &other; }
};

} // namespace

FK_TEST(ClassifierSamplesOnlyPeriodicLimits) {
    auto body = makeCylinder(Frame3(), 3, 4);
    int planes = 0, cylinders = 0;
    for (auto f : body.faces()) {
        auto &fin = body.fin(body.loop(body.face(f).loops.front()).first);
        const auto counted = std::make_shared<CountEvaluations>(fin.pcurve);
        fin.pcurve = counted;
        { const FaceClassifier prepared(body, f, 1e-7); }
        if (body.face(f).surface->type() == SurfaceType::Plane) {
            ++planes;
            FK_CHECK(counted->evaluations == 0);
        } else {
            ++cylinders;
            FK_CHECK(counted->evaluations > 0);
        }
        fin.pcurve = counted->original;
    }
    FK_CHECK(planes == 2 && cylinders == 1);
    for (auto f : body.faces()) if (body.face(f).surface->type() == SurfaceType::Cylinder) {
        const FaceParameterClassifier uv(body, f, 1e-7);
        for (int turn : {-4, 0, 7}) {
            const double u = .5 + turn * kTwoPi;
            FK_CHECK(uv.classify({u,2}) == PointLocation::Inside);
            FK_CHECK(uv.classify({u,4}) == PointLocation::Boundary);
            FK_CHECK(uv.classify({u,5}) == PointLocation::Outside);
        }
    }
}

FK_TEST(ClassifierMixedSparseSplineHulls) {
    auto body = plate(3);
    const auto face = top(body);
    // Ordine di visita diverso dagli ID, con rette fra due inviluppi.
    int pos = 0;
    for (auto l : body.face(face).loops) {
        body.loop(l).first = body.fin(body.loop(l).first).next;
        for (auto id : body.finCycle(l)) {
            if (++pos % 3 != 0) continue;
            auto &fin = body.fin(id);
            const auto t = body.edge(fin.edge).range;
            fin.pcurve = std::make_shared<BSplineCurve<2>>(1,
                std::vector<double>{t.lo,t.lo,t.hi,t.hi},
                std::vector<Vec2>{fin.pcurve->point(t.lo),fin.pcurve->point(t.hi)});
        }
    }
    TestMemory memory;
    {
        const FaceClassifier prepared(body,face,1e-7,memory);
        const auto calls = memory.calls;
        FK_CHECK(memory.active > 0 && calls < std::size_t(pos));
        for (double x : {-.1,.5,1.,1.5,2.,2.5,4.,5.5,6.99,7.1})
            for (double y : {.25,1.,1.5,2.1,3.8,5.4,6.5}) {
                const Vec3 point{x,y,1.5};
                FK_CHECK(prepared.classify(point) == classifyPointOnFace(body,face,point,1e-7));
            }
        FK_CHECK(memory.calls == calls);
    }
    FK_CHECK(memory.active == 0);
}

FK_TEST(TopologyViewsSurviveDeletedSlotsAndEmptyLoops) {
    Body body;
    FK_CHECK(body.faceIds().size() == 0 && body.edgeIds().size() == 0);
    const auto dead = body.mvfs({0,0,0});
    const auto gone = body.mev(dead.loop,{1,0,0});
    body.kev(gone.edge);
    body.kvfs(dead.shell);
    FK_CHECK_THROWS(body.finCycle(dead.loop));
    const auto live = body.mvfs({0,1,0});
    FK_CHECK(body.finCycle(live.loop).begin() == body.finCycle(live.loop).end());
    const auto made = body.mev(live.loop,{1,1,0});
    const auto faces = body.faceIds();
    const auto edges = body.edgeIds();
    FK_CHECK(faces.size() == 1 && *faces.begin() == live.face && live.face.index > dead.face.index);
    FK_CHECK(edges.size() == 1 && *edges.begin() == made.edge && made.edge.index > gone.edge.index);
    const auto cycle = body.finCycle(live.loop);
    auto it = cycle.begin();
    FK_CHECK(*it++ == body.edge(made.edge).forward);
    FK_CHECK(*it++ == body.edge(made.edge).backward);
    FK_CHECK(it == cycle.end());
    const auto counts = body.counts();
    FK_CHECK(counts.vertices == 2 && counts.edges == 1 && counts.fins == 2 && counts.loops == 1);
    FK_CHECK(counts.faces == 1 && counts.shells == 1 && counts.regions == 2);

    const auto many = plate(5);
    const auto fs = many.faces();
    const auto es = many.edges();
    FK_CHECK(std::equal(fs.begin(),fs.end(),many.faceIds().begin(),many.faceIds().end()));
    FK_CHECK(std::equal(es.begin(),es.end(),many.edgeIds().begin(),many.edgeIds().end()));
    for (auto l : many.loops()) {
        auto expected = many.loop(l).first;
        for (auto f : many.finCycle(l)) {
            FK_CHECK(expected == f && many.fin(f).loop == l);
            expected = many.fin(expected).next;
        }
        FK_CHECK(expected == many.loop(l).first);
    }
}

FK_TEST(TopologyViewsRejectInvalidFinCycles) {
    auto b = makeBox(Frame3(),1,1,1);
    const auto loop = b.loops().front();
    const auto first = b.loop(loop).first;
    const auto next = b.fin(first).next;
    const auto visit = [&] {
        const auto view = b.finCycle(loop);
        return std::distance(view.begin(),view.end());
    };
    FK_CHECK(visit() == 4);
    b.fin(next).next = next;
    FK_CHECK_THROWS(visit());
    FK_CHECK_THROWS(b.loopFins(loop));
    b.fin(next).next = FinId();
    FK_CHECK_THROWS(visit());
    b.fin(next).next = FinId(99999999);
    FK_CHECK_THROWS(visit());
    b.fin(next).alive = false;
    FK_CHECK_THROWS(visit());
    b.loop(loop).first = next;
    FK_CHECK_THROWS(visit());
}

FK_TEST(BlendTorusTangencyIsExact) {
    const ToroidalSurface torus(Frame3(), 5., 1.);
    const auto plane = [](double z, double tilt = 0.) {
        return Plane(Frame3({2., 3., z}, {tilt, 0., -1.}, {1., 0., 0.}));
    };
    FK_CHECK(detail::tangentTorusPlane(plane(1.), torus));
    FK_CHECK(detail::tangentTorusPlane(plane(-1.), torus));
    FK_CHECK(!detail::tangentTorusPlane(plane(std::nextafter(1., 0.)), torus));
    FK_CHECK(!detail::tangentTorusPlane(plane(1., 1e-12), torus));
    // La differenza arrotondata vale 1 ma il piano taglia il toro.
    const ToroidalSurface shifted(Frame3({0.,0.,1e-18}, {0.,0.,1.}, {1.,0.,0.}), 5., 1.);
    FK_CHECK(!detail::tangentTorusPlane(plane(1.), shifted));
    const ToroidalSurface alongX(Frame3({6.,0.,0.}, {-1.,0.,0.}, {0.,1.,0.}), 5., 1.);
    FK_CHECK(detail::tangentTorusPlane(Plane(Frame3({5.,0.,0.}, {1.,0.,0.}, {0.,1.,0.})), alongX));
}

namespace {
// Stessa piastra e stesse rette, parametrizzazioni quadratiche non uniformi.
// 24 fin da ricostruire, superficie piana rappresentata da una B-spline.
Body splinePlate() {
    Body body = plate(2);
    for (auto f : body.faceIds()) {
        auto &face = body.face(f);
        const auto surface = face.surface;
        const std::vector<double> knots{-10.,-10.,10.,10.};
        face.surface = std::make_shared<BSplineSurface>(1,1,knots,knots,2,2,
            std::vector<Vec3>{surface->point(-10,-10),surface->point(-10,10),
                              surface->point(10,-10),surface->point(10,10)});
    }
    int changed = 0;
    for (auto e : body.edgeIds()) {
        auto &edge = body.edge(e);
        const auto r = edge.range;
        const Vec3 a = edge.curve->point(r.lo), b = edge.curve->point(r.hi);
        BSplineCurve<3> curve(2, {r.lo,r.lo,r.lo,r.hi,r.hi,r.hi}, {a,.75*a+.25*b,b});
        if (changed == 0)
            for (int i = 1; i < 24; ++i) curve = curve.insertKnot(r.lo + r.length()*i/24.);
        edge.curve = std::make_shared<BSplineCurve<3>>(std::move(curve));
        for (auto fin : {edge.forward,edge.backward}) body.fin(fin).pcurve.reset();
        if (++changed == 12) break;
    }
    return body;
}
} // namespace

FK_TEST(BlendLocalFitBudgetAndIdentity) {
    Body b = splinePlate();
    const auto id = b.edge(b.edges().front()).forward;
    detail::PCurveChecks fits;
    FK_CHECK(detail::PCurveChecks::compute(b, pCurveTolerance(), &fits) == 0);
    FK_CHECK(fits.covers(b,id));
    FK_CHECK(fits.check(b,{}).empty() && checkBody(b).empty());
    Body copy = b;
    FK_CHECK(!fits.covers(copy,id));
    auto &fin = b.fin(id);
    auto &edge = b.edge(fin.edge);
    auto &face = b.face(b.finFace(id));
    edge.tolerance = 1e-5;
    FK_CHECK(fits.covers(b,id));
    { PrecisionScope precision(1e-9); FK_CHECK(!fits.covers(b,id)); }
    const auto range = edge.range;
    edge.range.hi = std::nextafter(range.hi,range.lo);
    FK_CHECK(!fits.covers(b,id));
    edge.range = range;
    fin.sense = !fin.sense;
    FK_CHECK(!fits.covers(b,id));
    fin.sense = !fin.sense;
    const auto saved = face.surface;
    face.surface = std::make_shared<Plane>(Frame3());
    FK_CHECK(!fits.covers(b,id));
    face.surface = saved;
    auto curve = edge.curve;
    edge.curve = b.edge(b.edges().back()).curve;
    FK_CHECK(!fits.covers(b,id));
    edge.curve = curve;
    FK_CHECK(fits.covers(b,id));
    fin.pcurve = std::make_shared<Line<2>>(Vec2(100,100),Vec2(1,0));
    FK_CHECK(!fits.covers(b,id));
    const auto complete = checkBody(b), local = fits.check(b,{});
    FK_CHECK(!complete.empty() && complete.size() == local.size());
    for (std::size_t i = 0; i < std::min(complete.size(),local.size()); ++i)
        FK_CHECK(complete[i].code == local[i].code && complete[i].message == local[i].message);
    FK_CHECK(detail::PCurveChecks::compute(copy,pCurveTolerance(),&fits) == 0);
    FK_CHECK(!fits.covers(copy,id));
}

FK_TEST(BlendAdaptiveBatchesDeterministicAndCancellable) {
    PrecisionScope precision(1e-8);
    Body serial = splinePlate(), adaptive = serial;
    parallelFor(2,2,[&](std::size_t i) {
        if (i == 0 && (computePCurves(serial) != 0 || !checkBody(serial).empty()))
            throw std::runtime_error("fit seriale non valido");
    });
    FK_CHECK(computePCurves(adaptive) == 0 && checkBody(adaptive).empty());
    FK_CHECK(writeBodyBinary(serial) == writeBodyBinary(adaptive));
    Body pending = splinePlate();
    const auto first = pending.edge(pending.edges().front()).forward;
    CancellationScope cancelled(std::make_shared<std::atomic<bool>>(true));
    bool stopped = false;
    try { computePCurves(pending); } catch (const OperationCancelled &) { stopped = true; }
    FK_CHECK(stopped && !pending.fin(first).pcurve);
}

namespace {
bool sameEdges(const Body &body, VertexId v, const detail::IncidentEdges &actual) {
    std::vector<EdgeId> expected;
    for (EdgeId e : body.edgeIds())
        if (body.edgeStart(e) == v || body.edgeEnd(e) == v) expected.push_back(e);
    return std::equal(expected.begin(), expected.end(), actual.begin(), actual.end());
}
}

FK_TEST(VertexEdgesKnownDistinctWork) {
    const Body body = plate(3);
    const auto vertices = body.vertices();
    using Index = detail::VertexEdges;
    const auto before = cacheUsage().used;
    for (std::size_t n : {1u, 4u, 5u, 8u, 64u}) {
        Index index(body, Index::Distinct{n});
        Index denied(body, Index::Distinct{n}, 1);
        for (std::size_t i = 0; i < n; ++i) {
            FK_CHECK(sameEdges(body, vertices[i], index.at(vertices[i])));
            FK_CHECK(sameEdges(body, vertices[i], denied.at(vertices[i])));
            FK_CHECK((index.indexBytes() > 0) == (n >= 5 && i > 0));
            FK_CHECK(!denied.indexBytes());
        }
    }
    FK_CHECK(cacheUsage().used == before);
}

FK_TEST(VertexEdgesScanReuseIndexAndBudget) {
    const Body body = plate(3);
    const auto vertices = body.vertices();
    detail::VertexEdges index(body), limited(body, 1);
    const auto saved = index.at(vertices[0]);
    for (int i = 0; i < 32; ++i) FK_CHECK(index.at(vertices[0]).size() == 3);
    for (int i = 1; i < 4; ++i) FK_CHECK(sameEdges(body, vertices[i], index.at(vertices[i])));
    FK_CHECK(index.indexBytes() == 0);
    FK_CHECK(sameEdges(body, vertices[4], index.at(vertices[4])));
    FK_CHECK(index.indexBytes() > 0 && index.indexBytes() <= 4096);
    FK_CHECK(sameEdges(body, vertices[0], saved));
    const auto borrowed = index.at(vertices[1]);
    for (VertexId v : vertices) {
        FK_CHECK(sameEdges(body, v, index.at(v)));
        FK_CHECK(sameEdges(body, v, limited.at(v)));
    }
    FK_CHECK(limited.indexBytes() == 0 && sameEdges(body, vertices[1], borrowed));
    FK_CHECK(index.at(VertexId()).size() == 0 && index.at(VertexId(100000)).size() == 0);
    parallelFor(4, 2, [&](std::size_t) {
        detail::VertexEdges local(body);
        for (VertexId v : vertices)
            if (!sameEdges(body, v, local.at(v))) throw std::runtime_error("adiacenze diverse");
    });
    CancellationScope cancelled(std::make_shared<std::atomic<bool>>(true));
    bool stopped = false;
    try { index.at(vertices[0]); } catch (const OperationCancelled &) { stopped = true; }
    FK_CHECK(stopped);
}

FK_TEST(VertexEdgesDeletedSlotsSpokesAndRevisions) {
    for (int holes : {1, 200}) {
        Body body;
        for (int i = 0; i < holes; ++i) {
            const auto temp = body.mvfs({0,0,0});
            body.kev(body.mev(temp.loop,{1,0,0}).edge);
            body.kvfs(temp.shell);
        }
        const auto root = body.mvfs({0,0,0});
        const auto first = body.mev(root.loop,{1,0,0});
        const auto fin = body.edge(first.edge).forward;
        const auto center = body.finStart(fin);
        for (int i = 1; i < 40; ++i) body.mev(fin,{1.,double(i),0.});
        for (int revision = 0; revision < 2; ++revision) {
            if (revision) body.mev(fin,{0,1,0});
            detail::VertexEdges index(body);
            const auto spokes = index.at(center);
            for (VertexId v : body.vertices()) FK_CHECK(sameEdges(body, v, index.at(v)));
            FK_CHECK((index.indexBytes() > 0) == (holes == 1));
            FK_CHECK(spokes.size() == std::size_t(40 + revision));
            FK_CHECK(sameEdges(body, center, spokes) && sameEdges(body, center, index.at(center)));
            FK_CHECK(index.at(VertexId(0)).size() == 0);
        }
    }
}

FK_TEST(VertexEdgesClosedAndLaminar) {
    Body body = makeCylinder(Frame3(), 3, 4);
    // Aggiunge speroni in una componente separata per attivare anche l'indice.
    const auto loop = body.mvfs({10,0,0}).loop;
    const auto seed = body.mev(loop,{11,0,0}).edge;
    for (int i = 1; i <= 36; ++i) body.mev(body.edge(seed).forward,{11.,double(i),0.});
    body.edge(seed).backward = FinId();
    detail::VertexEdges index(body);
    for (int pass = 0; pass < 2; ++pass)
        for (VertexId v : body.vertices()) FK_CHECK(sameEdges(body, v, index.at(v)));
    FK_CHECK(index.indexBytes() > 0);
}

namespace {
struct RestoreCacheBudget {
    ~RestoreCacheBudget() { updateCacheMemory(8ull << 30); }
};
}

FK_TEST(CacheBudgetSharedPressureAndRecovery) {
    RestoreCacheBudget restore;
    using detail::CacheLease;
    constexpr std::size_t mb = 1024 * 1024;
    FK_CHECK(cacheUsage().used == 0);
    updateCacheMemory(320 * mb);
    FK_CHECK(cacheUsage().limit == 8 * mb);
    {
        CacheLease view, grid, extra, kernel;
        FK_CHECK(view.acquire(CacheKind::ViewPreview, 5 * mb));
        FK_CHECK(grid.acquire(CacheKind::PreparedPreview, mb));
        FK_CHECK(!extra.acquire(CacheKind::ViewPreview, 1));
        FK_CHECK(!extra.acquire(CacheKind::Tree, std::numeric_limits<std::size_t>::max()));
        FK_CHECK(kernel.acquire(CacheKind::Tree, 2 * mb));
        FK_CHECK(!extra.acquire(CacheKind::Classifier, 1));
        CacheLease moved(std::move(view));
        FK_CHECK(view.size() == 0 && moved.size() == 5 * mb);
        updateCacheMemory(192 * mb);
        FK_CHECK(cacheUsage().limit == 4 * mb && cacheUsage().trimPreviews());
        updateCacheMemory(200 * mb);
        updateCacheMemory(0);
        FK_CHECK(cacheUsage().limit == 4 * mb && cacheUsage().used == 8 * mb);
        moved = CacheLease{};
        FK_CHECK(!cacheUsage().trimPreviews() && cacheUsage().used == 3 * mb);
        updateCacheMemory(320 * mb);
        FK_CHECK(extra.acquire(CacheKind::Classifier, 5 * mb));
    }
    FK_CHECK(cacheUsage().used == 0);
}

FK_TEST(CacheBudgetPreservesLiveTopologyAndRays) {
    RestoreCacheBudget restore;
    const auto body = plate(6);
    const auto vertices = body.vertices();
    const auto face = top(body);
    const RayFaceIndex index(body);
    auto opts = tracked();
    opts.filter = RayFilter::Bvh;
    {
        RayBatch batch(body, index, 1024, opts);
        detail::VertexEdges adjacency(body);
        const Vec3 point(.25,.25,1.5);
        for (int i=0; i<10; ++i) {
            adjacency.at(vertices[i]);
            FK_CHECK(batch.classify(face,point,1e-7) == PointLocation::Inside);
        }
        const auto pinned = adjacency.at(vertices.front());
        const auto stats = batch.statistics();
        const auto used = cacheUsage().used;
        FK_CHECK(stats.treeBytes && stats.classifierBytes && adjacency.indexBytes());
        FK_CHECK(used == stats.treeBytes + stats.classifierBytes + adjacency.indexBytes());
        updateCacheMemory(1);
        RayBatch denied(body, index, 1024, opts);
        detail::VertexEdges direct(body);
        for (int i=0; i<10; ++i) {
            FK_CHECK(sameEdges(body,vertices[i],direct.at(vertices[i])));
            FK_CHECK(denied.classify(face,point,1e-7) == PointLocation::Inside);
            FK_CHECK(batch.classify(face,point,1e-7) == PointLocation::Inside);
            double a=0, b=0;
            FaceId f, g;
            FK_CHECK(batch.firstHit({.25,.25,3},{0,0,-1},1e-7,a,&f));
            FK_CHECK(denied.firstHit({.25,.25,3},{0,0,-1},1e-7,b,&g));
            FK_CHECK(a == b && f == g && f == face);
        }
        FK_CHECK(sameEdges(body,vertices.front(),pinned));
        FK_CHECK(!denied.statistics().treeBytes && !denied.statistics().classifierBytes);
        FK_CHECK(!direct.indexBytes() && cacheUsage().used == used);
    }
    FK_CHECK(cacheUsage().used == 0);
}

FK_TEST(CacheBudgetConcurrentFamilies) {
    RestoreCacheBudget restore;
    updateCacheMemory(96ull << 20);
    constexpr std::size_t unit = 16384;
    std::array<detail::CacheLease, 512> leases;
    std::atomic<int> errors{0};
    parallelFor(leases.size(), 8, [&](std::size_t i) {
        leases[i].acquire(static_cast<CacheKind>(i % 5), unit);
        const auto usage = cacheUsage();
        if (usage.used > usage.limit || usage.previews() > usage.previewLimit()) ++errors;
    });
    FK_CHECK(errors == 0 && cacheUsage().used == (1u << 20));
    parallelFor(leases.size(), 8, [&](std::size_t i) { leases[i] = detail::CacheLease{}; });
    FK_CHECK(cacheUsage().used == 0);
}

FK_TEST(RevisionPublicationAndEscapedReferences) {
    static_assert(std::is_nothrow_move_constructible_v<Body>);
    static_assert(std::is_nothrow_move_assignable_v<Body>);
    const auto small = publishBody(makeBox(Frame3(), 1, 2, 3));
    const Body smallCopy = *small;
    const auto v = small->vertices().front();
    FK_CHECK(&small->vertex(v) != &smallCopy.vertex(v));

    const auto original = publishBody(plate(5));
    const auto before = writeBodyBinary(*original);
    const auto id = original->vertices().front();
    const auto face = top(*original);
    Body draft = *original;
    FK_CHECK(&std::as_const(draft).vertex(id) == &original->vertex(id));
    Vertex &writable = draft.vertex(id);
    FK_CHECK(&writable != &original->vertex(id));
    const Body saved = draft;
    Body assigned;
    assigned = draft;
    writable.tolerance += 1.e-6;
    FK_CHECK(writeBodyBinary(saved) == before && writeBodyBinary(assigned) == before);
    FK_CHECK(&saved.face(face) == &original->face(face));
    FK_CHECK(&saved.vertex(id) != &writable);
    auto next = publishBody(std::move(draft));
    FK_CHECK(next != original && writeBodyBinary(*next) != before);
    FK_CHECK(&next->face(face) == &original->face(face));
    FK_CHECK(&next->vertex(id) != &original->vertex(id));
    draft = *next;
    Body moved;
    moved = std::move(draft);
    FK_CHECK(writeBodyBinary(moved) == writeBodyBinary(*next));
    FK_CHECK(writeBodyBinary(*original) == before);
}

FK_TEST(RevisionDeletedSlotsAndNestedLoops) {
    const auto root = publishBody(plate(5));
    const auto face = top(*root);
    const auto ring = root->face(face).loops.back();
    const auto before = writeBodyBinary(*root);
    Body first = *root;
    const auto split = first.mfkrh(ring);
    const auto middle = publishBody(std::move(first));
    const auto bytes = writeBodyBinary(*middle);
    Body second = *middle;
    second.kfmrh(split, face);
    const auto last = publishBody(std::move(second));
    FK_CHECK(!last->contains(split) && middle->contains(split));
    FK_CHECK(last->loop(ring).face == face && middle->loop(ring).face == split);
    FK_CHECK(root->face(face).loops.size() == 26 && middle->face(face).loops.size() == 25);
    FK_CHECK(last->face(face).loops == root->face(face).loops);
    const auto after = writeBodyBinary(*last);
    Body again = *last;
    FK_CHECK(again.mfkrh(ring).index > split.index);
    FK_CHECK(writeBodyBinary(readBodyBinary(after)) == after);
    FK_CHECK(writeBodyBinary(*middle) == bytes && writeBodyBinary(*root) == before);
    FK_CHECK(writeBodyBinary(*last) == after);
}

FK_TEST(RevisionConcurrentFirstAccessAndIsolation) {
    auto root = publishBody(plate(8));
    const auto ids = root->vertices();
    const auto before = writeBodyBinary(*root);
    Body working = *root;
    parallelFor(ids.size(), 8, [&](std::size_t i) {
        working.vertex(ids[i]).tolerance = double(i + 1) * 1.e-8;
    });
    for (std::size_t i = 0; i < ids.size(); ++i)
        FK_CHECK(working.vertex(ids[i]).tolerance == double(i + 1) * 1.e-8);
    std::vector<Body> revisions(16, *root);
    parallelFor(revisions.size(), 8, [&](std::size_t i) {
        revisions[i].vertex(ids.front()).tolerance = double(i + 1) * 1.e-7;
        if (writeBodyBinary(*root) != before) throw std::logic_error("revisione alterata");
    });
    root.reset();
    for (std::size_t i = 0; i < revisions.size(); ++i) {
        FK_CHECK(revisions[i].vertex(ids.front()).tolerance == double(i + 1) * 1.e-7);
        FK_CHECK(revisions[i].faces().size() == working.faces().size());
    }
}

FK_TEST(RevisionInstanceIdentityAndGenealogy) {
    const auto source = publishBody(plate(5));
    const auto pose = Transform3::translation({3,4,5});
    BodyHistory history, reference;
    const auto placed = publishBody(placeInstance(*source, pose, &history));
    const auto eager = placeInstance(readBodyBinary(writeBodyBinary(*source)), pose, &reference);
    FK_CHECK(writeBodyBinary(*placed) == writeBodyBinary(eager));
    const auto fin = source->fins().front();
    const auto face = source->faces().front();
    FK_CHECK(&placed->fin(fin) == &source->fin(fin));
    FK_CHECK(&placed->face(face) != &source->face(face));
    FK_CHECK(history.operandCount() == 1);
    for (auto k : {EntityKind::Face, EntityKind::Edge, EntityKind::Vertex}) {
        FK_CHECK(history.resultSize(k) == reference.resultSize(k) && history.resultSize(k) > 0);
        for (int i = 0; i < history.resultSize(k); ++i) {
            const auto &links = history.origins(k, i);
            FK_CHECK(history.isDeclared(k,i) == reference.isDeclared(k,i));
            const bool alive = k == EntityKind::Face ? source->contains(FaceId(i)) :
                               k == EntityKind::Edge ? source->contains(EdgeId(i)) :
                                                       source->contains(VertexId(i));
            const auto &expected = reference.origins(k,i);
            FK_CHECK(links.size() == (alive ? 1u : 0u) && links.size() == expected.size());
            if (!alive || links.empty() || expected.empty()) continue;
            FK_CHECK(links.front().kind == k && links.front().index == i && links.front().operand == 0);
            FK_CHECK(links.front().relation == reference.origins(k,i).front().relation);
        }
    }
}

FK_TEST(RevisionCollectionFromSharedTables) {
    const auto first = publishBody(plate(4));
    const auto second = publishBody(placeInstance(*first, Transform3::translation({20,0,0})));
    const auto before = writeBodyBinary(*first);
    BodyHistory h;
    Body joined = Body::collect({first.get(), second.get()}, &h);
    FK_CHECK(h.operandCount() == 2 && joined.faces().size() == 2 * first->faces().size());
    const auto last = joined.faces().back();
    const auto &links = h.origins(EntityKind::Face, last.index);
    FK_CHECK(links.size() == 1 && links.front().operand == 1);
    FK_CHECK(!links.empty() && links.front().index == second->faces().back().index);
    const auto v = joined.vertices().front();
    joined.vertex(v).tolerance += 1.e-6;
    FK_CHECK(writeBodyBinary(*first) == before);
}

FK_TEST(CompactRevisionAllTableCombinations) {
    // Solo un riferimento condiviso e una maschera, indipendentemente
    // dal numero delle tabelle. Nessun limite fisso legato alla CPU.
    using Local = std::tuple<std::vector<Vertex>, std::vector<Edge>, std::vector<Fin>,
                             std::vector<Loop>, std::vector<Face>, std::vector<Shell>, std::vector<Region>>;
    FK_CHECK(sizeof(Body) <= sizeof(Local) + sizeof(std::shared_ptr<const Body>) + alignof(Body));
    const auto root = publishBody(plate(3));
    const auto bytes = writeBodyBinary(*root);
    const auto v = root->vertices().front();
    const auto e = root->edges().front();
    const auto h = root->fins().front();
    const auto l = root->loops().front();
    const auto f = root->faces().front();
    const auto s = root->shells().front();
    const auto r = root->exteriorRegion();
    for (unsigned mask = 0; mask < 128; ++mask) {
        Body b = *root;
        if (mask & 1) b.vertex(v);
        if (mask & 2) b.edge(e);
        if (mask & 4) b.fin(h);
        if (mask & 8) b.loop(l);
        if (mask & 16) b.face(f);
        if (mask & 32) b.shell(s);
        if (mask & 64) b.region(r);
        const auto check = [&](const Body &copy) {
            FK_CHECK((&copy.vertex(v) != &root->vertex(v)) == bool(mask & 1));
            FK_CHECK((&copy.edge(e) != &root->edge(e)) == bool(mask & 2));
            FK_CHECK((&copy.fin(h) != &root->fin(h)) == bool(mask & 4));
            FK_CHECK((&copy.loop(l) != &root->loop(l)) == bool(mask & 8));
            FK_CHECK((&copy.face(f) != &root->face(f)) == bool(mask & 16));
            FK_CHECK((&copy.shell(s) != &root->shell(s)) == bool(mask & 32));
            FK_CHECK((&copy.region(r) != &root->region(r)) == bool(mask & 64));
        };
        check(b);
        const Body saved = b;
        check(saved);
        const auto next = publishBody(std::move(b));
        check(*next);
        const auto again = publishBody(*next);
        FK_CHECK(again != next && &again->fin(h) == &next->fin(h));
        FK_CHECK(writeBodyBinary(*again) == bytes);
    }
}

FK_TEST(CompactRevisionSimultaneousDetachment) {
    const auto root = publishBody(plate(4));
    const auto bytes = writeBodyBinary(*root);
    const auto vertices = root->vertices();
    const auto edges = root->edges();
    const auto faces = root->faces();
    Body b = *root;
    parallelFor(faces.size() * 3, 8, [&](std::size_t i) {
        const auto j = i / 3;
        if (i % 3 == 0) b.vertex(vertices.at(j)).tolerance = 1.e-6;
        if (i % 3 == 1) b.edge(edges.at(j)).tolerance = 2.e-6;
        if (i % 3 == 2) b.face(faces.at(j)).sense = !root->face(faces.at(j)).sense;
    });
    const auto next = publishBody(std::move(b));
    for (std::size_t j = 0; j < faces.size(); ++j) {
        FK_CHECK(next->vertex(vertices.at(j)).tolerance == 1.e-6);
        FK_CHECK(next->edge(edges.at(j)).tolerance == 2.e-6);
        FK_CHECK(next->face(faces.at(j)).sense != root->face(faces.at(j)).sense);
    }
    const auto h = root->fins().front();
    FK_CHECK(&next->fin(h) == &root->fin(h));
    FK_CHECK(writeBodyBinary(*root) == bytes);
}
