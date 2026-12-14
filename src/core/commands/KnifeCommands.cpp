// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Knife and KnifeProject (docs/commands/knife.md): cut a SubD's control net or a mesh along a path of points clicked
// (or typed) across its faces, or along curves projected onto it. The cutting itself is core/Knife.h.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <sstream>

#include "core/Command.h"
#include "core/Knife.h"
#include "core/KnifeSkin.h"
#include "core/MeshExtrudePatch.h"
#include "core/PointInput.h"
#include "core/SubDEdit.h"
#include "core/SubDMirrorEdit.h"
#include "core/SubDPicking.h"
#include "core/SubDSymmetry.h"
#include "core/SubDView.h"

namespace dn {

namespace {

Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }
Step more(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}
bool startsWith(const std::string& word, const std::string& typed) { return !typed.empty() && lower(word).rfind(lower(typed), 0) == 0; }
std::pair<std::string, std::string> keyValue(const std::string& text)
{
    const auto eq = text.find('=');
    return {text.substr(0, eq), eq == std::string::npos ? std::string() : text.substr(eq + 1)};
}
std::optional<bool> yesNo(const std::string& v)
{
    const std::string l = lower(v);
    if (l == "yes" || l == "y" || l == "true" || l == "on" || l == "1") return true;
    if (l == "no" || l == "n" || l == "false" || l == "off" || l == "0") return false;
    return std::nullopt;
}
std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}
std::vector<std::string> words(const std::string& s)
{
    std::vector<std::string> out;
    std::istringstream in(s);
    for (std::string w; in >> w;) out.push_back(w);
    return out;
}

// The net a knife cuts: a SubD's control net, a mesh's faces (vertices at one place one point). False for others.
bool netOfObject(const Object& o, SubDNet& net, bool* isSubD = nullptr)
{
    if (const auto* s = ON_SubD::Cast(o.geometry.get())) {
        net = subdNet(*s);
        if (isSubD) *isSubD = true;
        return !net.faces.empty();
    }
    if (const auto* m = ON_Mesh::Cast(o.geometry.get())) {
        const MeshNet mn = meshNetOf(*m);
        net.pts = mn.pts;
        net.faces = mn.faces;
        net.creases.clear();
        net.corners.clear();
        if (isSubD) *isSubD = false;
        return !net.faces.empty();
    }
    return false;
}
bool cuttable(const Object& o) { return ON_SubD::Cast(o.geometry.get()) || ON_Mesh::Cast(o.geometry.get()); }

// The transforms of the symmetric copies a SubD edit reaches: its own symmetry (Reflect, Radiate) and symmetry editing.
std::vector<ON_Xform> symmetricCopies(const Document& doc, ObjectId id)
{
    std::vector<ON_Xform> out;
    const Object* o = doc.find(id);
    const auto* s = o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
    if (!s) return out;
    const ON_Symmetry sym = subdSymmetry(*s);
    if (sym.IsSet())
        for (unsigned k = 1; k < sym.MotifCount(); ++k) out.push_back(sym.MotifTransformation(int(k)));
    if (mirrorEdit().on()) out.push_back(mirrorXformFor(doc, id, mirrorEdit()));
    return out;
}

// The cut net put in place of the object: a SubD made from it, or a mesh (knifeMeshOfNet). The SubD's new edges are
// picked.
bool putBack(Document& doc, ObjectId id, const SubDNet& net, const KnifeMade& made, std::string& why)
{
    const Object* o = doc.find(id);
    if (!o) {
        why = "The object is gone.";
        return false;
    }
    if (ON_SubD::Cast(o->geometry.get())) {
        const ON_SubD* result = nullptr;
        if (!replaceWithNet(doc, id, net, why, &result)) return false;
        doc.clearPointSelection();
        doc.setSubDParts(partsFromNet(*result, id, {}, made.edges));
        return true;
    }
    // Card 75B (L88): the cut mesh keeps the UVs and vertex colours of the mesh it was cut from.
    const ON_Mesh m = knifeMeshOfNet(net, ON_Mesh::Cast(o->geometry.get()));
    if (!m.IsValid() || !doc.replace(id, m)) {
        why = "The cut mesh could not be made.";
        return false;
    }
    return true;
}

// A part named as list_faces / list_edges / list_vertices give it: vertex@N, edge@N (its middle; edge@N/0.25 a quarter
// along it), face@N (its middle). SubD: openNURBS component ids (60A); mesh: topology vertex and edge, face index.
std::optional<KnifeSpot> spotOfPart(const Object& o, const SubDNet& net, const std::string& text, std::string& why)
{
    const auto atSign = text.find('@');
    if (atSign == std::string::npos) return std::nullopt;
    const std::string kind = lower(text.substr(0, atSign));
    std::string rest = text.substr(atSign + 1);
    double frac = 0.5;
    if (const auto slash = rest.find('/'); slash != std::string::npos) {
        const auto f = parseNumber(rest.substr(slash + 1));
        if (!f || *f < 0 || *f > 1) {
            why = "An edge's place is a number from 0 to 1 (edge@12/0.25).";
            return KnifeSpot{};
        }
        frac = *f;
        rest = rest.substr(0, slash);
    }
    const auto n = parseNumber(rest);
    if (!n || *n < 0) {
        why = "Parts are named vertex@N, edge@N or face@N.";
        return KnifeSpot{};
    }
    const unsigned id = unsigned(*n);
    KnifeSpot s;
    const auto* sd = ON_SubD::Cast(o.geometry.get());
    const auto* mesh = ON_Mesh::Cast(o.geometry.get());
    auto bad = [&](const char* what) {
        why = std::string("No ") + what + " " + rest + " on that object.";
        return KnifeSpot{};
    };
    if (kind == "vertex" || kind == "v") {
        int v = -1;
        if (sd) v = subdIndex(*sd).point(id);
        else if (mesh && int(id) < int(net.pts.size())) v = int(id);
        if (v < 0 || size_t(v) >= net.pts.size()) return bad("vertex");
        s.kind = KnifeSpot::Kind::Vertex;
        s.v = v;
        s.at = net.pts[size_t(v)];
        for (size_t f = 0; f < net.faces.size() && s.f < 0; ++f)
            if (std::find(net.faces[f].begin(), net.faces[f].end(), v) != net.faces[f].end()) s.f = int(f);
        return s;
    }
    if (kind == "edge" || kind == "e") {
        std::pair<int, int> e{-1, -1};
        if (sd) e = subdIndex(*sd).edge(id);
        else if (mesh && int(id) < mesh->Topology().m_tope.Count()) e = {mesh->Topology().m_tope[int(id)].m_topvi[0], mesh->Topology().m_tope[int(id)].m_topvi[1]};
        if (e.first < 0 || net.facesOf(e.first, e.second).empty()) return bad("edge");
        s.kind = KnifeSpot::Kind::Edge;
        s.a = e.first, s.b = e.second, s.t = frac;
        s.f = net.facesOf(e.first, e.second).front().first;
        s.at = net.pts[size_t(s.a)] + frac * (net.pts[size_t(s.b)] - net.pts[size_t(s.a)]);
        if (frac <= 0 || frac >= 1) {
            s.kind = KnifeSpot::Kind::Vertex;
            s.v = frac <= 0 ? s.a : s.b;
            s.at = net.pts[size_t(s.v)];
        }
        return s;
    }
    if (kind == "face" || kind == "f") {
        int f = -1;
        if (sd) f = subdIndex(*sd).face(id);
        else if (mesh && int(id) < int(net.faces.size())) f = int(id);
        if (f < 0 || size_t(f) >= net.faces.size() || net.faces[size_t(f)].size() < 3) return bad("face");
        s.kind = KnifeSpot::Kind::Face;
        s.f = f;
        s.at = net.center(f);
        return s;
    }
    why = "Parts are named vertex@N, edge@N or face@N.";
    return KnifeSpot{};
}

// ---------------------------------------------------------------- Knife

struct KnifeOptions {
    bool through = false;
    bool midpoint = true;
    double angle = 0;  // degrees; 0: only while Ctrl is held (15)
    bool inFace = false;  // points inside faces without holding Option; each Knife starts with No
};
KnifeOptions& rememberedKnife()
{
    static KnifeOptions o;
    return o;
}

class KnifeCommand : public Command {
public:
    const char* name() const override { return "Knife"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_opt = rememberedKnife();  // this run's copy; written back when it cuts
        m_opt.inFace = false;
        for (const ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && cuttable(*o)) {
                m_target = id;
                break;
            }
        std::string msg;
        for (const std::string& w : words(args)) {
            Step s = text(ctx, w);
            if (s.state != Step::State::Continue) return s;
            if (!s.message.empty()) msg = s.message;
        }
        return more(prompt(), msg);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        switch (in.kind) {
        case Input::Kind::Escape: return cancelled();
        case Input::Kind::Enter: return finish(ctx);
        case Input::Kind::Text: return text(ctx, in.text);
        case Input::Kind::Point: {
            if (ctx.cursorRay) return addByRay(ctx, *ctx.cursorRay);
            return addByPlace(ctx, in.point, in.object);
        }
        case Input::Kind::Edge:
        case Input::Kind::Face: return addByPlace(ctx, in.point, in.object);
        default: return more(prompt());
        }
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        ObjectId id = m_target;
        KnifeSpot hover;
        if (ctx.cursorRay && !m_closed) {
            if (!id) id = nearestByRay(ctx, *ctx.cursorRay);
            if (const Seen* s = id ? seenFor(ctx.doc, id) : nullptr) hover = pickOn(ctx, *s, *ctx.cursorRay);
        }
        const Seen* on = id ? seenFor(ctx.doc, id) : nullptr;
        if (!on) return pv;
        const SubDNet& net = on->net;
        std::vector<KnifeSpot> path = m_path;
        if (hover) path.push_back(hover);
        PreviewMarks cut;
        cut.color = ON_Color(232, 71, 43);
        cut.width = 2.6f;
        if (path.size() >= 2) {
            // The cut made on a copy and looked at where the object shows: on a smooth SubD the new edges' limit curves,
            // so the line is drawn where it will lie after the cut.
            SubDNet after = net;
            KnifeMade made;
            std::string report, why;
            KnifeSettings how;
            how.through = m_opt.through;
            if (knifeCut(after, path, m_closed, hover ? viewNow(ctx) : viewFor(ctx), how, symmetricCopies(ctx.doc, id), made, report, why)) {
                KnifeLook look = knifeLook(after, made, on->skin);
                for (const auto& l : look.lines) {
                    ON_Polyline pl;
                    for (const auto& p : l) pl.Append(p);
                    cut.curves.push_back(std::make_shared<ON_PolylineCurve>(pl));
                }
                cut.dots = std::move(look.dots);
            }
        }
        for (const auto& s : m_path) pv.markers.push_back(on->skin.seen(net, s));
        std::string angle;
        if (hover) {
            const ON_3dPoint at = on->skin.seen(net, hover);
            if (!m_path.empty()) {
                // The rubber band from the last point to the cursor (dashed): the cut follows it on the surface.
                const ON_3dPoint last = pv.markers.back();
                pv.guides.push_back({last, at});
                const KnifeView view = viewNow(ctx);
                if (angleNow(ctx) > 0 && view.set) {
                    const ON_2dPoint a = view.screen(last), b = view.screen(at);
                    const double deg = std::atan2(b.y - a.y, b.x - a.x) * 180.0 / ON_PI;
                    angle = ", " + num(std::round(deg * 100) / 100) + "°";
                }
            }
            PreviewMarks h;
            h.color = hover.kind == KnifeSpot::Kind::Vertex ? ON_Color(40, 170, 60)
                      : hover.kind == KnifeSpot::Kind::Edge  ? ON_Color(31, 111, 235)
                                                             : ON_Color(232, 71, 43);
            h.width = 3.4f;
            h.dots.push_back(at);
            pv.marks.push_back(std::move(h));
        }
        pv.marks.push_back(std::move(cut));
        pv.readout = std::to_string(m_path.size()) + (m_path.size() == 1 ? " point" : " points");
        if (m_closed) pv.readout += ", closed";
        pv.readout += angle;
        if (hover) pv.readout += hover.kind == KnifeSpot::Kind::Vertex ? " (vertex)" : hover.kind == KnifeSpot::Kind::Edge ? " (edge)" : " (face)";
        return pv;
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (m_closed) p.text = "Loop closed: Enter cuts, Undo (Backspace) opens it again";
        else if (m_path.empty()) p.text = "Knife: click points on the edges and vertices of a SubD or mesh, anywhere along an edge (hold Option for a point inside a face)";
        else p.text = "Next point (Enter cuts, Esc cancels, Undo / Backspace takes the last point back; hold Option: inside a face, Ctrl: angle steps, Shift: no midpoint)";
        p.options = {{"Through", m_opt.through ? "Yes" : "No"},
                     {"Midpoint", m_opt.midpoint ? "Yes" : "No"},
                     {"Angle", num(m_opt.angle)},
                     {"InFace", m_opt.inFace ? "Yes" : "No"}};
        if (m_path.size() >= 3 && !m_closed) p.options.push_back({"Close", ""});
        if (!m_path.empty()) p.options.push_back({"Undo", ""});
        p.wantsRay = true;
        p.noSnap = true;
        p.backspaceTyped = "Undo";
        return p;
    }
    // The view clicks are seen in (unset for typed points).
    KnifeView viewFor(const CommandContext& ctx) const
    {
        if (!m_clicked || !ctx.viewNamed) return {};
        const auto v = ctx.viewNamed("");
        return v ? knifeView(*v) : KnifeView{};
    }
    KnifeView viewNow(const CommandContext& ctx) const
    {
        const auto v = ctx.viewNamed ? ctx.viewNamed("") : std::nullopt;
        return v ? knifeView(*v) : KnifeView{};
    }
    // An object's net and how it is seen (the smooth surface, or the net itself when that is what shows), worked out once
    // for as long as the object and the way it is shown stay the same.
    struct Seen {
        std::shared_ptr<const ON_Geometry> geometry;
        unsigned generation = 0;
        bool smooth = false;
        SubDNet net;
        KnifeSkin skin;
    };
    const Seen* seenFor(const Document& doc, ObjectId id) const
    {
        const Object* o = doc.find(id);
        if (!o) return nullptr;
        const bool smooth = ON_SubD::Cast(o->geometry.get()) && !subdNetShown(doc, *o);
        const auto it = m_seen.find(id);
        if (it != m_seen.end() && it->second.geometry == o->geometry && it->second.smooth == smooth &&
            (!smooth || it->second.generation == subdViewGeneration()))
            return &it->second;
        Seen s;
        if (!netOfObject(*o, s.net)) return nullptr;
        s.geometry = o->geometry;
        s.generation = subdViewGeneration();
        s.smooth = smooth;
        s.skin = knifeSkin(s.net, o->geometry, smooth);
        return &(m_seen[id] = std::move(s));
    }
    const SubDNet* netFor(const Document& doc, ObjectId id) const
    {
        const Seen* s = seenFor(doc, id);
        return s ? &s->net : nullptr;
    }
    bool midpointNow(const CommandContext& ctx) const
    {
        const bool flip = (ctx.held() & CommandContext::HeldShift) != 0;
        return m_opt.midpoint != flip;
    }
    double angleNow(const CommandContext& ctx) const
    {
        if (m_opt.angle > 0) return m_opt.angle;
        return (ctx.held() & CommandContext::HeldControl) ? 15.0 : 0.0;
    }
    KnifeSpot pickOn(const CommandContext& ctx, const Seen& on, const ON_Line& ray, double* depth = nullptr, double* gap = nullptr) const
    {
        KnifeAim how;
        how.midpoint = midpointNow(ctx);
        how.inFace = m_opt.inFace || (ctx.held() & CommandContext::HeldOption) != 0;
        if (!m_path.empty()) {
            how.angle = angleNow(ctx);
            how.last = on.skin.seen(on.net, m_path.back());
        }
        return knifeAim(on.net, on.skin, viewNow(ctx), ray, ctx.pixelSize, how, depth, gap);
    }
    // The object under the sight line, the nearest the viewer; when it meets none, the one with an edge or a point
    // nearest it (the rim of an open sheet, a silhouette).
    ObjectId nearestByRay(const CommandContext& ctx, const ON_Line& ray) const
    {
        ObjectId hit = 0, beside = 0;
        double bestDepth = 1e300, bestGap = 1e300;
        for (const Object& o : ctx.doc.objects()) {
            if (!cuttable(o) || !ctx.doc.isVisible(o)) continue;
            const ON_BoundingBox box = o.geometry->BoundingBox();
            const ON_3dPoint c = box.Center();
            const double px = ctx.pixelSize ? ctx.pixelSize(c) : 0;
            if (c.DistanceTo(ray.ClosestPointTo(c)) > 0.5 * box.Diagonal().Length() * 1.01 + 20 * std::max(px, 0.0)) continue;
            const Seen* s = seenFor(ctx.doc, o.id);
            if (!s) continue;
            double depth = 1e300, gap = 1e300;
            const KnifeSpot spot = pickOn(ctx, *s, ray, &depth, &gap);
            if (depth < bestDepth) bestDepth = depth, hit = o.id;
            if (spot && gap < bestGap) bestGap = gap, beside = o.id;
        }
        return hit ? hit : beside;
    }
    // Close the loop when the new spot is the first one again.
    Step add(CommandContext& ctx, const KnifeSpot& s, double closeTol, std::string note = {})
    {
        const Seen* on = seenFor(ctx.doc, m_target);
        // Two vertices are one point only when they are the same vertex (close together in a dense net they are not).
        auto same = [&](const KnifeSpot& a, const KnifeSpot& b) {
            if (a.kind == KnifeSpot::Kind::Vertex && b.kind == KnifeSpot::Kind::Vertex) return a.v == b.v;
            return on ? on->skin.seen(on->net, a).DistanceTo(on->skin.seen(on->net, b)) <= closeTol : a.at.DistanceTo(b.at) <= closeTol;
        };
        if (m_closed) return more(prompt(), "The loop is closed: Enter cuts, Undo opens it again.");
        if (m_path.size() >= 3 && same(s, m_path.front())) {
            m_closed = true;
            return more(prompt(), "Loop closed.");
        }
        if (!m_path.empty() && same(s, m_path.back())) return more(prompt(), "That is the last point again.");
        m_path.push_back(s);
        return more(prompt(), note);
    }
    Step addByRay(CommandContext& ctx, const ON_Line& ray)
    {
        const ObjectId id = m_target ? m_target : nearestByRay(ctx, ray);
        if (!id) return more(prompt(), "Click on a SubD or a mesh.");
        const Seen* on = seenFor(ctx.doc, id);
        if (!on) return cancelled("The knife cuts SubD objects and meshes.");
        double depth = 1e300;
        const KnifeSpot s = pickOn(ctx, *on, ray, &depth);
        if (!s)
            return more(prompt(), depth < 1e300 ? "No edge or vertex near there: click nearer to one, or hold Option (InFace=Yes) for a point inside the face."
                                                : "That misses the object.");
        m_target = id;
        m_clicked = true;
        double px = ctx.pixelSize ? ctx.pixelSize(on->skin.seen(on->net, s)) : 0;
        if (!(px > 0)) px = 0.002 * knifeNetSize(on->net);
        return add(ctx, s, 10 * px);
    }
    Step addByPlace(CommandContext& ctx, const ON_3dPoint& p, std::uint64_t object)
    {
        if (!p.IsValid()) return more(prompt());
        if (!m_target && object)
            if (const Object* o = ctx.doc.find(object); o && cuttable(*o)) m_target = object;
        if (!m_target) {
            // The object nearest the point.
            double bd = 1e300;
            for (const Object& o : ctx.doc.objects()) {
                if (!cuttable(o) || !ctx.doc.isVisible(o)) continue;
                const SubDNet* net = netFor(ctx.doc, o.id);
                double off = 0;
                if (net && knifeLocate(*net, p, 0, &off) && off < bd) bd = off, m_target = o.id;
            }
            if (!m_target) return cancelled("Knife: no SubD or mesh to cut.");
        }
        const SubDNet* net = netFor(ctx.doc, m_target);
        if (!net) return cancelled("The knife cuts SubD objects and meshes.");
        const double size = knifeNetSize(*net);
        const double tol = std::max(ctx.doc.absoluteTolerance(), 1e-6 * size);
        double off = 0;
        const KnifeSpot s = knifeLocate(*net, p, tol, &off);
        if (!s) return more(prompt(), "That point is not near the object.");
        std::string note;
        if (off > tol) note = "The point is " + num(off) + " off the " + std::string(isSubD(ctx) ? "control net" : "mesh") + ": taken at the nearest place on it.";
        return add(ctx, s, tol, note);
    }
    bool isSubD(const CommandContext& ctx) const
    {
        const Object* o = ctx.doc.find(m_target);
        return o && ON_SubD::Cast(o->geometry.get());
    }
    Step text(CommandContext& ctx, const std::string& t)
    {
        const auto [k, v] = keyValue(t);
        if (startsWith("Through", k) && k.size() >= 2) {
            if (v.empty()) m_opt.through = !m_opt.through;
            else if (const auto b = yesNo(v)) m_opt.through = *b;
            else return more(prompt(), "Through is Yes or No.");
            return more(prompt());
        }
        if (startsWith("Midpoint", k) && k.size() >= 2) {
            if (v.empty()) m_opt.midpoint = !m_opt.midpoint;
            else if (const auto b = yesNo(v)) m_opt.midpoint = *b;
            else return more(prompt(), "Midpoint is Yes or No.");
            return more(prompt());
        }
        if (startsWith("InFace", k) && k.size() >= 2) {
            if (v.empty()) m_opt.inFace = !m_opt.inFace;
            else if (const auto b = yesNo(v)) m_opt.inFace = *b;
            else return more(prompt(), "InFace is Yes or No.");
            return more(prompt());
        }
        if (startsWith("Angle", k) && k.size() >= 2) {
            if (v.empty()) m_opt.angle = m_opt.angle > 0 ? 0 : 15;
            else if (const auto d = parseNumber(v); d && *d >= 0 && *d < 180) m_opt.angle = *d;
            else return more(prompt(), "Angle is a step in degrees (0: only while Ctrl is held).");
            return more(prompt());
        }
        if (v.empty() && startsWith("Undo", k) && k.size() >= 2) {
            if (m_closed) m_closed = false;
            else if (!m_path.empty()) m_path.pop_back();
            return more(prompt());
        }
        if (v.empty() && startsWith("Close", k) && k.size() >= 2) {
            if (m_path.size() < 3) return more(prompt(), "A loop needs three points or more.");
            m_closed = true;
            return more(prompt());
        }
        if (t.find('@') != std::string::npos) {
            if (!m_target) return more(prompt(), "Select the SubD or mesh first (or give a point on it), then name its parts.");
            const Object* o = ctx.doc.find(m_target);
            const SubDNet* net = netFor(ctx.doc, m_target);
            std::string why;
            const auto s = o && net ? spotOfPart(*o, *net, t, why) : std::nullopt;
            if (!s || !*s) return more(prompt(), why.empty() ? "Parts are named vertex@N, edge@N or face@N." : why);
            return add(ctx, *s, 1e-9 * knifeNetSize(*net));
        }
        if (const auto p = parsePoint(t, ctx.cplane, ctx.lastPoint)) return addByPlace(ctx, *p, 0);
        return more(prompt(), "Unknown option or point: " + t);
    }
    Step finish(CommandContext& ctx)
    {
        if (m_path.size() < 2 || !m_target) return cancelled("Knife: give two points or more to cut along.");
        const Object* o = ctx.doc.find(m_target);
        SubDNet net;
        if (!o || !netOfObject(*o, net)) return cancelled("The knife cuts SubD objects and meshes.");
        KnifeSettings how;
        how.through = m_opt.through;
        KnifeMade made;
        std::string report, why;
        if (!knifeCut(net, m_path, m_closed, viewFor(ctx), how, symmetricCopies(ctx.doc, m_target), made, report, why))
            return cancelled("Knife: " + why);
        if (!putBack(ctx.doc, m_target, net, made, why)) return cancelled("Knife: " + why);
        rememberedKnife() = m_opt;
        return done("Knife: " + report + (why.empty() ? std::string() : " " + why));
    }

    KnifeOptions m_opt;
    ObjectId m_target = 0;
    std::vector<KnifeSpot> m_path;
    bool m_closed = false;
    bool m_clicked = false;  // a point came from a click (the cut then follows the view)
    mutable std::map<ObjectId, Seen> m_seen;
};

// ---------------------------------------------------------------- KnifeProject

struct ProjectOptions {
    std::string direction = "View";  // View, CPlane, X, Y, Z
    bool through = false;
};
ProjectOptions& rememberedProject()
{
    static ProjectOptions o;
    return o;
}

class KnifeProjectCommand : public Command {
public:
    const char* name() const override { return "KnifeProject"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_opt = rememberedProject();
        for (const std::string& w : words(args))
            if (!option(w)) return cancelled("KnifeProject: unknown option " + w + ".");
        takeSelection(ctx);
        if (!m_curves.empty() && !m_targets.empty()) {
            if (!ctx.optionsWaiting) return run(ctx);
            Prompt p = prompt();
            p.enterAfterOptions = true;
            return more(p);
        }
        if (!m_curves.empty()) m_stage = Stage::Targets, ctx.doc.clearSelection();
        return more(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancelled();
        if (in.kind == Input::Kind::Text) {
            if (!option(in.text)) return more(prompt(), "Unknown option.");
            return more(prompt());
        }
        if (in.kind != Input::Kind::Enter) return more(prompt());
        takeSelection(ctx);
        if (m_stage == Stage::Curves) {
            if (m_curves.empty()) return cancelled("KnifeProject: no curves selected.");
            if (!m_targets.empty()) return run(ctx);
            m_stage = Stage::Targets;
            ctx.doc.clearSelection();
            return more(prompt());
        }
        if (m_targets.empty()) return cancelled("KnifeProject: no SubD or mesh selected.");
        return run(ctx);
    }

private:
    enum class Stage { Curves, Targets };
    Prompt prompt() const
    {
        Prompt p;
        p.selectObjects = true;
        if (m_stage == Stage::Curves) {
            p.text = "Select curves to cut along (Enter when done)";
            p.selectKinds = SelectCurves;
        } else {
            p.text = "Select the SubD or mesh to cut (Enter when done)";
            p.selectKinds = SelectSubD | SelectMeshes;
        }
        p.options = {{"Direction", m_opt.direction, {"View", "CPlane", "X", "Y", "Z"}}, {"Through", m_opt.through ? "Yes" : "No"}};
        return p;
    }
    bool option(const std::string& t)
    {
        const auto [k, v] = keyValue(t);
        if (startsWith("Direction", k) && k.size() >= 2) {
            static const char* dirs[] = {"View", "CPlane", "X", "Y", "Z"};
            if (v.empty()) {
                size_t i = 0;
                while (i < 5 && m_opt.direction != dirs[i]) ++i;
                m_opt.direction = dirs[(i + 1) % 5];
                return true;
            }
            for (const char* d : dirs)
                if (lower(v) == lower(d)) {
                    m_opt.direction = d;
                    return true;
                }
            return false;
        }
        if (startsWith("Through", k) && k.size() >= 2) {
            if (v.empty()) m_opt.through = !m_opt.through;
            else if (const auto b = yesNo(v)) m_opt.through = *b;
            else return false;
            return true;
        }
        return false;
    }
    void takeSelection(CommandContext& ctx)
    {
        for (const ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            if (ON_Curve::Cast(o->geometry.get())) {
                if (std::find(m_curves.begin(), m_curves.end(), id) == m_curves.end()) m_curves.push_back(id);
            } else if (cuttable(*o)) {
                if (std::find(m_targets.begin(), m_targets.end(), id) == m_targets.end()) m_targets.push_back(id);
            }
        }
    }
    ON_3dVector direction(const CommandContext& ctx) const
    {
        if (m_opt.direction == "X") return -ON_3dVector::XAxis;
        if (m_opt.direction == "Y") return -ON_3dVector::YAxis;
        if (m_opt.direction == "Z") return -ON_3dVector::ZAxis;
        if (m_opt.direction == "View" && ctx.viewNamed)
            if (const auto v = ctx.viewNamed("")) return v->forward;
        return -ctx.cplane.zaxis;
    }
    Step run(CommandContext& ctx)
    {
        const ON_3dVector dir = direction(ctx);
        const KnifeView view = knifeViewAlong(dir);
        int cutObjects = 0, cuts = 0;
        size_t newPoints = 0;
        std::string why, notes;
        for (const ObjectId id : m_targets) {
            const Object* o = ctx.doc.find(id);
            SubDNet net;
            bool sd = false;
            if (!o || !netOfObject(*o, net, &sd)) continue;
            KnifeSettings how;
            how.through = m_opt.through;
            how.keepInner = !sd;  // a SubD's net cut straight from edge to edge (no points inside its faces)
            const auto copies = symmetricCopies(ctx.doc, id);
            KnifeMade all;
            bool any = false;
            for (const ObjectId cid : m_curves) {
                const Object* co = ctx.doc.find(cid);
                const ON_Curve* c = co ? ON_Curve::Cast(co->geometry.get()) : nullptr;
                if (!c) continue;
                for (const auto& [path, closed] : projectedPaths(net, *c, view)) {
                    KnifeMade made;
                    std::string report, w;
                    if (!knifeCut(net, path, closed, view, how, copies, made, report, w)) {
                        why = w;
                        continue;
                    }
                    any = true;
                    ++cuts;
                    newPoints += made.points.size();
                    all.edges.insert(all.edges.end(), made.edges.begin(), made.edges.end());
                    if (report.find(" left out") != std::string::npos || report.find("no way") != std::string::npos)
                        notes = report.substr(report.find('.') + 1);
                }
            }
            if (!any) continue;
            std::string w;
            if (!putBack(ctx.doc, id, net, all, w)) {
                why = w;
                continue;
            }
            ++cutObjects;
        }
        if (!cutObjects) return cancelled("KnifeProject: nothing cut." + (why.empty() ? std::string(" The curves do not lie over the object along the direction.") : " " + why));
        rememberedProject() = m_opt;
        return done("KnifeProject (" + m_opt.direction + "): " + std::to_string(cuts) + (cuts == 1 ? " cut, " : " cuts, ") +
                    std::to_string(newPoints) + " new points in " + std::to_string(cutObjects) + (cutObjects == 1 ? " object." : " objects.") + notes);
    }
    // The curve sampled and each point dropped onto the net along the view: runs of points that land on it (a curve
    // partly off the object gives open runs), closed when the whole closed curve lands.
    static std::vector<std::pair<std::vector<KnifeSpot>, bool>> projectedPaths(const SubDNet& net, const ON_Curve& c, const KnifeView& view)
    {
        std::vector<std::pair<std::vector<KnifeSpot>, bool>> out;
        double len = 0;  // by a fine polyline (enough to choose how many samples)
        {
            const ON_Interval d = c.Domain();
            ON_3dPoint prev = c.PointAt(d.Min());
            for (int i = 1; i <= 256; ++i) {
                const ON_3dPoint q = c.PointAt(d.ParameterAt(i / 256.0));
                len += q.DistanceTo(prev);
                prev = q;
            }
        }
        std::vector<int> all;
        for (int f = 0; f < int(net.faces.size()); ++f) all.push_back(f);
        const double edge = std::max(meanEdgeLength(net, all), 1e-9);
        const bool closed = c.IsClosed();
        const int n = std::clamp(int(std::ceil(len / (0.25 * edge))), closed ? 32 : 8, 2000);
        const ON_Interval dom = c.Domain();
        const double size = knifeNetSize(net);
        ON_BoundingBox box;
        for (const auto& q : net.pts) box.Set(q, box.IsValid());
        const ON_3dPoint middle = box.Center();
        std::vector<KnifeSpot> run;
        bool missed = false;
        KnifePick how;
        how.snapParts = false;
        for (int i = 0; i < (closed ? n : n + 1); ++i) {
            double t = dom.ParameterAt(double(i) / n);
            if (!closed && i == n) t = dom.Max();
            const ON_3dPoint p = c.PointAt(t);
            // From behind the object (whichever side of it the curve lies), along the view.
            const double back = p.DistanceTo(middle) + 2 * size;
            KnifeSpot s = knifeRayPick(net, ON_Line(p - back * view.forward, p + back * view.forward), {}, how);
            if (!s) {
                missed = true;
                if (run.size() >= 2) out.push_back({run, false});
                run.clear();
                continue;
            }
            run.push_back(s);
        }
        if (run.size() >= 2) {
            if (!missed && closed) out.push_back({run, true});
            else if (missed && closed && !out.empty() && !out.front().second) {
                // The run at the end goes on into the run at the start (the curve's seam lies on the object).
                run.insert(run.end(), out.front().first.begin(), out.front().first.end());
                out.front().first = run;
            } else out.push_back({run, false});
        }
        return out;
    }

    ProjectOptions m_opt;
    Stage m_stage = Stage::Curves;
    std::vector<ObjectId> m_curves, m_targets;
};

}  // namespace

void knifeResetOptions()
{
    rememberedKnife() = {};
    rememberedProject() = {};
}

}  // namespace dn

DN_COMMAND("Knife", dn::KnifeCommand())
DN_COMMAND("KnifeProject", dn::KnifeProjectCommand())
