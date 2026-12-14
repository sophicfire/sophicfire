// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "occt/OcctFillet.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepFilletAPI_MakeChamfer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <TopExp_Explorer.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GeomAPI_ProjectPointOnCurve.hxx>
#include <Standard_Failure.hxx>
#include <TColgp_Array1OfPnt2d.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#define DN_WINPOSIX_NAMES
#include "core/WinPosix.h"
#ifdef _WIN32
#include <filesystem>
#endif
#ifdef __APPLE__
#include <libproc.h>
#include <mach/mach_time.h>
#endif

#include "core/Interrupt.h"
#include "occt/OcctConvert.h"
#include "occt/OcctProgress.h"

namespace dn::occt {

namespace {

// Which of our edges `e` is (-1: none of those asked for).
int ourEdge(const std::vector<TopoDS_Edge>& E, const std::vector<int>& asked, const TopoDS_Shape& e)
{
    for (int i : asked)
        if (i >= 0 && size_t(i) < E.size() && E[size_t(i)].IsSame(e)) return i;
    return -1;
}

// Our edges in each of the builder's contours, read before Build(). After a failed Build() OCCT may have dropped a
// faulty contour's data, and asking it for that contour's edges then reads freed memory (a crash seen with
// BooleanUnion Fillet= on a capsule with three cylinders, 2026-11-21); the list read before is safe to use.
std::vector<std::vector<int>> contourEdges(const BRepFilletAPI_MakeFillet& mf, const std::vector<TopoDS_Edge>& E,
                                           const std::vector<int>& asked)
{
    std::vector<std::vector<int>> out(size_t(std::max(0, mf.NbContours())) + 1);
    for (int ic = 1; ic <= mf.NbContours(); ++ic)
        for (int j = 1; j <= mf.NbEdges(ic); ++j)
            if (const int ours = ourEdge(E, asked, mf.Edge(ic, j)); ours >= 0) out[size_t(ic)].push_back(ours);
    return out;
}

// The edges of the contours a failed Build() names, from the list read before it.
std::vector<int> faultyEdges(const BRepFilletAPI_MakeFillet& mf, const std::vector<std::vector<int>>& before)
{
    std::vector<int> out;
    for (int c = 1; c <= mf.NbFaultyContours(); ++c) {
        const int ic = mf.FaultyContour(c);
        if (ic >= 1 && size_t(ic) < before.size()) out.insert(out.end(), before[size_t(ic)].begin(), before[size_t(ic)].end());
    }
    return out;
}

// The OCCT result back as one brep, checked by OCCT first.
std::unique_ptr<ON_Brep> back(const TopoDS_Shape& s, bool solid, std::string& why)
{
    if (s.IsNull()) {
        why = "no result";
        return nullptr;
    }
    if (!shapeValid(s)) {
        why = "OCCT's checker finds the result broken";
        return nullptr;
    }
    if (solid && !shapeClosedSolid(s)) {
        why = "the result is not closed";
        return nullptr;
    }
    auto breps = toBreps(s, why);
    if (breps.size() != 1) {
        if (why.empty()) why = breps.empty() ? "the result could not be brought back" : "the result came apart";
        return nullptr;
    }
    return std::move(breps[0]);
}

}  // namespace

OcctEdgeResult roundEdges(const ON_Brep& b, const std::vector<int>& edges, double size, bool chamfer, double)
{
    OcctEdgeResult r;
    try {
        std::vector<TopoDS_Edge> E;
        const TopoDS_Shape s = toShape(b, r.why, &E);
        if (s.IsNull() || E.size() != size_t(b.m_E.Count())) {
            if (r.why.empty()) r.why = "the object could not be handed to OCCT";
            return r;
        }
        for (int e : edges)
            if (e < 0 || e >= b.m_E.Count()) {
                r.why = "no such edge";
                return r;
            }
        const bool solid = b.IsSolid();
        if (chamfer) {
            BRepFilletAPI_MakeChamfer mc(s);
            for (int e : edges) mc.Add(size, E[size_t(e)]);
            mc.Build(stopRange());
            if (!mc.IsDone()) {
                r.failed = edges;
                r.why = "OCCT could not chamfer these edges with this distance";
                return r;
            }
            r.brep = back(mc.Shape(), solid, r.why);
        } else {
            BRepFilletAPI_MakeFillet mf(s);
            for (int e : edges) mf.Add(size, E[size_t(e)]);
            const auto before = contourEdges(mf, E, edges);
            mf.Build(stopRange());
            if (!mf.IsDone() && before.size() > 2) {
                // Several separate chains that OCCT could not round together (2026-11-21: three collar seams on one
                // cylinder failed together and each worked alone): round them one chain at a time, each on the shape
                // the one before made. An edge the earlier rounding did not touch is the same edge in the new shape.
                TopoDS_Shape cur = s;
                bool all = true;
                for (size_t ic = 1; ic < before.size() && all; ++ic) {
                    BRepFilletAPI_MakeFillet one(cur);
                    int added = 0;
                    for (int e : before[ic]) {
                        // The edge as it is in `cur`: the original if untouched, else what it became.
                        TopoDS_Edge found;
                        for (TopExp_Explorer ex(cur, TopAbs_EDGE); ex.More() && found.IsNull(); ex.Next())
                            if (ex.Current().IsSame(E[size_t(e)])) found = TopoDS::Edge(ex.Current());
                        if (found.IsNull()) continue;
                        one.Add(size, found);
                        ++added;
                    }
                    if (!added) continue;
                    one.Build(stopRange());
                    if (!one.IsDone()) {
                        all = false;
                        r.failed = before[ic];
                        break;
                    }
                    cur = one.Shape();
                }
                if (all) {
                    r.brep = back(cur, solid, r.why);
                    if (!r.brep) r.failed = edges;
                    return r;
                }
                r.why = "OCCT could not fillet these edges with this radius";
                return r;
            }
            if (!mf.IsDone()) {
                // The contours (chains of edges) it could not do, as our edges.
                r.failed = faultyEdges(mf, before);
                if (r.failed.empty()) r.failed = edges;
                r.why = "OCCT could not fillet these edges with this radius";
                return r;
            }
            r.brep = back(mf.Shape(), solid, r.why);
        }
        if (!r.brep) r.failed = edges;
    } catch (const Standard_Failure& e) {
        r.brep.reset();
        r.failed = edges;
        r.why = std::string("OCCT stopped: ") + (e.GetMessageString() ? e.GetMessageString() : "an error");
    } catch (...) {
        r.brep.reset();
        r.failed = edges;
        r.why = "OCCT stopped with an error";
    }
    return r;
}

namespace {

gp_Pnt pnt(const ON_3dPoint& p) { return gp_Pnt(p.x, p.y, p.z); }

// How far along edge `e` (from where the contour enters it, as a fraction of its length) the point nearest `p` lies.
// The contour's edges run along it as they are oriented in it (a reversed edge from its last parameter to its first).
double fractionAlong(const TopoDS_Edge& e, const ON_3dPoint& p)
{
    Standard_Real f = 0, l = 0;
    Handle(Geom_Curve) c = BRep_Tool::Curve(e, f, l);
    if (c.IsNull() || l <= f) return 0;
    double u = f;
    GeomAPI_ProjectPointOnCurve proj(pnt(p), c, f, l);
    if (proj.NbPoints() > 0) u = proj.LowerDistanceParameter();
    else u = c->Value(f).Distance(pnt(p)) <= c->Value(l).Distance(pnt(p)) ? f : l;
    u = std::clamp(u, double(f), double(l));
    BRepAdaptor_Curve a(e);
    const double total = GCPnts_AbscissaPoint::Length(a, f, l);
    if (total <= 0) return 0;
    double s = GCPnts_AbscissaPoint::Length(a, f, u) / total;
    if (e.Orientation() == TopAbs_REVERSED) s = 1 - s;
    return std::clamp(s, 0.0, 1.0);
}

double edgeLength(const TopoDS_Edge& e)
{
    Standard_Real f = 0, l = 0;
    if (BRep_Tool::Curve(e, f, l).IsNull()) return 0;
    BRepAdaptor_Curve a(e);
    return GCPnts_AbscissaPoint::Length(a, f, l);
}

// Each contour's (relative place along it, radius) pairs from the edges' points, sorted, one value per place, with
// values at both ends (a closed contour the same at both).
using Law = std::vector<std::pair<double, double>>;
Law contourLaw(const BRepFilletAPI_MakeFillet& mf, int ic, const std::vector<TopoDS_Edge>& E,
               const std::vector<EdgeShape>& shapes)
{
    Law law;
    const int n = mf.NbEdges(ic);
    std::vector<double> start(size_t(n) + 1, 0.0);
    for (int j = 1; j <= n; ++j) start[size_t(j)] = start[size_t(j) - 1] + edgeLength(mf.Edge(ic, j));
    const double total = start[size_t(n)];
    if (total <= 0) return law;
    for (const auto& sh : shapes) {
        if (sh.edge < 0 || size_t(sh.edge) >= E.size()) continue;
        for (int j = 1; j <= n; ++j) {
            const TopoDS_Edge& ej = mf.Edge(ic, j);
            if (!ej.IsSame(E[size_t(sh.edge)])) continue;
            const double len = start[size_t(j)] - start[size_t(j) - 1];
            for (const auto& [p, r] : sh.radii)
                law.emplace_back((start[size_t(j) - 1] + fractionAlong(ej, p) * len) / total, r);
        }
    }
    if (law.empty()) return law;
    std::sort(law.begin(), law.end());
    Law kept;
    for (const auto& q : law)
        if (kept.empty() || q.first - kept.back().first > 1e-6) kept.push_back(q);
        else kept.back().second = std::max(kept.back().second, q.second);  // the same place (a shared end): one value
    const bool closed = mf.Closed(ic);
    if (closed) {
        // Both ends are the same place: the value given at either, the other made the same.
        const bool at0 = kept.front().first < 1e-6, at1 = kept.back().first > 1 - 1e-6;
        if (at0 && !at1) kept.emplace_back(1.0, kept.front().second);
        else if (at1 && !at0) kept.insert(kept.begin(), {0.0, kept.back().second});
        else if (at0 && at1) kept.back().second = kept.front().second;
        else {
            // No point at the seam: the value there between the last and the first, around.
            const auto& a = kept.back();
            const auto& b = kept.front();
            const double span = (1 - a.first) + b.first;
            const double v = span > 0 ? a.second + (b.second - a.second) * (1 - a.first) / span : a.second;
            kept.insert(kept.begin(), {0.0, v});
            kept.emplace_back(1.0, v);
        }
    } else {
        if (kept.front().first > 1e-6) kept.insert(kept.begin(), {0.0, kept.front().second});
        if (kept.back().first < 1 - 1e-6) kept.emplace_back(1.0, kept.back().second);
    }
    kept.front().first = 0;
    kept.back().first = 1;
    return kept;
}

}  // namespace

OcctEdgeResult shapeEdges(const ON_Brep& b, const std::vector<EdgeShape>& shapes, bool chamfer, double)
{
    OcctEdgeResult r;
    std::vector<int> asked;
    for (const auto& sh : shapes) asked.push_back(sh.edge);
    try {
        std::vector<TopoDS_Edge> E;
        std::vector<TopoDS_Face> F;
        const TopoDS_Shape s = toShape(b, r.why, &E, &F);
        if (s.IsNull() || E.size() != size_t(b.m_E.Count()) || F.size() != size_t(b.m_F.Count())) {
            if (r.why.empty()) r.why = "the object could not be handed to OCCT";
            return r;
        }
        for (const auto& sh : shapes)
            if (sh.edge < 0 || sh.edge >= b.m_E.Count() || (chamfer && (sh.face < 0 || sh.face >= b.m_F.Count())) ||
                (!chamfer && sh.radii.empty())) {
                r.why = "no such edge";
                return r;
            }
        const bool solid = b.IsSolid();
        if (chamfer) {
            BRepFilletAPI_MakeChamfer mc(s);
            for (const auto& sh : shapes) {
                const TopoDS_Edge& e = E[size_t(sh.edge)];
                const TopoDS_Face& f = F[size_t(sh.face)];
                if (sh.angle > 0) mc.AddDA(sh.d1, sh.angle * M_PI / 180, e, f);
                else mc.Add(sh.d1, sh.d2, e, f);
            }
            mc.Build(stopRange());
            if (!mc.IsDone()) {
                r.failed = asked;
                r.why = "OCCT could not chamfer these edges with these distances";
                return r;
            }
            r.brep = back(mc.Shape(), solid, r.why);
        } else {
            // The contours (tangent chains) as OCCT makes them from these edges, each then added again with the radius law
            // through its points (by their place along the whole contour, 0-1) from the same first edge, so it is built
            // the same way round.
            BRepFilletAPI_MakeFillet probe(s);
            for (const auto& sh : shapes) probe.Add(E[size_t(sh.edge)]);
            BRepFilletAPI_MakeFillet mf(s);
            for (int ic = 1; ic <= probe.NbContours(); ++ic) {
                int seed = -1;
                for (const auto& sh : shapes)
                    if (probe.Contour(E[size_t(sh.edge)]) == ic) {
                        seed = sh.edge;
                        break;
                    }
                if (seed < 0) continue;
                const Law law = contourLaw(probe, ic, E, shapes);
                bool constant = law.size() >= 2;
                for (const auto& q : law) constant = constant && std::abs(q.second - law.front().second) < 1e-12;
                if (law.size() < 2) {
                    mf.Add(1.0, E[size_t(seed)]);
                } else if (constant) {
                    mf.Add(law.front().second, E[size_t(seed)]);
                } else if (probe.Closed(ic) && probe.NbEdges(ic) > 1) {
                    // A closed chain of several tangent edges: OCCT 7.9 passes over a radius law there (or stops when
                    // given one as a function), so nothing is made rather than one radius all round.
                    for (int k = 1; k <= probe.NbEdges(ic); ++k)
                        if (const int ours = ourEdge(E, asked, probe.Edge(ic, k)); ours >= 0) r.failed.push_back(ours);
                    if (r.failed.empty()) r.failed = asked;
                    r.why = "OCCT cannot vary the radius around a closed ring of several tangent edges: give the ring one "
                            "radius";
                    return r;
                } else {
                    TColgp_Array1OfPnt2d uandr(1, int(law.size()));
                    for (size_t k = 0; k < law.size(); ++k) uandr.SetValue(int(k) + 1, gp_Pnt2d(law[k].first, law[k].second));
                    mf.Add(uandr, E[size_t(seed)]);
                }
            }
            const auto before = contourEdges(mf, E, asked);
            mf.Build(stopRange());
            if (!mf.IsDone()) {
                r.failed = faultyEdges(mf, before);
                if (r.failed.empty()) r.failed = asked;
                r.why = "OCCT could not fillet these edges with these radii";
                return r;
            }
            r.brep = back(mf.Shape(), solid, r.why);
        }
        if (!r.brep) r.failed = asked;
    } catch (const Standard_Failure& e) {
        r.brep.reset();
        r.failed = asked;
        r.why = std::string("OCCT stopped: ") + (e.GetMessageString() ? e.GetMessageString() : "an error");
    } catch (...) {
        r.brep.reset();
        r.failed = asked;
        r.why = "OCCT stopped with an error";
    }
    return r;
}

// ---------------------------------------------------------------- card 75B: in a child process

namespace {

std::atomic<double>& secondsSetting()
{
    static std::atomic<double> s = [] {
        if (const char* e = std::getenv("DNURBS_OCCT_SECONDS"); e && *e) return std::atof(e);
        return 30.0;
    }();
    return s;
}

// The answer as bytes: ok flag, why, failed edges, then the brep (a 3dm buffer archive) when there is one.
std::string encode(const OcctEdgeResult& r)
{
    ON_Write3dmBufferArchive a(0, 0, ON_BinaryArchive::CurrentArchiveVersion(), ON::Version());
    bool ok = a.WriteInt(75) && a.WriteString(ON_String(r.why.c_str())) && a.WriteInt(int(r.failed.size()));
    for (int e : r.failed) ok = ok && a.WriteInt(e);
    ok = ok && a.WriteBool(r.brep != nullptr);
    if (r.brep) ok = ok && a.WriteObject(r.brep.get());
    if (!ok) return {};
    return std::string(static_cast<const char*>(a.Buffer()), a.SizeOfArchive());
}

bool decode(const std::string& bytes, OcctEdgeResult& r)
{
    ON_Read3dmBufferArchive a(bytes.size(), bytes.data(), false, ON_BinaryArchive::CurrentArchiveVersion(), ON::Version());
    int magic = 0, n = 0;
    ON_String why;
    if (!a.ReadInt(&magic) || magic != 75 || !a.ReadString(why) || !a.ReadInt(&n) || n < 0) return false;
    r.why = why.Array() ? why.Array() : "";
    r.failed.clear();
    for (int i = 0; i < n; ++i) {
        int e = -1;
        if (!a.ReadInt(&e)) return false;
        r.failed.push_back(e);
    }
    bool has = false;
    if (!a.ReadBool(&has)) return false;
    if (has) {
        ON_Object* o = nullptr;
        if (!a.ReadObject(&o) || !o) return false;
        ON_Brep* b = ON_Brep::Cast(o);
        if (!b) {
            delete o;
            return false;
        }
        r.brep.reset(b);
    }
    return true;
}

bool writeAll(int fd, const char* p, size_t left)
{
    while (left) {
        const ssize_t n = write(fd, p, left);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        p += n;
        left -= size_t(n);
    }
    return true;
}

// Card 77N: the processor time a child has used, in seconds; negative when it cannot be read.
double cpuSecondsOf(pid_t pid)
{
#ifdef __APPLE__
    proc_taskinfo t{};
    if (proc_pidinfo(pid, PROC_PIDTASKINFO, 0, &t, sizeof t) != int(sizeof t)) return -1;
    static const double tick = [] {
        mach_timebase_info_data_t b{};
        return mach_timebase_info(&b) == KERN_SUCCESS && b.denom ? 1e-9 * double(b.numer) / double(b.denom) : 1e-9;
    }();
    return tick * double(t.pti_total_user + t.pti_total_system);
#elif defined(__linux__)
    char path[64];
    std::snprintf(path, sizeof path, "/proc/%d/stat", int(pid));
    std::FILE* f = std::fopen(path, "r");
    if (!f) return -1;
    char line[1024] = {};
    const bool got = std::fgets(line, sizeof line, f) != nullptr;
    std::fclose(f);
    const char* p = got ? std::strrchr(line, ')') : nullptr;
    unsigned long user = 0, sys = 0;
    if (!p || std::sscanf(p + 1, " %*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %lu %lu", &user, &sys) != 2) return -1;
    return double(user + sys) / double(sysconf(_SC_CLK_TCK));
#elif defined(_WIN32)
    return winposix::cpuSeconds(pid);
#else
    (void)pid;
    return -1;
#endif
}

}  // namespace

void setChildSeconds(double seconds) { secondsSetting() = seconds; }
double childSeconds() { return secondsSetting(); }

namespace {
constexpr double kWallTimes = 2;

OcctEdgeResult answerOf(pid_t pid, int answer, const std::vector<int>& edges, double seconds);

OcctEdgeResult allFailed(const std::vector<int>& edges, const std::string& why)
{
    OcctEdgeResult r;
    r.failed = edges;
    r.why = why;
    return r;
}
}  // namespace

#ifdef _WIN32
// Windows has no fork: the work is told to a small program of its own beside this one (SophicfireEdgeWorker.exe,
// src/occt/EdgeWorker.cpp), which answers and ends. Without it (or with seconds <= 0): here, as before.
namespace {

struct EdgeRequest {
    const ON_Brep* brep = nullptr;
    bool shapes = false, chamfer = false;
    double size = 0, tol = 0;
    std::vector<int> edges;
    std::vector<EdgeShape> shaped;
};

std::string encodeRequest(const EdgeRequest& q)
{
    ON_Write3dmBufferArchive a(0, 0, ON_BinaryArchive::CurrentArchiveVersion(), ON::Version());
    bool ok = a.WriteInt(76) && a.WriteBool(q.shapes) && a.WriteBool(q.chamfer) && a.WriteDouble(q.size) && a.WriteDouble(q.tol) &&
              a.WriteInt(int(q.edges.size()));
    for (int e : q.edges) ok = ok && a.WriteInt(e);
    ok = ok && a.WriteInt(int(q.shaped.size()));
    for (const EdgeShape& s : q.shaped) {
        ok = ok && a.WriteInt(s.edge) && a.WriteInt(s.face) && a.WriteDouble(s.d1) && a.WriteDouble(s.d2) && a.WriteDouble(s.angle) &&
             a.WriteInt(int(s.radii.size()));
        for (const auto& [at, radius] : s.radii) ok = ok && a.WritePoint(at) && a.WriteDouble(radius);
    }
    ok = ok && a.WriteObject(q.brep);
    return ok ? std::string(static_cast<const char*>(a.Buffer()), a.SizeOfArchive()) : std::string();
}

OcctEdgeResult answerRequest(const std::string& bytes)
{
    OcctEdgeResult bad;
    bad.why = "OCCT's process could not read what was asked";
    ON_Read3dmBufferArchive a(bytes.size(), bytes.data(), false, ON_BinaryArchive::CurrentArchiveVersion(), ON::Version());
    int magic = 0, n = 0;
    bool shapes = false, chamfer = false;
    double size = 0, tol = 0;
    if (!a.ReadInt(&magic) || magic != 76 || !a.ReadBool(&shapes) || !a.ReadBool(&chamfer) || !a.ReadDouble(&size) || !a.ReadDouble(&tol) ||
        !a.ReadInt(&n) || n < 0)
        return bad;
    std::vector<int> edges;
    for (int i = 0; i < n; ++i) {
        int e = -1;
        if (!a.ReadInt(&e)) return bad;
        edges.push_back(e);
    }
    if (!a.ReadInt(&n) || n < 0) return bad;
    std::vector<EdgeShape> shaped;
    for (int i = 0; i < n; ++i) {
        EdgeShape s;
        int m = 0;
        if (!a.ReadInt(&s.edge) || !a.ReadInt(&s.face) || !a.ReadDouble(&s.d1) || !a.ReadDouble(&s.d2) || !a.ReadDouble(&s.angle) ||
            !a.ReadInt(&m) || m < 0)
            return bad;
        for (int k = 0; k < m; ++k) {
            ON_3dPoint at;
            double radius = 0;
            if (!a.ReadPoint(at) || !a.ReadDouble(&radius)) return bad;
            s.radii.emplace_back(at, radius);
        }
        shaped.push_back(std::move(s));
    }
    ON_Object* o = nullptr;
    if (!a.ReadObject(&o) || !o) return bad;
    const std::unique_ptr<ON_Object> keep(o);
    const ON_Brep* b = ON_Brep::Cast(o);
    if (!b) return bad;
    return shapes ? dn::occt::shapeEdges(*b, shaped, chamfer, tol) : dn::occt::roundEdges(*b, edges, size, chamfer, tol);
}

std::string workerProgram()
{
    static const std::string p = [] {
        const std::string file = winposix::selfFolder() + "\\SophicfireEdgeWorker.exe";
        std::error_code ec;
        return std::filesystem::exists(std::filesystem::u8path(file), ec) ? file : std::string();
    }();
    return p;
}

OcctEdgeResult inWorker(const EdgeRequest& q, const std::function<OcctEdgeResult()>& here, double seconds)
{
    const std::string program = workerProgram();
    const std::string bytes = seconds > 0 && !program.empty() ? encodeRequest(q) : std::string();
    int in[2], out[2];
    if (bytes.empty() || pipe(in) != 0) return here();
    if (pipe(out) != 0) {
        close(in[0]);
        close(in[1]);
        return here();
    }
    const int files[5] = {in[0], out[1], -1, -1, -1};
    pid_t pid = 0;
    std::string why;
    const int rc = winposix::spawnProcess(&pid, {program}, files, {}, why);
    close(in[0]);
    close(out[1]);
    if (rc != 0) {
        close(in[1]);
        close(out[0]);
        return here();
    }
    const uint64_t size = bytes.size();
    if (writeAll(in[1], reinterpret_cast<const char*>(&size), sizeof size)) writeAll(in[1], bytes.data(), bytes.size());
    close(in[1]);
    return answerOf(pid, out[0], q.edges, seconds);
}

}  // namespace

int edgeWorkerMain(std::FILE* in, std::FILE* out)
{
    auto readExactly = [in](void* to, size_t n) { return std::fread(to, 1, n, in) == n; };
    uint64_t size = 0;
    if (!readExactly(&size, sizeof size) || size > (uint64_t(1) << 34)) return 2;
    std::string bytes(size_t(size), '\0');
    if (!readExactly(bytes.data(), bytes.size())) return 2;
    const std::string answer = encode(answerRequest(bytes));
    const uint64_t n = answer.size();
    if (std::fwrite(&n, 1, sizeof n, out) != sizeof n || std::fwrite(answer.data(), 1, answer.size(), out) != answer.size()) return 3;
    return std::fflush(out) == 0 ? 0 : 3;
}

OcctEdgeResult inChild(const std::function<OcctEdgeResult()>& work, const std::vector<int>&, double) { return work(); }
#else

OcctEdgeResult inChild(const std::function<OcctEdgeResult()>& work, const std::vector<int>& edges, double seconds)
{
    if (seconds <= 0) return work();
    int fd[2];
    if (pipe(fd) != 0) return work();  // no pipe: as before, here
    std::fflush(stdout);
    std::fflush(stderr);
    const pid_t pid = fork();
    if (pid < 0) {
        close(fd[0]);
        close(fd[1]);
        return work();
    }
    if (pid == 0) {
        // The child: OCCT's work, its answer down the pipe, then gone without running anything of the parent's (no
        // atexit, no static destructors). A crash or a hang here is only this process's.
        close(fd[0]);
        signal(SIGPIPE, SIG_IGN);
        alarm(unsigned(std::ceil(kWallTimes * seconds)) + 5);  // in case the parent is gone
        std::string bytes;
        try {
            bytes = encode(work());
        } catch (...) {
            bytes.clear();
        }
        const uint64_t size = bytes.size();
        const bool ok = writeAll(fd[1], reinterpret_cast<const char*>(&size), sizeof size) && writeAll(fd[1], bytes.data(), bytes.size());
        close(fd[1]);
        _exit(ok ? 0 : 3);
    }
    close(fd[1]);
    fcntl(fd[0], F_SETFL, fcntl(fd[0], F_GETFL) | O_NONBLOCK);
    return answerOf(pid, fd[0], edges, seconds);
}
#endif

namespace {
// What the child `pid` writes to `answer` (closed here), waited for at most as long as it may take.
OcctEdgeResult answerOf(pid_t pid, int answer, const std::vector<int>& edges, double seconds)
{
    auto failed = [&](const std::string& why) { return allFailed(edges, why); };
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::milliseconds(long(seconds * 1000));
    // Card 77N: the limit is on the work, not on the clock: on a busy machine a child that had hardly run (or one that
    // crashed, held by the system while it writes its crash report) was taken for a hang and its answer thrown away. Past
    // the limit it goes on while it has used less than that much processor time, up to kWallTimes the limit.
    const auto latest = Clock::now() + std::chrono::milliseconds(long(kWallTimes * seconds * 1000));
    std::string all;
    std::string stopped;
    char buf[65536];
    for (;;) {
        if (dn::interrupted()) {
            stopped = "stopped (the work's time limit or Stop)";
            break;
        }
        const auto now = Clock::now();
        if (now >= latest || (now >= deadline && !(cpuSecondsOf(pid) >= 0 && cpuSecondsOf(pid) < 0.9 * seconds))) {
            char t[64];
            std::snprintf(t, sizeof t, "%g", seconds);
            stopped = std::string("OCCT took longer than ") + t + " s and was stopped";
            break;
        }
        pollfd p{answer, POLLIN, 0};
        const int wait = int(std::clamp<long>(std::chrono::duration_cast<std::chrono::milliseconds>((now < deadline ? deadline : latest) - now).count() + 1, 1, 50));
        const int n = poll(&p, 1, wait);
        if (n < 0 && errno != EINTR) break;
        if (n <= 0) continue;
        const ssize_t got = read(answer, buf, sizeof buf);
        if (got > 0) {
            all.append(buf, size_t(got));
            continue;
        }
        if (got == 0) break;  // the child closed its end (finished or died)
        if (errno != EAGAIN && errno != EINTR) break;
    }
    close(answer);
    int status = 0;
    if (!stopped.empty()) kill(pid, SIGKILL);
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    if (!stopped.empty()) return failed(stopped);
    if (WIFSIGNALED(status)) {
        const int sig = WTERMSIG(status);
        const char* name = sig == SIGSEGV ? "a segmentation fault" : sig == SIGBUS ? "a bus error" : sig == SIGABRT ? "an abort" : nullptr;
        return failed(std::string("OCCT crashed (") + (name ? name : "signal " + std::to_string(sig)) + "); Sophicfire went on without it");
    }
    uint64_t size = 0;
    if (all.size() < sizeof size) return failed("OCCT's process gave no answer");
    std::memcpy(&size, all.data(), sizeof size);
    if (all.size() != sizeof size + size) return failed("OCCT's process gave a broken answer");
    OcctEdgeResult r;
    if (!decode(all.substr(sizeof size), r)) return failed("OCCT's answer could not be read");
    return r;
}
}  // namespace

void installEdgeRounding()
{
    setOcctEdgeRounding([](const ON_Brep& b, const std::vector<int>& edges, double size, bool chamfer, double tol) {
        auto work = [&] { return dn::occt::roundEdges(b, edges, size, chamfer, tol); };
#ifdef _WIN32
        return inWorker({&b, false, chamfer, size, tol, edges, {}}, work, childSeconds());
#else
        return inChild(work, edges, childSeconds());
#endif
    });
    setOcctEdgeShaping([](const ON_Brep& b, const std::vector<EdgeShape>& shapes, bool chamfer, double tol) {
        std::vector<int> edges;
        for (const EdgeShape& e : shapes) edges.push_back(e.edge);
        auto work = [&] { return dn::occt::shapeEdges(b, shapes, chamfer, tol); };
#ifdef _WIN32
        return inWorker({&b, true, chamfer, 0, tol, edges, shapes}, work, childSeconds());
#else
        return inChild(work, edges, childSeconds());
#endif
    });
}

}  // namespace dn::occt
