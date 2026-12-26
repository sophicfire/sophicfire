// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 60B: the ladder's measuring, checking and OCCT cross-checks (Ladder.h).
#include "kernel_ladder/Ladder.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <sstream>

#include "core/Boolean.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "core/SolidKernel.h"

#ifdef SF_LADDER_OCCT
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <Standard_Failure.hxx>

#include "occt/OcctConvert.h"
#include "occt/OcctFaceOps.h"
#include "occt/OcctFillet.h"
#include "occt/OcctMoveFace.h"
#include "occt/OcctRemoveFeature.h"
#include "occt/OcctStretch.h"
#endif

namespace ladder {

std::vector<Task>& tasks()
{
    static std::vector<Task> t;
    return t;
}

Add::Add(Task t) { tasks().push_back(std::move(t)); }

std::string knownReason(const std::string& id)
{
    for (const auto& [k, why] : knownFailing())
        if (k == id) return why;
    return {};
}

bool haveOcct()
{
#ifdef SF_LADDER_OCCT
    return true;
#else
    return false;
#endif
}

void installAppHooks()
{
    // The app's defaults (a test before may have changed them).
    dn::setSolidKernel(dn::SolidKernel::Auto);
    dn::setUnionTidies(true);
#ifdef SF_LADDER_OCCT
    // As src/main.cpp does when the app starts.
    dn::occt::installEdgeRounding();
    dn::occt::installFaceOffsetting();
    dn::occt::installDirectEdit();
    dn::occt::installFaceOps();
    dn::occt::installFeatureRemoval();
#endif
}

Made one(std::unique_ptr<ON_Brep> b, const std::string& why)
{
    Made m;
    m.why = why;
    m.add(std::move(b));
    return m;
}

Measured measure(const std::vector<const ON_Brep*>& bs)
{
    Measured m;
    m.pieces = int(bs.size());
    m.closed = !bs.empty();
    ON_BoundingBox all;
    dn::MassProperties vol, area;
    for (const ON_Brep* b : bs) {
        m.closed = m.closed && b->IsValid() && b->IsSolid();
        m.faces += b->m_F.Count();
        m.edges += b->m_E.Count();
        // The box of a fine mesh (its points lie on the trimmed faces): openNURBS's tight box of a trimmed or rational face
        // can reach out to the untrimmed surface's control points.
        dn::MeshSettings ms;
        ms.maxDeviation = kTol, ms.maxAngle = 5;
        const dn::DisplayMesh mesh = dn::meshBrep(*b, ms);
        for (const ON_3dPoint& p : mesh.vertices) all.Set(p, all.IsValid());
        for (int i = 0; i < b->m_V.Count(); ++i) all.Set(b->m_V[i].point, true);
        area.add(dn::brepAreaProperties(*b));
    }
    if (m.closed)
        for (const ON_Brep* b : bs) vol.add(dn::brepVolumeProperties(*b));
    m.area = area.size;
    m.volume = m.closed ? std::abs(vol.size) : 0;
    m.centroid = m.closed ? vol.centroid() : area.centroid();
    if (all.IsValid()) m.box = {all.m_min, all.m_max};
    return m;
}

#ifdef SF_LADDER_OCCT
namespace {

// OCCT's measure of the breps (converted one by one): volume (closed only), area, centroid. False with why.
bool occtMeasure(const std::vector<const ON_Brep*>& bs, bool closed, Measured& m, std::string& why)
{
    GProp_GProps vol, area;
    for (const ON_Brep* b : bs) {
        TopoDS_Shape s;
        try {
            s = dn::occt::toShape(*b, why);
        } catch (const Standard_Failure& e) {
            why = std::string("OCCT conversion threw: ") + e.GetMessageString();
            return false;
        }
        if (s.IsNull()) {
            why = "OCCT conversion: " + why;
            return false;
        }
        // The adaptive integration to a relative 1e-9 (the default fixed order is off by a percent on rational and
        // high-degree faces).
        GProp_GProps v, a;
        BRepGProp::SurfaceProperties(s, a, 1e-9);
        area.Add(a);
        if (closed) {
            BRepGProp::VolumeProperties(s, v, 1e-9);
            vol.Add(v);
        }
    }
    m.occtArea = area.Mass();
    const GProp_GProps& c = closed ? vol : area;
    if (closed) m.occtVolume = std::abs(vol.Mass());
    const gp_Pnt p = c.CentreOfMass();
    m.occtCentroid = ON_3dPoint(p.X(), p.Y(), p.Z());
    return true;
}

}  // namespace
#endif

double occtBooleanVolume(const ON_Brep& a, const ON_Brep& b, int op, std::string& why)
{
#ifdef SF_LADDER_OCCT
    try {
        const TopoDS_Shape sa = dn::occt::toShape(a, why), sb = dn::occt::toShape(b, why);
        if (sa.IsNull() || sb.IsNull()) return -1;
        TopoDS_Shape r;
        if (op == 0) r = BRepAlgoAPI_Fuse(sa, sb).Shape();
        else if (op == 1) r = BRepAlgoAPI_Cut(sa, sb).Shape();
        else r = BRepAlgoAPI_Common(sa, sb).Shape();
        if (r.IsNull()) {
            why = "OCCT's Boolean made nothing";
            return -1;
        }
        GProp_GProps g;
        BRepGProp::VolumeProperties(r, g, 1e-9);
        return std::abs(g.Mass());
    } catch (const Standard_Failure& e) {
        why = std::string("OCCT's Boolean threw: ") + e.GetMessageString();
        return -1;
    }
#else
    (void)a, (void)b, (void)op;
    why = "built without OCCT";
    return -1;
#endif
}

namespace {

std::string fmt(double v)
{
    char s[64];
    std::snprintf(s, sizeof s, "%.10g", v);
    return s;
}

bool near(double got, double want, double rel) { return std::abs(got - want) <= rel * std::max(std::abs(want), 1e-9) + 1e-12; }

double diag(const Box& b) { return b.lo.DistanceTo(b.hi); }

void check(const Task& t, const Made& made, Outcome& o)
{
    const Expect& e = t.expect;
    auto fail = [&](const std::string& s) { o.failures.push_back(s); };
    for (const std::string& p : made.problems) fail(p);  // card HARD: what the task measured itself
    if (e.refused) {
        if (!made.breps.empty() || !made.curves.empty()) fail("made " + std::to_string(made.breps.size() + made.curves.size()) + " piece(s); the right answer is a refusal");
        else if (made.why.empty()) fail("refused without a reason");
        return;
    }
    if (made.breps.empty()) {
        if (made.curves.empty()) fail("nothing made" + (made.why.empty() ? std::string() : ": " + made.why));
        return;
    }
    const Measured& m = o.m;
    const double d = std::max(diag(m.box), 1e-6);
    if (e.closed && *e.closed != m.closed) fail(std::string("closed ") + (m.closed ? "yes" : "no") + ", want " + (*e.closed ? "yes" : "no"));
    if (e.pieces && *e.pieces != m.pieces) fail("pieces " + std::to_string(m.pieces) + ", want " + std::to_string(*e.pieces));
    if (e.faces && *e.faces != m.faces) fail("faces " + std::to_string(m.faces) + ", want " + std::to_string(*e.faces));
    if (e.edges && *e.edges != m.edges) fail("edges " + std::to_string(m.edges) + ", want " + std::to_string(*e.edges));
    if (e.volume && !near(m.volume, *e.volume, e.rel)) fail("volume " + fmt(m.volume) + ", want " + fmt(*e.volume));
    if (e.area && !near(m.area, *e.area, e.rel)) fail("area " + fmt(m.area) + ", want " + fmt(*e.area));
    const double ct = e.centroidTol >= 0 ? e.centroidTol : std::max(e.rel * d, 1e-6);
    if (e.centroid && m.centroid.DistanceTo(*e.centroid) > ct)
        fail("centroid off by " + fmt(m.centroid.DistanceTo(*e.centroid)));
    if (e.box) {
        const double bt = e.boxTol >= 0 ? e.boxTol : std::max(10 * e.rel * d, 10 * kTol);
        const double off = std::max(m.box.lo.DistanceTo(e.box->lo), m.box.hi.DistanceTo(e.box->hi));
        if (off > bt) fail("box off by " + fmt(off));
    }
    if (e.crossCheck) {
        if (!haveOcct()) {
            fail("cross-check needs OCCT");
        } else if (m.occtArea < 0) {
            fail("OCCT could not measure it: " + o.why);
        } else {
            const double rel = std::max(e.rel, 1e-4);
            if (m.closed && !near(m.volume, m.occtVolume, rel)) fail("volume " + fmt(m.volume) + ", OCCT " + fmt(m.occtVolume));
            if (!near(m.area, m.occtArea, rel)) fail("area " + fmt(m.area) + ", OCCT " + fmt(m.occtArea));
            if (m.centroid.DistanceTo(m.occtCentroid) > std::max(rel * d, 1e-6))
                fail("centroid " + fmt(m.centroid.DistanceTo(m.occtCentroid)) + " from OCCT's");
        }
    }
    if (made.refVolume >= 0 && !near(m.volume, made.refVolume, std::max(e.rel, 1e-4)))
        fail("volume " + fmt(m.volume) + ", " + made.refName + " " + fmt(made.refVolume));
}

}  // namespace

Outcome run(const Task& t)
{
    Outcome o;
    o.id = t.id;
    o.known = knownReason(t.id);
    if (t.needsOcct && !haveOcct()) {
        o.status = "skip";
        o.why = "needs OCCT";
        return o;
    }
    Made made;
    const auto t0 = std::chrono::steady_clock::now();
    try {
        made = t.make();
    } catch (const std::exception& e) {
        made = Made();
        made.why = std::string("threw: ") + e.what();
    } catch (...) {
        made = Made();
        made.why = "threw";
    }
    o.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (made.opMs >= 0) o.ms = made.opMs;  // card HARD: the operation alone
    std::vector<const ON_Brep*> bs;
    for (const auto& b : made.breps) bs.push_back(b.get());
    o.why = made.why;
    if (!bs.empty()) {
        o.m = measure(bs);
#ifdef SF_LADDER_OCCT
        if (t.expect.crossCheck) {
            std::string why;
            if (!occtMeasure(bs, o.m.closed, o.m, why)) o.why = why;
        }
#endif
    }
    if (made.refVolume < 0 && !made.refWhy.empty()) o.why += (o.why.empty() ? "" : "; ") + made.refName + ": " + made.refWhy;
    check(t, made, o);
    const bool ok = o.failures.empty();
    if (o.known.empty()) o.status = ok ? "pass" : "fail";
    else o.status = ok ? "fixed" : "known";
    return o;
}

namespace {
std::string q(const std::string& s)
{
    std::string r = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') r += '\\', r += c;
        else if (c == '\n') r += "\\n";
        else if (static_cast<unsigned char>(c) < 0x20) r += ' ';
        else r += c;
    }
    return r + "\"";
}
std::string pt(const ON_3dPoint& p) { return "[" + fmt(p.x) + "," + fmt(p.y) + "," + fmt(p.z) + "]"; }
}  // namespace

std::string toJson(const Outcome& o, const Task& t)
{
    std::ostringstream s;
    const Measured& m = o.m;
    s << "{\"id\":" << q(o.id) << ",\"level\":" << q(t.level()) << ",\"what\":" << q(t.what) << ",\"fast\":" << (t.fast ? "true" : "false")
      << ",\"status\":" << q(o.status) << ",\"ms\":" << fmt(o.ms) << ",\"volume\":" << fmt(m.volume) << ",\"area\":" << fmt(m.area)
      << ",\"centroid\":" << pt(m.centroid) << ",\"box\":[" << pt(m.box.lo) << "," << pt(m.box.hi) << "]"
      << ",\"closed\":" << (m.closed ? "true" : "false") << ",\"faces\":" << m.faces << ",\"edges\":" << m.edges << ",\"pieces\":" << m.pieces;
    if (m.occtArea >= 0) s << ",\"occt_area\":" << fmt(m.occtArea) << ",\"occt_volume\":" << fmt(m.occtVolume);
    s << ",\"failures\":[";
    for (size_t i = 0; i < o.failures.size(); ++i) s << (i ? "," : "") << q(o.failures[i]);
    s << "],\"why\":" << q(o.why) << ",\"known\":" << q(o.known) << "}";
    return s.str();
}

}  // namespace ladder
