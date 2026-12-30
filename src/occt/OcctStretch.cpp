// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "OcctStretch.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepTools.hxx>
#include <BRepTools_ReShape.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <ShapeAnalysis_CanonicalRecognition.hxx>
#include <ShapeFix_Face.hxx>
#include <ShapeFix_Shape.hxx>
#include <TopoDS_Wire.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <ShapeFix_Solid.hxx>
#include <TopoDS_Shell.hxx>
#include <algorithm>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <Standard_Failure.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Ax2.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>

#include <BinTools.hxx>

#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>

#ifndef _WIN32
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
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

// One shape against another, stopped when the time is up (the builders' two-shape constructors cannot be). Not done: `why`
// says so then.
template <class Builder>
bool builtInTime(Builder& f, std::string& why)
{
    f.Build(stopRange());
    if (dn::interrupted()) {
        why = "OCCT's Boolean was stopped: the time was up.";
        return false;
    }
    return f.IsDone();
}
template <class Builder>
bool builtInTime(Builder& f, const TopoDS_Shape& a, const TopoDS_Shape& b, std::string& why)
{
    TopTools_ListOfShape args, tools;
    args.Append(a), tools.Append(b);
    f.SetArguments(args), f.SetTools(tools);
    return builtInTime(f, why);
}

gp_Pnt P(const ON_3dPoint& p) { return gp_Pnt(p.x, p.y, p.z); }
gp_Dir D(const ON_3dVector& v) { return gp_Dir(v.x, v.y, v.z); }

// The faces of `s` lying in the plane (the cut's section).
std::vector<TopoDS_Face> facesOn(const TopoDS_Shape& s, const ON_Plane& pl, double tol)
{
    std::vector<TopoDS_Face> out;
    const gp_Dir n = D(pl.zaxis);
    for (TopExp_Explorer fx(s, TopAbs_FACE); fx.More(); fx.Next()) {
        const TopoDS_Face f = TopoDS::Face(fx.Current());
        BRepAdaptor_Surface a(f);
        if (a.GetType() != GeomAbs_Plane) continue;
        const gp_Pln p = a.Plane();
        if (!p.Axis().Direction().IsParallel(n, 1e-7)) continue;
        if (std::abs(gp_Vec(P(pl.origin), p.Location()).Dot(gp_Vec(n))) > 10 * tol) continue;
        out.push_back(f);
    }
    return out;
}

double area(const TopoDS_Face& f)
{
    GProp_GProps g;
    BRepGProp::SurfaceProperties(f, g);
    return g.Mass();
}

// Batch 32A (docs/commands/ai_native_features.md): faces that are cylinders in a B-spline's clothes (a fillet's round
// brought from openNURBS, the piece swept across the gap) put on a true cylinder, so the faces of one round, cut where
// the solid was stretched, lie in one surface and are merged again (a pushed top left each round in three faces). Faces
// with holes, or whose new face cannot be made, stay as they were.
TopoDS_Shape onCylinders(const TopoDS_Shape& s, double tol)
{
    Handle(BRepTools_ReShape) re = new BRepTools_ReShape;
    std::vector<std::pair<gp_Cylinder, Handle(Geom_CylindricalSurface)>> shared;
    bool any = false;
    for (TopExp_Explorer x(s, TopAbs_FACE); x.More(); x.Next()) {
        const TopoDS_Face f = TopoDS::Face(x.Current());
        BRepAdaptor_Surface a(f);
        if (a.GetType() == GeomAbs_Plane || a.GetType() == GeomAbs_Cylinder) continue;
        int wires = 0;
        for (TopExp_Explorer w(f, TopAbs_WIRE); w.More(); w.Next()) ++wires;
        if (wires != 1) continue;
        ShapeAnalysis_CanonicalRecognition rec(f);
        gp_Cylinder cyl;
        if (!rec.IsCylinder(tol, cyl)) continue;
        // Pieces of one round share one surface (the same axis and radius): only then are they merged as one.
        Handle(Geom_CylindricalSurface) surface;
        for (const auto& [c, h] : shared) {
            const gp_Lin a(c.Axis()), b(cyl.Axis());
            if (std::abs(c.Radius() - cyl.Radius()) <= tol && c.Axis().Direction().IsParallel(cyl.Axis().Direction(), 1e-6) &&
                a.Distance(b.Location()) <= tol) {
                surface = h;
                cyl = c;
                break;
            }
        }
        if (surface.IsNull()) {
            surface = new Geom_CylindricalSurface(cyl);
            shared.emplace_back(cyl, surface);
        }
        TopoDS_Face ff = f;
        ff.Orientation(TopAbs_FORWARD);
        BRepBuilderAPI_MakeFace mf(surface, BRepTools::OuterWire(ff));
        if (!mf.IsDone()) continue;
        ShapeFix_Face fix(mf.Face());
        fix.Perform();
        TopoDS_Face nf = fix.Face();
        // Facing the way the old face did (both taken forward): compare the normals at the old face's middle.
        double u0, u1, v0, v1;
        BRepTools::UVBounds(ff, u0, u1, v0, v1);
        BRepGProp_Face oldF(ff);
        gp_Pnt p;
        gp_Vec nOld, nNew;
        oldF.Normal(0.5 * (u0 + u1), 0.5 * (v0 + v1), p, nOld);
        double nu0, nu1, nv0, nv1;
        BRepTools::UVBounds(nf, nu0, nu1, nv0, nv1);
        BRepGProp_Face newF(nf);
        gp_Pnt q;
        newF.Normal(0.5 * (nu0 + nu1), 0.5 * (nv0 + nv1), q, nNew);
        // The cylinder's normal at the old face's middle, from its axis.
        const gp_Vec radial = gp_Vec(cyl.Axis().Location(), p) - gp_Vec(cyl.Axis().Direction()) * gp_Vec(cyl.Axis().Location(), p).Dot(gp_Vec(cyl.Axis().Direction()));
        const bool newOut = nNew.Dot(gp_Vec(cyl.Axis().Location(), q) - gp_Vec(cyl.Axis().Direction()) * gp_Vec(cyl.Axis().Location(), q).Dot(gp_Vec(cyl.Axis().Direction()))) > 0;
        const bool oldOut = nOld.Dot(radial) > 0;
        if (newOut != oldOut) nf.Reverse();
        nf.Orientation(f.Orientation() == TopAbs_REVERSED ? TopAbs::Reverse(nf.Orientation()) : nf.Orientation());
        re->Replace(f, nf);
        any = true;
    }
    if (!any) return s;
    ShapeFix_Shape fix(re->Apply(s));
    fix.Perform();
    return fix.Shape();
}

// The one solid of a shape, merged where faces now lie in one surface.
TopoDS_Shape unified(const TopoDS_Shape& s)
{
    ShapeUpgrade_UnifySameDomain u(s, Standard_True, Standard_True, Standard_False);
    u.Build();
    return u.Shape();
}

// The same after a Boolean, where it must not be able to take the app with it. UnifySameDomain cannot be stopped (no
// progress range, no time limit), and on a split line cut into an S-bent pipe (2026-12-23, a form language's groove) it
// never came back: 766 of 766 samples in IntUnifyFaces, its memory growing until the process was killed at 129 GB. So
// after a Boolean it runs in a child process: for at most kUnifySeconds of processor time (four times that on the clock,
// on a busy machine), kUnifyBytes of memory of its own, and no longer than the work's own time limit. A child stopped,
// crashed or without an answer leaves the Boolean's result as it is: valid, the faces the Boolean split still split.
const double kUnifySeconds = 8;
const double kUnifyBytes = 2.0 * 1024 * 1024 * 1024;

#ifndef _WIN32
// The processor seconds a child has used and the memory that is its own (what it wrote since the fork); false when
// they cannot be read (then only the clock limits it).
bool childUse(pid_t pid, double& seconds, double& bytes)
{
#ifdef __APPLE__
    proc_taskinfo t{};
    rusage_info_v2 ri{};
    if (proc_pidinfo(pid, PROC_PIDTASKINFO, 0, &t, sizeof t) != int(sizeof t)) return false;
    if (proc_pid_rusage(pid, RUSAGE_INFO_V2, reinterpret_cast<rusage_info_t*>(&ri)) != 0) return false;
    static const double tick = [] {
        mach_timebase_info_data_t b{};
        return mach_timebase_info(&b) == KERN_SUCCESS && b.denom ? 1e-9 * double(b.numer) / double(b.denom) : 1e-9;
    }();
    seconds = tick * double(t.pti_total_user + t.pti_total_system);
    bytes = double(ri.ri_phys_footprint);
    return true;
#elif defined(__linux__)
    char line[1024] = {};
    std::FILE* f = std::fopen(("/proc/" + std::to_string(pid) + "/stat").c_str(), "r");
    if (!f) return false;
    const bool got = std::fgets(line, sizeof line, f) != nullptr;
    std::fclose(f);
    const char* p = got ? std::strrchr(line, ')') : nullptr;
    unsigned long user = 0, sys = 0;
    if (!p || std::sscanf(p + 1, " %*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %lu %lu", &user, &sys) != 2) return false;
    f = std::fopen(("/proc/" + std::to_string(pid) + "/smaps_rollup").c_str(), "r");
    if (!f) return false;
    double kb = -1;
    while (kb < 0 && std::fgets(line, sizeof line, f))
        if (std::sscanf(line, "Private_Dirty: %lf kB", &kb) != 1) kb = -1;
    std::fclose(f);
    if (kb < 0) return false;
    seconds = double(user + sys) / double(sysconf(_SC_CLK_TCK));
    bytes = kb * 1024;
    return true;
#else
    (void)pid, (void)seconds, (void)bytes;
    return false;
#endif
}

bool writeAllTo(int fd, const char* p, size_t left)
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
#endif

TopoDS_Shape unifiedInTime(const TopoDS_Shape& s)
{
#ifdef _WIN32
    return unified(s);
#else
    int fd[2];
    if (pipe(fd) != 0) return unified(s);  // no pipe: as before, here
    std::fflush(stdout);
    std::fflush(stderr);
    const pid_t pid = fork();
    if (pid < 0) {
        close(fd[0]);
        close(fd[1]);
        return unified(s);
    }
    if (pid == 0) {
        // The child: the merging, its answer down the pipe, then gone without running anything of the parent's.
        close(fd[0]);
        signal(SIGPIPE, SIG_IGN);
        alarm(unsigned(4 * kUnifySeconds) + 5);  // in case the parent is gone
        std::string bytes;
        try {
            std::ostringstream os(std::ios::binary);
            BinTools::Write(unified(s), os);
            bytes = os.str();
        } catch (...) {
            bytes.clear();
        }
        const uint64_t size = bytes.size();
        const bool ok = writeAllTo(fd[1], reinterpret_cast<const char*>(&size), sizeof size) && writeAllTo(fd[1], bytes.data(), bytes.size());
        close(fd[1]);
        _exit(ok ? 0 : 3);
    }
    close(fd[1]);
    fcntl(fd[0], F_SETFL, fcntl(fd[0], F_GETFL) | O_NONBLOCK);
    using Clock = std::chrono::steady_clock;
    const auto latest = Clock::now() + std::chrono::milliseconds(long(4 * kUnifySeconds * 1000));
    std::string all;
    bool stopped = false, ended = false;
    char buf[65536];
    while (!ended) {
        double used = 0, own = 0;
        if (dn::interrupted() || Clock::now() >= latest || (childUse(pid, used, own) && (used >= kUnifySeconds || own >= kUnifyBytes))) {
            stopped = true;
            break;
        }
        pollfd p{fd[0], POLLIN, 0};
        const int n = poll(&p, 1, 50);
        if (n < 0 && errno != EINTR) break;
        if (n <= 0) continue;
        const ssize_t got = read(fd[0], buf, sizeof buf);
        if (got > 0) all.append(buf, size_t(got));
        else if (got == 0) ended = true;
        else if (errno != EAGAIN && errno != EINTR) break;
    }
    close(fd[0]);
    if (!ended) kill(pid, SIGKILL);  // this call's own child, by its id
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    uint64_t size = 0;
    if (!stopped && ended && all.size() > sizeof size) {
        std::memcpy(&size, all.data(), sizeof size);
        if (all.size() == sizeof size + size) {
            try {
                std::istringstream is(all.substr(sizeof size), std::ios::binary);
                TopoDS_Shape out;
                BinTools::Read(out, is);
                if (!out.IsNull()) return out;
            } catch (...) {
            }
        }
    }
    return s;
#endif
}

}  // namespace

MoveFacesResult stretchSolid(const ON_Brep& b, const ON_Plane& cut, double distance, double tol)
{
    // No general Boolean (a fuse of the pieces took over a second on a filleted box): the solid is split by the plane
    // (and, pushed in, by a second plane `distance` below it), the pieces' faces off the planes are kept, the upper ones
    // moved, the gap's sides made by sweeping the section's edges, and all of it sewn into one solid again.
    MoveFacesResult r;
    try {
        const TopoDS_Shape s = toShape(b, r.why);
        if (s.IsNull()) {
            if (r.why.empty()) r.why = "The solid could not be handed to OCCT.";
            return r;
        }
        Bnd_Box box;
        BRepBndLib::Add(s, box);
        const double size = 2 * std::sqrt(box.SquareExtent()) + 2 * std::abs(distance) + 1;
        const gp_Dir n = D(cut.zaxis);
        auto planeFace = [&](double offset) {
            return BRepBuilderAPI_MakeFace(gp_Pln(P(cut.origin + offset * cut.zaxis), n), -size, size, -size, size).Face();
        };
        TopTools_ListOfShape args, tools;
        args.Append(s);
        tools.Append(planeFace(0));
        if (distance < 0) tools.Append(planeFace(distance));
        BRepAlgoAPI_Splitter split;
        split.SetArguments(args);
        split.SetTools(tools);
        split.Build();
        if (!split.IsDone()) {
            r.why = "The solid could not be cut below the faces.";
            return r;
        }
        // Each piece by where its middle lies along the normal: above the cut, in the slab taken away, or below.
        const double low = std::min(0.0, distance);
        std::vector<TopoDS_Shape> above, below;
        for (TopExp_Explorer x(split.Shape(), TopAbs_SOLID); x.More(); x.Next()) {
            GProp_GProps g;
            BRepGProp::VolumeProperties(x.Current(), g);
            const gp_Pnt c = g.CentreOfMass();
            const double h = gp_Vec(P(cut.origin), c).Dot(gp_Vec(n));
            if (h > 0) above.push_back(x.Current());
            else if (h < low) below.push_back(x.Current());
        }
        if (above.empty() || below.empty()) {
            r.why = "The solid could not be cut below the faces.";
            return r;
        }
        gp_Trsf move;
        const ON_3dVector v = distance * cut.zaxis;
        move.SetTranslation(gp_Vec(v.x, v.y, v.z));
        BRepBuilderAPI_Sewing sew(std::max(tol, 1e-6));
        double sectionArea = 0;
        ON_Plane at = cut;
        for (const TopoDS_Shape& piece : above) {
            for (const TopoDS_Face& f : facesOn(piece, cut, tol)) {
                sectionArea += area(f);
                // The gap's sides: the section's edges swept along the move (pushed out only).
                if (distance > 0)
                    for (TopExp_Explorer ex(f, TopAbs_EDGE); ex.More(); ex.Next())
                        sew.Add(BRepPrimAPI_MakePrism(ex.Current(), gp_Vec(v.x, v.y, v.z)).Shape());
            }
            const TopoDS_Shape moved = BRepBuilderAPI_Transform(piece, move, Standard_True).Shape();
            at.SetOrigin(cut.origin + v);
            const auto onCut = facesOn(moved, at, tol);
            for (TopExp_Explorer fx(moved, TopAbs_FACE); fx.More(); fx.Next())
                if (std::find_if(onCut.begin(), onCut.end(), [&](const TopoDS_Face& f) { return f.IsSame(fx.Current()); }) == onCut.end())
                    sew.Add(fx.Current());
        }
        at.SetOrigin(cut.origin + std::min(0.0, distance) * cut.zaxis);
        for (const TopoDS_Shape& piece : below) {
            const auto onCut = facesOn(piece, at, tol);
            for (TopExp_Explorer fx(piece, TopAbs_FACE); fx.More(); fx.Next())
                if (std::find_if(onCut.begin(), onCut.end(), [&](const TopoDS_Face& f) { return f.IsSame(fx.Current()); }) == onCut.end())
                    sew.Add(fx.Current());
        }
        sew.Perform();
        TopoDS_Shape sewn = sew.SewedShape();
        TopoDS_Shell shell;
        int shells = 0;
        for (TopExp_Explorer x(sewn, TopAbs_SHELL); x.More(); x.Next()) shell = TopoDS::Shell(x.Current()), ++shells;
        if (shells != 1) {
            r.why = "The stretched solid did not close up.";
            return r;
        }
        BRepBuilderAPI_MakeSolid ms(shell);
        ShapeFix_Solid fixSolid;
        fixSolid.Init(ms.Solid());
        fixSolid.Perform();
        TopoDS_Shape out = unified(fixSolid.Solid());
        // Batch 32A: with split rounds put back on true cylinders and merged, when that keeps one valid solid of the
        // same volume.
        try {
            const TopoDS_Shape merged = unified(onCylinders(out, std::max(tol, 1e-6)));
            int n = 0;
            for (TopExp_Explorer x(merged, TopAbs_SOLID); x.More(); x.Next()) ++n;
            if (n == 1 && shapeValid(merged) && shapeClosedSolid(merged) && shapeFaceCount(merged) < shapeFaceCount(out) &&
                std::abs(shapeVolume(merged) - shapeVolume(out)) <= 1e-6 * std::max(shapeVolume(out), 1.0))
                out = merged;
        } catch (const Standard_Failure&) {
        }
        int solids = 0;
        for (TopExp_Explorer x(out, TopAbs_SOLID); x.More(); x.Next()) ++solids;
        if (solids != 1 || !shapeValid(out) || !shapeClosedSolid(out)) {
            r.why = "The stretched solid did not come out as one valid solid.";
            return r;
        }
        // Straight sides between the cut and where it went: the volume changed by the section times the distance.
        const double before = shapeVolume(s), after = shapeVolume(out), expected = before + sectionArea * distance;
        if (!(after > 0) || std::abs(after - expected) > 0.02 * std::abs(sectionArea * distance) + 1e-5 * std::max(before, 1e-9)) {
            r.why = distance < 0 ? "Pushed in that far, the face would pass where the solid is not straight-sided."
                                 : "The solid is not straight-sided where it would be stretched.";
            return r;
        }
        std::string why;
        auto breps = toBreps(out, why);
        if (breps.size() != 1 || !breps[0]->IsValid() || !breps[0]->IsSolid()) {
            r.why = why.empty() ? "The stretched solid could not be brought back." : why;
            return r;
        }
        r.brep = std::move(breps[0]);
    } catch (const Standard_Failure& e) {
        r.brep.reset();
        r.why = std::string("OCCT could not stretch the solid: ") + e.GetMessageString();
    } catch (...) {
        r.brep.reset();
        r.why = "OCCT could not stretch the solid.";
    }
    return r;
}

std::vector<std::unique_ptr<ON_Brep>> booleanSolids(const ON_Brep& a, const ON_Brep& b, DirectBooleanOp op, double,
                                                    std::string& why)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    try {
        const TopoDS_Shape sa = toShape(a, why), sb = toShape(b, why);
        if (sa.IsNull() || sb.IsNull()) return out;
        TopoDS_Shape r;
        if (op == DirectBooleanOp::Union) {
            BRepAlgoAPI_Fuse f;
            if (!builtInTime(f, sa, sb, why)) return out;
            r = unifiedInTime(f.Shape());
        } else if (op == DirectBooleanOp::Difference) {
            BRepAlgoAPI_Cut c;
            if (!builtInTime(c, sa, sb, why)) return out;
            r = unifiedInTime(c.Shape());
        } else {
            BRepAlgoAPI_Common c;
            if (!builtInTime(c, sa, sb, why)) return out;
            r = c.Shape();
        }
        bool any = false;
        for (TopExp_Explorer x(r, TopAbs_SOLID); x.More(); x.Next()) any = true;
        if (!any) return out;  // nothing in common (or nothing left)
        if (!shapeValid(r)) {
            why = "OCCT's Boolean result is not valid.";
            return out;
        }
        out = toBreps(r, why);
    } catch (const Standard_Failure& e) {
        out.clear();
        why = std::string("OCCT Boolean failed: ") + e.GetMessageString();
    } catch (...) {
        out.clear();
        why = "OCCT Boolean failed.";
    }
    return out;
}

// Card 47E: many solids fused in one general fuse (a fuzzy value of the tolerance for parts touching along faces and
// tangent at points), faces in one surface merged, each solid of the result out.
std::vector<std::unique_ptr<ON_Brep>> fuseMany(const std::vector<const ON_Brep*>& solids, double tol, std::string& why)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    try {
        TopTools_ListOfShape args, tools;
        for (size_t i = 0; i < solids.size(); ++i) {
            const TopoDS_Shape s = toShape(*solids[i], why);
            if (s.IsNull()) return out;
            (i == 0 ? args : tools).Append(s);
        }
        TopoDS_Shape r;
        if (tools.IsEmpty()) r = args.First();
        else {
            BRepAlgoAPI_Fuse f;
            f.SetArguments(args);
            f.SetTools(tools);
            f.SetFuzzyValue(std::max(tol * 0.1, 1e-7));
            f.SetRunParallel(Standard_True);
            if (!builtInTime(f, why)) {
                if (why.empty()) why = "OCCT's fuse failed.";
                return out;
            }
            r = unifiedInTime(f.Shape());
        }
        if (!shapeValid(r)) {
            why = "OCCT's fuse made an invalid result.";
            return out;
        }
        out = toBreps(r, why);
    } catch (const Standard_Failure& e) {
        out.clear();
        why = std::string("OCCT's fuse failed: ") + e.GetMessageString();
    } catch (...) {
        out.clear();
        why = "OCCT's fuse failed.";
    }
    return out;
}

// DrawCut follow-up 2: the body against all the tools in one general-fuse run (parallel), not one tool after another.
// DNURBS_CUT_TIMING set: each step's time on stderr.
std::vector<std::unique_ptr<ON_Brep>> cutMany(const ON_Brep& body, const std::vector<const ON_Brep*>& tools, DirectBooleanOp op, double tol,
                                              std::string& why)
{
    std::vector<std::unique_ptr<ON_Brep>> out;
    if (op == DirectBooleanOp::Intersection) {
        why = "Intersection with many tools is not done at once";
        return out;
    }
    const bool timing = std::getenv("DNURBS_CUT_TIMING") != nullptr;
    auto t0 = std::chrono::steady_clock::now();
    auto lap = [&](const char* what) {
        if (!timing) return;
        const auto now = std::chrono::steady_clock::now();
        std::fprintf(stderr, "    cutMany %s %.0f ms\n", what, std::chrono::duration<double, std::milli>(now - t0).count());
        t0 = now;
    };
    try {
        TopTools_ListOfShape args, ts;
        const TopoDS_Shape b = toShape(body, why);
        if (b.IsNull()) return out;
        args.Append(b);
        for (const ON_Brep* t : tools) {
            const TopoDS_Shape s = toShape(*t, why);
            if (s.IsNull()) return out;
            ts.Append(s);
        }
        lap("to OCCT");
        TopoDS_Shape r;
        if (op == DirectBooleanOp::Union) {
            BRepAlgoAPI_Fuse f;
            f.SetArguments(args);
            f.SetTools(ts);
            f.SetRunParallel(Standard_True);
            f.SetUseOBB(Standard_True);
            if (!builtInTime(f, why)) {
                if (why.empty()) why = "OCCT's fuse failed.";
                return out;
            }
            r = f.Shape();
        } else {
            BRepAlgoAPI_Cut c;
            c.SetArguments(args);
            c.SetTools(ts);
            c.SetRunParallel(Standard_True);
            c.SetUseOBB(Standard_True);
            if (!builtInTime(c, why)) {
                if (why.empty()) why = "OCCT's cut failed.";
                return out;
            }
            r = c.Shape();
        }
        lap("boolean");
        r = unifiedInTime(r);
        lap("unify");
        bool any = false;
        for (TopExp_Explorer x(r, TopAbs_SOLID); x.More(); x.Next()) any = true;
        if (!any) {
            why = "nothing is left";
            return out;
        }
        if (!shapeValid(r)) {
            why = "OCCT's Boolean result is not valid.";
            return out;
        }
        lap("check");
        out = toBreps(r, why);
        lap("back");
    } catch (const Standard_Failure& e) {
        out.clear();
        why = std::string("OCCT's Boolean failed: ") + e.GetMessageString();
    } catch (...) {
        out.clear();
        why = "OCCT's Boolean failed.";
    }
    return out;
}

void installDirectEdit()
{
    setFaceStretching(&stretchSolid);
    setSolidBooleaning(&booleanSolids);
    setSolidsFusing(&fuseMany);   // card 47E
    setSolidsCutting(&cutMany);  // DrawCut follow-up 2
}

}  // namespace dn::occt
