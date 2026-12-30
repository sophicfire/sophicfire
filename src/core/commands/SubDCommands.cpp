// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SubDCommands.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>

#include "core/Meshing.h"
#include "core/PointInput.h"
#include "core/SolidOrientation.h"
#include "core/SketchModel.h"
#include "core/SubDView.h"
#include "core/commands/BoxCommand.h"
#include "core/commands/CylinderCommand.h"
#include "core/commands/EllipsoidCommand.h"
#include "core/commands/PlaneCommand.h"
#include "core/commands/RoundSolidCommand.h"
#include "core/commands/SphereCommand.h"

namespace dn {

namespace {

// A Sketch object's faces as a SubD control net (the user, 2026-11-16: Sketch objects should turn into SubD too): a
// triangle or quad face as it is, a face with more corners one n-gon (its triangles joined, so it stays one SubD face), a
// face with holes as triangles.
ON_Mesh sketchNet(const SketchModel& m)
{
    ON_Mesh net;
    std::map<int, int> vid;
    auto at = [&](int v) {
        auto it = vid.find(v);
        if (it != vid.end()) return it->second;
        const int i = net.VertexCount();
        net.SetVertex(i, m.point(v));
        vid[v] = i;
        return i;
    };
    // (the points made in the face's order on every system: which argument of a call is worked out first differs)
    auto triangle = [&](int a, int b, int c) {
        const auto ia = at(a), ib = at(b), ic = at(c);
        net.SetTriangle(net.FaceCount(), ia, ib, ic);
    };
    std::vector<std::vector<unsigned int>> ngons;
    bool holed = false;
    for (int f = 0; f < int(m.faces().size()); ++f) {
        const auto& F = m.faces()[size_t(f)];
        if (!F.alive) continue;
        if (!F.holes.empty()) {
            holed = true;
            continue;
        }
        const auto& o = F.outer;
        const size_t n = o.size();
        if (n < 3) continue;
        if (n == 3) {
            triangle(o[0], o[1], o[2]);
            continue;
        }
        if (n == 4) {
            const auto i0 = at(o[0]), i1 = at(o[1]), i2 = at(o[2]), i3 = at(o[3]);
            net.SetQuad(net.FaceCount(), i0, i1, i2, i3);
            continue;
        }
        // Ears cut off in the face's plane (the loop is counter-clockwise there).
        const ON_Plane pl = m.facePlane(f);
        std::vector<ON_2dPoint> q(n);
        for (size_t k = 0; k < n; ++k) {
            double s = 0, t = 0;
            pl.ClosestPointTo(m.point(o[k]), &s, &t);
            q[k] = ON_2dPoint(s, t);
        }
        auto cross = [&](size_t a, size_t b, size_t c) { return (q[b].x - q[a].x) * (q[c].y - q[a].y) - (q[b].y - q[a].y) * (q[c].x - q[a].x); };
        std::vector<size_t> left(n);
        for (size_t k = 0; k < n; ++k) left[k] = k;
        std::vector<unsigned int> made;
        int guard = 0;
        while (left.size() > 3 && guard++ < 10000) {
            bool cut = false;
            for (size_t k = 0; k < left.size() && !cut; ++k) {
                const size_t a = left[(k + left.size() - 1) % left.size()], b = left[k], c = left[(k + 1) % left.size()];
                if (cross(a, b, c) <= 0) continue;  // a reflex corner (or straight): not an ear
                bool inside = false;
                for (size_t r : left) {
                    if (r == a || r == b || r == c) continue;
                    if (cross(a, b, r) >= 0 && cross(b, c, r) >= 0 && cross(c, a, r) >= 0) inside = true;
                }
                if (inside) continue;
                made.push_back(unsigned(net.FaceCount()));
                triangle(o[a], o[b], o[c]);
                left.erase(left.begin() + std::ptrdiff_t(k));
                cut = true;
            }
            if (!cut) {
                // Points in a line along an edge (a face split where others meet it): the straight corner taken.
                const size_t a = left[left.size() - 1], b = left[0], c = left[1];
                made.push_back(unsigned(net.FaceCount()));
                triangle(o[a], o[b], o[c]);
                left.erase(left.begin());
            }
        }
        made.push_back(unsigned(net.FaceCount()));
        triangle(o[left[0]], o[left[1]], o[left[2]]);
        ngons.push_back(made);
    }
    if (holed)
        if (auto b = m.toBrep())
            for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                if (b->m_F[fi].m_li.Count() < 2) continue;
                std::unique_ptr<ON_Brep> one(b->DuplicateFace(fi, false));
                if (one) net.Append(closedMesh(*one, meshQuality(*one, 0)));
            }
    for (const auto& g : ngons) net.AddNgon(unsigned(g.size()), g.data());
    return net;
}

using Kind = PrimitiveShape::Kind;

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

bool startsWith(const std::string& word, const std::string& typed) { return !typed.empty() && lower(word).rfind(lower(typed), 0) == 0; }

std::unique_ptr<Command> innerFor(Kind k)
{
    switch (k) {
    case Kind::Box: return std::make_unique<BoxCommand>();
    case Kind::Plane: return std::make_unique<PlaneCommand>();
    case Kind::Sphere: return std::make_unique<SphereCommand>();
    case Kind::Cylinder: return std::make_unique<CylinderCommand>();
    case Kind::Cone: return std::make_unique<RoundSolidCommand>(RoundSolidCommand::Kind::Cone);
    case Kind::TruncatedCone: return std::make_unique<RoundSolidCommand>(RoundSolidCommand::Kind::TruncatedCone);
    case Kind::Torus: return std::make_unique<RoundSolidCommand>(RoundSolidCommand::Kind::Torus);
    case Kind::Ellipsoid: return std::make_unique<EllipsoidCommand>();
    }
    return nullptr;
}

template <class C> void sinkInto(Command& inner, PrimitiveSink sink)
{
    if (auto* c = dynamic_cast<C*>(&inner)) c->setShapeSink(std::move(sink));
}

SubDFaceCounts defaults(Kind k)
{
    SubDFaceCounts c;
    c.sharpCorners = false;  // SubDPlane
    if (k == Kind::Cylinder || k == Kind::Cone || k == Kind::TruncatedCone) c.vertical = 2;
    return c;
}

constexpr int kMost = 64;

std::string count(long n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

}  // namespace

// ---- primitives

SubDFaceCounts& SubDPrimitiveCommand::remembered(Kind kind)
{
    static std::map<Kind, SubDFaceCounts> counts;
    auto it = counts.find(kind);
    if (it == counts.end()) it = counts.emplace(kind, defaults(kind)).first;
    return it->second;
}

SubDPrimitiveCommand::SubDPrimitiveCommand(Kind kind) : m_kind(kind), m_inner(innerFor(kind)), m_counts(remembered(kind))
{
    PrimitiveSink sink = [this](CommandContext& ctx, const PrimitiveShape& s, std::string& why) { return make(ctx, s, why); };
    sinkInto<BoxCommand>(*m_inner, sink);
    sinkInto<PlaneCommand>(*m_inner, sink);
    sinkInto<SphereCommand>(*m_inner, sink);
    sinkInto<CylinderCommand>(*m_inner, sink);
    sinkInto<RoundSolidCommand>(*m_inner, sink);
    sinkInto<EllipsoidCommand>(*m_inner, sink);
}

const char* SubDPrimitiveCommand::name() const
{
    switch (m_kind) {
    case Kind::Box: return "SubDBox";
    case Kind::Plane: return "SubDPlane";
    case Kind::Sphere: return "SubDSphere";
    case Kind::Cylinder: return "SubDCylinder";
    case Kind::Cone: return "SubDCone";
    case Kind::TruncatedCone: return "SubDTruncatedCone";
    case Kind::Torus: return "SubDTorus";
    case Kind::Ellipsoid: return "SubDEllipsoid";
    }
    return "";
}

std::vector<std::string> SubDPrimitiveCommand::optionNames() const
{
    switch (m_kind) {
    case Kind::Box: return {"XFaces", "YFaces", "ZFaces"};
    case Kind::Plane: return {"XFaces", "YFaces", "Corners"};
    case Kind::Sphere:
    case Kind::Ellipsoid:
        if (m_counts.quadSphere) return {"Type", "Faces"};
        return {"Type", "AroundFaces", "VerticalFaces"};
    case Kind::Cylinder:
    case Kind::Cone:
    case Kind::TruncatedCone: return {"AroundFaces", "VerticalFaces", "Caps"};
    case Kind::Torus: return {"AroundFaces", "VerticalFaces"};
    }
    return {};
}

std::string SubDPrimitiveCommand::valueOf(const std::string& o) const
{
    if (o == "XFaces") return std::to_string(m_counts.x);
    if (o == "YFaces") return std::to_string(m_counts.y);
    if (o == "ZFaces") return std::to_string(m_counts.z);
    if (o == "Faces") return std::to_string(m_counts.sphereFaces);
    if (o == "AroundFaces") return std::to_string(m_counts.around);
    if (o == "VerticalFaces") return std::to_string(m_counts.vertical);
    if (o == "Type") return m_counts.quadSphere ? "QuadSphere" : "GlobeSphere";
    if (o == "Caps") return m_counts.caps ? "Yes" : "No";
    if (o == "Corners") return m_counts.sharpCorners ? "Sharp" : "Round";
    return {};
}

Prompt SubDPrimitiveCommand::decorated(Prompt p) const
{
    for (const std::string& n : optionNames()) p.options.push_back({n, valueOf(n)});
    return p;
}

Prompt SubDPrimitiveCommand::valuePrompt() const
{
    Prompt p;
    if (m_pending == "Type") {
        p.text = "Sphere type <" + valueOf("Type") + ">";
        p.options = {{"QuadSphere", ""}, {"GlobeSphere", ""}};
    } else if (m_pending == "Caps") {
        p.text = "Caps <" + valueOf("Caps") + ">";
        p.options = {{"Yes", ""}, {"No", ""}};
    } else if (m_pending == "Corners") {
        p.text = "Corners <" + valueOf("Corners") + ">";
        p.options = {{"Round", ""}, {"Sharp", ""}};
    } else {
        p.text = "Number of faces (" + m_pending + ") <" + valueOf(m_pending) + ">";
    }
    return p;
}

bool SubDPrimitiveCommand::set(const std::string& option, const std::string& value, std::string& why)
{
    if (option == "Type") {
        if (startsWith("QuadSphere", value)) m_counts.quadSphere = true;
        else if (startsWith("GlobeSphere", value)) m_counts.quadSphere = false;
        else {
            why = "Choose QuadSphere or GlobeSphere.";
            return false;
        }
        return true;
    }
    if (option == "Corners") {
        if (startsWith("Round", value)) m_counts.sharpCorners = false;
        else if (startsWith("Sharp", value)) m_counts.sharpCorners = true;
        else {
            why = "Corners is Round or Sharp.";
            return false;
        }
        return true;
    }
    if (option == "Caps") {
        if (startsWith("Yes", value)) m_counts.caps = true;
        else if (startsWith("No", value)) m_counts.caps = false;
        else {
            why = "Choose Yes or No.";
            return false;
        }
        return true;
    }
    int* n = option == "XFaces" ? &m_counts.x : option == "YFaces" ? &m_counts.y : option == "ZFaces" ? &m_counts.z
           : option == "Faces" ? &m_counts.sphereFaces : option == "AroundFaces" ? &m_counts.around
           : option == "VerticalFaces" ? &m_counts.vertical : nullptr;
    const int lo = option == "AroundFaces" ? 3 : (option == "VerticalFaces" && (m_kind == Kind::Torus)) ? 3
                 : (option == "VerticalFaces" && (m_kind == Kind::Sphere || m_kind == Kind::Ellipsoid)) ? 2 : 1;
    const auto v = parseNumber(value);
    if (!n || !v || std::abs(*v - std::round(*v)) > 1e-9 || *v < lo || *v > kMost) {
        why = "Type a whole number from " + std::to_string(lo) + " to " + std::to_string(kMost) + ".";
        return false;
    }
    *n = int(std::lround(*v));
    return true;
}

Step SubDPrimitiveCommand::after(Step s)
{
    if (s.state == Step::State::Continue) {
        m_last = s.prompt;
        s.prompt = decorated(std::move(s.prompt));
        return s;
    }
    if (s.state == Step::State::Done && m_made) remembered(m_kind) = m_counts;
    return s;
}

bool SubDPrimitiveCommand::make(CommandContext& ctx, const PrimitiveShape& shape, std::string& why)
{
    auto s = subdForShape(shape, m_counts);
    if (!s) {
        why = std::string("The ") + name() + " could not be made.";
        return false;
    }
    const ObjectId id = ctx.doc.add(*s);
    if (!id) {
        why = std::string("The ") + name() + " could not be added.";
        return false;
    }
    ctx.doc.clearSelection();
    ctx.doc.setSelection({id});
    m_made = true;
    return true;
}

Step SubDPrimitiveCommand::start(CommandContext& ctx, const std::string& args) { return after(m_inner->start(ctx, args)); }

Step SubDPrimitiveCommand::input(CommandContext& ctx, const Input& in)
{
    auto cont = [](Prompt p, std::string msg = {}) { return Step{Step::State::Continue, std::move(p), std::move(msg)}; };
    if (!m_pending.empty()) {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) {
            m_pending.clear();
            return cont(decorated(m_last));
        }
        if (in.kind != Input::Kind::Text) return cont(valuePrompt());
        std::string why;
        if (!set(m_pending, in.text, why)) return cont(valuePrompt(), why);
        m_pending.clear();
        return cont(decorated(m_last));
    }
    if (in.kind == Input::Kind::Text) {
        // An option by its whole name ("AroundFaces", "Type=GlobeSphere"); anything else goes to the primitive's own command.
        const auto eq = in.text.find('=');
        const std::string typed = lower(in.text.substr(0, eq));
        for (const std::string& n : optionNames()) {
            if (typed != lower(n)) continue;
            if (eq == std::string::npos) {
                m_pending = n;
                return cont(valuePrompt());
            }
            std::string why;
            if (!set(n, in.text.substr(eq + 1), why)) return cont(decorated(m_last), why);
            return cont(decorated(m_last));
        }
    }
    return after(m_inner->input(ctx, in));
}

// ---- ToSubD, ToNURBS

bool& SubDConvertCommand::sharpCorners()
{
    static bool sharp = false;
    return sharp;
}

bool& SubDConvertCommand::deleteInput()
{
    static bool del = true;
    return del;
}

bool& SubDConvertCommand::mergePatches()
{
    static bool merge = false;
    return merge;
}

std::vector<ObjectId> SubDConvertCommand::targets(const Document& doc) const
{
    std::vector<ObjectId> ids;
    for (ObjectId id : doc.selected()) {
        const Object* o = doc.find(id);
        if (!o) continue;
        const ON_Geometry* g = o->geometry.get();
        if (m_kind == Kind::ToNURBS ? ON_SubD::Cast(g) != nullptr : (ON_Mesh::Cast(g) || ON_Brep::Cast(g))) ids.push_back(id);
    }
    return ids;
}

Prompt SubDConvertCommand::prompt() const
{
    Prompt p;
    p.selectObjects = true;
    if (m_kind == Kind::ToSubD) {
        p.text = "Select meshes, surfaces or polysurfaces to turn into SubD. Press Enter when done";
        p.selectKinds = SelectMeshes | SelectSurfaces | SelectPolysurfaces;
        p.options.push_back({"Corners", m_sharp ? "Sharp" : "Smooth"});
    } else {
        p.text = "Select SubD objects to turn into NURBS. Press Enter when done";
        p.selectKinds = SelectMeshes;
        p.options.push_back({"Merge", m_merge ? "Yes" : "No"});
    }
    p.options.push_back({"DeleteInput", m_delete ? "Yes" : "No"});
    return p;
}

Step SubDConvertCommand::start(CommandContext& ctx, const std::string&)
{
    if (!targets(ctx.doc).empty()) {
        // Batch 27B (docs/commands/mcp_ai_modeling.md): options typed with the name are given first.
        if (!ctx.optionsWaiting) return run(ctx);
        Prompt p = prompt();
        p.enterAfterOptions = true;
        return {Step::State::Continue, p, {}};
    }
    return {Step::State::Continue, prompt(), {}};
}

Step SubDConvertCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Text) {
        const auto eq = in.text.find('=');
        const std::string key = in.text.substr(0, eq), val = eq == std::string::npos ? std::string() : in.text.substr(eq + 1);
        if (m_kind == Kind::ToSubD && startsWith("Corners", key)) {
            if (val.empty()) m_sharp = !m_sharp;
            else if (startsWith("Sharp", val)) m_sharp = true;
            else if (startsWith("Smooth", val)) m_sharp = false;
            return {Step::State::Continue, prompt(), {}};
        }
        if (m_kind == Kind::ToNURBS && startsWith("Merge", key)) {
            if (val.empty()) m_merge = !m_merge;
            else m_merge = startsWith("Yes", val);
            return {Step::State::Continue, prompt(), {}};
        }
        if (startsWith("DeleteInput", key)) {
            if (val.empty()) m_delete = !m_delete;
            else m_delete = startsWith("Yes", val);
            return {Step::State::Continue, prompt(), {}};
        }
        return {Step::State::Continue, prompt(), "Unknown option."};
    }
    if (in.kind != Input::Kind::Enter) return {Step::State::Continue, prompt(), {}};
    if (targets(ctx.doc).empty())
        return {Step::State::Cancelled, {}, m_kind == Kind::ToSubD ? "No meshes, surfaces or polysurfaces selected." : "No SubD objects selected."};
    return run(ctx);
}

Step SubDConvertCommand::run(CommandContext& ctx)
{
    const std::vector<ObjectId> ids = targets(ctx.doc);
    sharpCorners() = m_sharp;
    deleteInput() = m_delete;
    mergePatches() = m_merge;
    int patchesBefore = 0, facesAfter = 0;
    std::vector<ObjectId> made;
    int failed = 0, fittedPatches = 0;
    std::vector<SolidOrientation> oriented;  // card 35L-B: ToNURBS solids face out
    std::string why;
    for (ObjectId id : ids) {
        const Object o = *ctx.doc.find(id);
        std::unique_ptr<ON_Geometry> out;
        if (m_kind == Kind::ToSubD) {
            ON_Mesh net;
            SketchModel sm(ctx.doc.absoluteTolerance());
            if (const auto* m = ON_Mesh::Cast(o.geometry.get())) net = *m;
            else if (isSketchObject(o) && sm.fromGeometry(*o.geometry)) net = sketchNet(sm);
            else if (const auto* b = ON_Brep::Cast(o.geometry.get())) {
                // A single untrimmed surface: its control points are the net (its shape stays close); others: a coarse mesh.
                ON_NurbsSurface ns;
                if (b->m_F.Count() == 1 && b->FaceIsSurface(0) && b->m_F[0].SurfaceOf() && b->m_F[0].SurfaceOf()->GetNurbForm(ns) &&
                    !ns.IsRational() && ns.CVCount(0) >= 2 && ns.CVCount(1) >= 2 && !ns.IsClosed(0) && !ns.IsClosed(1)) {
                    const int nu = ns.CVCount(0), nv = ns.CVCount(1);
                    for (int j = 0; j < nv; ++j)
                        for (int i = 0; i < nu; ++i) {
                            ON_3dPoint p;
                            ns.GetCV(i, j, p);
                            net.SetVertex(i + j * nu, p);
                        }
                    int f = 0;
                    for (int j = 0; j + 1 < nv; ++j)
                        for (int i = 0; i + 1 < nu; ++i) net.SetQuad(f++, i + j * nu, i + 1 + j * nu, i + 1 + (j + 1) * nu, i + (j + 1) * nu);
                    if (b->m_F[0].m_bRev) net.Flip();
                } else if (auto fromFaces = subdFromBrep(*b, m_sharp, &why)) {
                    // Untrimmed four-sided faces: a grid on each, joined (a tidy quad net, not the display mesh).
                    out = std::move(fromFaces);
                } else {
                    net = closedMesh(*b, meshQuality(*b, 0));
                }
            }
            if (!out) {
                std::string w;
                auto s = subdFromMesh(net, m_sharp, &w);
                if (s) out = std::move(s);
                else why = w;
            }
        } else {
            std::string w;
            int fits = 0;
            SubDToBrepStats st;
            auto b = subdToBrep(*ON_SubD::Cast(o.geometry.get()), ctx.doc.absoluteTolerance(), &fits, &w, m_merge, &st);
            fittedPatches += fits;
            patchesBefore += st.patches, facesAfter += st.faces;
            if (b) out = std::move(b);
            if (!w.empty()) why = w;
        }
        if (!out) {
            ++failed;
            continue;
        }
        if (auto* b = ON_Brep::Cast(out.get())) oriented.push_back(orientSolidOutward(*b));  // card 35L-B
        const ObjectId nid = ctx.doc.add(*out, o.layer, &o.frame);
        if (!nid) {
            ++failed;
            continue;
        }
        ctx.doc.copyAttributes(nid, o.linetype, o.name, o.color);
        made.push_back(nid);
        if (m_delete) ctx.doc.remove(id);
    }
    if (made.empty()) return {Step::State::Cancelled, {}, "Nothing was converted." + (why.empty() ? std::string() : " " + why)};
    ctx.doc.setSelection(made);
    long single = 0;  // ToNURBS results that are one surface (a SubD that is one grid of quads)
    for (ObjectId nid : made)
        if (const Object* no = ctx.doc.find(nid))
            if (const auto* b = ON_Brep::Cast(no->geometry.get()); b && b->m_F.Count() == 1) ++single;
    std::string msg = m_kind == Kind::ToSubD ? count(long(made.size()), "SubD object", "SubD objects") + " made."
                      : single == long(made.size()) ? count(single, "surface", "surfaces") + " made."
                                                    : count(long(made.size()), "polysurface", "polysurfaces") + " made.";
    if (m_kind == Kind::ToNURBS && m_merge && patchesBefore > facesAfter)
        msg += " Merged " + count(patchesBefore, "patch", "patches") + " into " + count(facesAfter, "surface", "surfaces") + ".";
    msg += orientationNote(oriented);
    if (failed) msg += " " + count(failed, "object", "objects") + " could not be converted." + (why.empty() ? "" : " " + why);
    else if (!why.empty()) msg += " " + why;
    return {Step::State::Done, {}, msg};
}

// ---- SubDDisplayToggle, SelSubD

Step SubDSmallCommand::start(CommandContext& ctx, const std::string&)
{
    Document& doc = ctx.doc;
    if (m_kind == Kind::Select) {
        std::vector<ObjectId> ids;
        for (const Object& o : doc.objects())
            if (ON_SubD::Cast(o.geometry.get()) && doc.isSelectable(o) && !doc.isSelected(o.id)) ids.push_back(o.id);
        if (ids.empty()) return {Step::State::Done, {}, "No SubD objects to add to the selection."};
        doc.selectBatch(ids);
        return {Step::State::Done, {}, count(long(ids.size()), "SubD object", "SubD objects") + " added to the selection."};
    }
    std::vector<ObjectId> ids;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id); o && ON_SubD::Cast(o->geometry.get())) ids.push_back(id);
    if (ids.empty())
        for (const Object& o : doc.objects())
            if (ON_SubD::Cast(o.geometry.get()) && doc.isVisible(o)) ids.push_back(o.id);
    if (ids.empty()) return {Step::State::Done, {}, "No SubD objects."};
    // At the SubD panel's level 0 every SubD is drawn as its box, shown smooth or not: switching then showed nothing (the
    // user, 2026-12-14). The level goes back to Auto, and these are shown smooth.
    const bool boxed = subdView().level == 0;
    if (boxed) {
        SubDView v = subdView();
        v.level = -1;
        setSubDView(v);
    }
    int flat = 0;
    for (ObjectId id : ids) {
        if (boxed && subdShownSmooth(*ON_SubD::Cast(doc.find(id)->geometry.get()))) continue;
        auto t = subdWithAppearanceToggled(*ON_SubD::Cast(doc.find(id)->geometry.get()));
        if (!subdShownSmooth(*t)) ++flat;
        doc.replace(id, *t);
    }
    const int smooth = int(ids.size()) - flat;
    std::string msg;
    if (flat) msg = count(flat, "SubD object", "SubD objects") + " shown flat";
    if (smooth) msg += (msg.empty() ? "" : ", ") + count(smooth, "SubD object", "SubD objects") + " shown smooth";
    if (boxed) msg += "; the SubD panel's level was 0 (all blocky) and is Auto again";
    return {Step::State::Done, {}, msg + "."};
}

}  // namespace dn

DN_COMMAND("SubDBox", dn::SubDPrimitiveCommand(dn::PrimitiveShape::Kind::Box))
DN_COMMAND("SubDPlane", dn::SubDPrimitiveCommand(dn::PrimitiveShape::Kind::Plane))
DN_COMMAND("SubDSphere", dn::SubDPrimitiveCommand(dn::PrimitiveShape::Kind::Sphere))
DN_COMMAND("SubDCylinder", dn::SubDPrimitiveCommand(dn::PrimitiveShape::Kind::Cylinder))
DN_COMMAND("SubDCone", dn::SubDPrimitiveCommand(dn::PrimitiveShape::Kind::Cone))
DN_COMMAND("SubDTruncatedCone", dn::SubDPrimitiveCommand(dn::PrimitiveShape::Kind::TruncatedCone))
DN_COMMAND("SubDTorus", dn::SubDPrimitiveCommand(dn::PrimitiveShape::Kind::Torus))
DN_COMMAND("SubDEllipsoid", dn::SubDPrimitiveCommand(dn::PrimitiveShape::Kind::Ellipsoid))
DN_COMMAND("ToSubD", dn::SubDConvertCommand(dn::SubDConvertCommand::Kind::ToSubD))
DN_COMMAND("ToNURBS", dn::SubDConvertCommand(dn::SubDConvertCommand::Kind::ToNURBS))
DN_COMMAND("SubDDisplayToggle", dn::SubDSmallCommand(dn::SubDSmallCommand::Kind::DisplayToggle))
DN_COMMAND("SelSubD", dn::SubDSmallCommand(dn::SubDSmallCommand::Kind::Select))
