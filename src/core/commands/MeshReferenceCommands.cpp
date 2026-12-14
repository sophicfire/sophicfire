// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39N (docs/commands/batch39_plan.md): a mesh as a reference mass. SetReference marks objects as only a reference
// (see-through, locked, left out of check / relations / ExportAll / scoring); AlignReference turns, sizes and places
// them in one undo step; MeshFit fits a plane, cylinder, sphere or cone to a region of a mesh (and makes it with
// Create=Yes); MeshRegions lists a mesh's big smooth regions and what each is like. Options are typed Name=Value (as the
// MCP tool reference_mesh gives them); with none the commands work on the selection.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/MeshFit.h"
#include "core/MeshSkeleton.h"
#include "core/ReferenceOrient.h"
#include "core/ThroughPoints.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.4g", std::abs(v) < 1e-9 ? 0.0 : v);
    return b;
}
std::string pt(const ON_3dPoint& p) { return "(" + num(p.x) + ", " + num(p.y) + ", " + num(p.z) + ")"; }

std::vector<double> numbers(const std::string& s)
{
    std::vector<double> out;
    std::string t = s;
    for (char& c : t)
        if (c == ',' || c == '[' || c == ']' || c == '(' || c == ')' || c == ';') c = ' ';
    std::istringstream in(t);
    double v;
    while (in >> v) out.push_back(v);
    return out;
}

// "1,2,5-9" -> 1 2 5 6 7 8 9
std::vector<int> indexList(const std::string& s)
{
    std::vector<int> out;
    std::string t = s;
    for (char& c : t)
        if (c == ',' || c == '[' || c == ']' || c == ';') c = ' ';
    std::istringstream in(t);
    std::string w;
    while (in >> w) {
        const size_t dash = w.find('-', 1);
        if (dash != std::string::npos) {
            const int a = std::atoi(w.substr(0, dash).c_str()), b = std::atoi(w.substr(dash + 1).c_str());
            for (int i = a; i <= b && out.size() < 5000000; ++i) out.push_back(i);
        } else out.push_back(std::atoi(w.c_str()));
    }
    return out;
}

bool yes(const std::string& v)
{
    const std::string l = lower(v);
    return l == "yes" || l == "true" || l == "on" || l == "y" || l == "1";
}

Step cont(Prompt p) { return {Step::State::Continue, std::move(p), {}}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step refuse(std::string msg) { return {Step::State::Cancelled, {}, std::move(msg)}; }

// A command that takes Name=Value options (with its name, typed at its prompt, or as args) and runs on Enter, or at once
// when started with nothing waiting.
class OptionCommand : public Command {
public:
    Step start(CommandContext& ctx, const std::string& args) override
    {
        take(args);
        if (ctx.optionsWaiting) {
            Prompt p = promptOf();
            p.enterAfterOptions = true;
            return cont(p);
        }
        return run(ctx);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) return run(ctx);
        if (in.kind == Input::Kind::Text) take(in.text);
        return cont(promptOf());
    }

protected:
    std::map<std::string, std::string> m_opt;  // lower-case name -> value as typed
    std::vector<std::string> m_words;          // words that are not Name=Value
    virtual Step run(CommandContext& ctx) = 0;
    virtual const char* promptText() const = 0;
    virtual std::vector<OptionState> shownOptions() const = 0;
    Prompt promptOf() const
    {
        Prompt p;
        p.text = promptText();
        p.options = shownOptions();
        return p;
    }
    std::string opt(const char* name, const std::string& fallback = {}) const
    {
        const auto it = m_opt.find(lower(name));
        return it == m_opt.end() ? fallback : it->second;
    }
    bool has(const char* name) const { return m_opt.count(lower(name)) != 0; }
    void take(const std::string& text)
    {
        std::istringstream in(text);
        std::string w;
        while (in >> w) {
            const size_t eq = w.find('=');
            if (eq != std::string::npos && eq > 0) m_opt[lower(w.substr(0, eq))] = w.substr(eq + 1);
            else m_words.push_back(w);
        }
    }
    // The objects: Id= / Ids= (a list), else the selection, else `fallback`.
    std::vector<ObjectId> targets(CommandContext& ctx, const std::vector<ObjectId>& fallback, std::string& why) const
    {
        std::vector<ObjectId> ids;
        for (const char* k : {"id", "ids"})
            if (has(k))
                for (int i : indexList(opt(k))) ids.push_back(ObjectId(i));
        for (ObjectId id : ids)
            if (!ctx.doc.find(id)) {
                why = "No object with id " + std::to_string(id) + " (get_scene lists them).";
                return {};
            }
        if (ids.empty()) ids = ctx.doc.selected();
        if (ids.empty()) ids = fallback;
        return ids;
    }
};

std::vector<ObjectId> referenceObjects(const Document& doc)
{
    std::vector<ObjectId> out;
    for (const Object& o : doc.objects())
        if (o.reference) out.push_back(o.id);
    return out;
}

// ---------------------------------------------------------------- SetReference
class SetReferenceCommand : public OptionCommand {
public:
    const char* name() const override { return "SetReference"; }

protected:
    const char* promptText() const override { return "Press Enter to mark the selected objects (or Id=) as a reference"; }
    std::vector<OptionState> shownOptions() const override
    {
        return {{"Reference", on() ? "Yes" : "No"}, {"Visible", opt("visible", "Yes")}, {"Id", opt("id")}};
    }
    bool on() const
    {
        for (const std::string& w : m_words) {
            if (lower(w) == "off" || lower(w) == "no") return false;
            if (lower(w) == "on" || lower(w) == "yes") return true;
        }
        return !has("reference") || yes(opt("reference"));
    }
    Step run(CommandContext& ctx) override
    {
        std::string why;
        // Card 39Z: Visible=No / Yes hides or shows references (Id=, or every reference) and keeps them references: a
        // reference is locked, so select and Hide could not reach it (the chair test turned the reference off, hid it,
        // and marked it again).
        if (has("visible") && !has("reference") && m_words.empty()) {
            const bool show = yes(opt("visible"));
            std::vector<ObjectId> ids = targets(ctx, referenceObjects(ctx.doc), why);
            if (!why.empty()) return refuse(why);
            // Card FIT-D: with no Id= and none of the selected objects a reference (the model being fitted is selected),
            // every reference is meant.
            if (!has("id") && !has("ids") &&
                std::none_of(ids.begin(), ids.end(), [&](ObjectId id) { const Object* o = ctx.doc.find(id); return o && o->reference; }))
                ids = referenceObjects(ctx.doc);
            std::string list;
            int n = 0;
            for (ObjectId id : ids) {
                const Object* o = ctx.doc.find(id);
                if (!o || !o->reference) continue;
                ctx.doc.setState(id, !show, o->locked);
                list += (list.empty() ? "" : ", ") + std::to_string(id);
                ++n;
            }
            if (!n) return refuse("SetReference Visible: no object is a reference (mark one with SetReference Id=5).");
            return done(std::string(show ? "Shown" : "Hidden") + " (still " + (n == 1 ? "a reference" : "references") + "): " + list +
                        (show ? "." : ". SetReference Visible=Yes shows it again."));
        }
        const bool turnOn = on();
        const std::vector<ObjectId> ids = targets(ctx, turnOn ? std::vector<ObjectId>{} : referenceObjects(ctx.doc), why);
        if (!why.empty()) return refuse(why);
        if (ids.empty())
            return refuse(turnOn ? "SetReference: select the objects first, or give Id=5 (a list: Id=5,6)."
                                 : "SetReference: no object is a reference.");
        std::string list;
        for (ObjectId id : ids) {
            ctx.doc.setReference(id, turnOn);
            list += (list.empty() ? "" : ", ") + std::to_string(id);
        }
        if (turnOn)
            return done("Marked " + std::to_string(ids.size()) + (ids.size() == 1 ? " object" : " objects") + " as a reference: " + list +
                        ". Drawn see-through and locked (snaps and measures still reach it); left out of check, relations, ExportAll and "
                        "scoring; get_scene marks it \"reference\". SetReference Reference=No Id=" + list.substr(0, list.find(',')) +
                        " turns it off.");
        return done("No longer a reference (and unlocked): " + list + ".");
    }
};

// ---------------------------------------------------------------- AlignReference
class AlignReferenceCommand : public OptionCommand {
public:
    const char* name() const override { return "AlignReference"; }

protected:
    const char* promptText() const override { return "Press Enter to align (Up= Base= Centre= Height= / Length= / Width= / Longest= / Level=, Mirror=)"; }
    std::vector<OptionState> shownOptions() const override
    {
        return {{"Up", opt("up", "+z")}, {"Base", opt("base", "Yes")}, {"Centre", opt("centre", opt("center", "Origin"))},
                {"Height", opt("height")}, {"Length", opt("length")}, {"Width", opt("width")}, {"Longest", opt("longest")},
                {"Level", opt("level")}, {"Mirror", opt("mirror", "No")}};
    }
    Step run(CommandContext& ctx) override
    {
        std::string why;
        const std::vector<ObjectId> ids = targets(ctx, referenceObjects(ctx.doc), why);
        if (!why.empty()) return refuse(why);
        if (ids.empty()) return refuse("AlignReference: select the objects, give Id=, or mark a reference first (SetReference).");
        AlignRequest req;
        req.up = opt("up", "+z");
        req.base = !has("base") || yes(opt("base"));
        const std::string c = lower(opt("centre", opt("center", "origin")));
        if (c == "keep" || c == "no") req.centre.reset();
        else if (c != "origin") {
            const auto v = numbers(c);
            if (v.size() < 2) return refuse("AlignReference: Centre is Origin, Keep or a point x,y[,z], not " + c + ".");
            req.centre = ON_3dPoint(v[0], v[1], v.size() > 2 ? v[2] : 0);
        }
        int sizes = 0;
        for (const char* k : {"height", "length", "width", "longest"})
            if (has(k)) {
                ++sizes;
                req.sizeAlong = k;
                const auto v = numbers(opt(k));
                req.size = v.empty() ? 0 : v[0];
            }
        // Card 39Y: Level= (the height of the biggest upward-facing area: a seat, a table top) and Mirror=Find / Align.
        OrientRequest o;
        if (has("level")) {
            const auto v = numbers(opt("level"));
            o.level = v.empty() ? 0 : v[0];
            if (!(o.level > 0)) return refuse("AlignReference: Level is a height above 0 (where the biggest upward-facing area should be).");
            ++sizes;
        }
        if (sizes > 1) return refuse("AlignReference: give one of Height=, Length=, Width=, Longest= or Level=.");
        o.align = req;
        o.mirror = lower(opt("mirror", "no"));
        if (o.mirror != "no" && o.mirror != "find" && o.mirror != "align")
            return refuse("AlignReference: Mirror is No, Find (say where the mirror plane is) or Align (turn it onto x = 0).");
        const OrientResult r = orientReference(ctx.doc, ids, o, ctx.cplane.origin.z);
        if (!r.ok) return refuse("AlignReference: " + r.error);
        return done("Aligned " + std::to_string(ids.size()) + (ids.size() == 1 ? " object" : " objects") + ": " + r.text + " One undo step.");
    }
};

// The mesh a fit or listing works on: Id=, else the selected mesh, else the only mesh (or the only reference mesh).
const ON_Mesh* meshFor(CommandContext& ctx, const std::map<std::string, std::string>& opts, ObjectId& id, std::string& why)
{
    id = 0;
    if (auto it = opts.find("id"); it != opts.end()) id = ObjectId(std::atoll(it->second.c_str()));
    if (!id)
        for (ObjectId s : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(s); o && ON_Mesh::Cast(o->geometry.get())) id = s;
    if (!id) {
        std::vector<ObjectId> meshes, refs;
        for (const Object& o : ctx.doc.objects())
            if (ON_Mesh::Cast(o.geometry.get())) {
                meshes.push_back(o.id);
                if (o.reference) refs.push_back(o.id);
            }
        if (refs.size() == 1) id = refs[0];
        else if (meshes.size() == 1) id = meshes[0];
        else {
            why = meshes.empty() ? "There is no mesh in the model." : "Give the mesh: Id=<its id> (get_scene lists them), or select it.";
            return nullptr;
        }
    }
    const Object* o = ctx.doc.find(id);
    if (!o) {
        why = "No object with id " + std::to_string(id) + " (get_scene lists them).";
        return nullptr;
    }
    const ON_Mesh* m = ON_Mesh::Cast(o->geometry.get());
    if (!m || m->FaceCount() == 0) why = "Object " + std::to_string(id) + " is not a mesh (MeshFit and MeshRegions take meshes).";
    return m && m->FaceCount() ? m : nullptr;
}

// ---------------------------------------------------------------- MeshFit
class MeshFitCommand : public OptionCommand {
public:
    const char* name() const override { return "MeshFit"; }

protected:
    const char* promptText() const override { return "Press Enter to fit (Shape= Faces= / Grow= / Near= Radius= / Box= / Where=, Create=)"; }
    std::vector<OptionState> shownOptions() const override
    {
        return {{"Id", opt("id")}, {"Shape", opt("shape", "Auto")}, {"Create", opt("create", "No")}, {"Angle", opt("angle", "20")}};
    }
    Step run(CommandContext& ctx) override
    {
        std::string why;
        ObjectId id = 0;
        const ON_Mesh* m = meshFor(ctx, m_opt, id, why);
        if (!m) return refuse("MeshFit: " + why);
        const double diag = m->BoundingBox().Diagonal().Length();
        const double angle = has("angle") && !numbers(opt("angle")).empty() ? numbers(opt("angle"))[0] : 20.0;
        std::vector<int> faces;
        std::string how;
        if (has("faces")) {
            for (int f : indexList(opt("faces")))
                if (f >= 0 && f < m->FaceCount()) faces.push_back(f);
            how = "the faces given";
        } else if (has("grow")) {
            const auto v = numbers(opt("grow"));
            if (v.size() < 3) return refuse("MeshFit: Grow is a point x,y,z on the mesh.");
            faces = meshGrowRegion(*m, ON_3dPoint(v[0], v[1], v[2]), angle);
            how = "grown from the face nearest " + pt(ON_3dPoint(v[0], v[1], v[2])) + " while the surface turns less than " + num(angle) + " degrees across an edge";
        } else if (has("near")) {
            const auto v = numbers(opt("near"));
            if (v.size() < 3) return refuse("MeshFit: Near is a point x,y,z.");
            const auto r = numbers(opt("radius"));
            const double radius = r.empty() ? 0.05 * diag : r[0];
            faces = meshFacesNear(*m, ON_3dPoint(v[0], v[1], v[2]), radius);
            how = "the faces within " + num(radius) + " of " + pt(ON_3dPoint(v[0], v[1], v[2]));
        } else if (has("box")) {
            const auto v = numbers(opt("box"));
            if (v.size() < 6) return refuse("MeshFit: Box is two corners x0,y0,z0,x1,y1,z1.");
            ON_BoundingBox b;
            b.Set(ON_3dPoint(v[0], v[1], v[2]), false);
            b.Set(ON_3dPoint(v[3], v[4], v[5]), true);
            faces = meshFacesInBox(*m, b);
            how = "the faces whose middles are in the box";
        } else if (has("where")) {
            const std::string w = lower(opt("where"));
            ON_3dVector d;
            if (w == "top" || w == "+z") d = ON_3dVector(0, 0, 1);
            else if (w == "bottom" || w == "-z") d = ON_3dVector(0, 0, -1);
            else if (w == "front" || w == "-y") d = ON_3dVector(0, -1, 0);
            else if (w == "back" || w == "+y") d = ON_3dVector(0, 1, 0);
            else if (w == "left" || w == "-x") d = ON_3dVector(-1, 0, 0);
            else if (w == "right" || w == "+x") d = ON_3dVector(1, 0, 0);
            else return refuse("MeshFit: Where is top, bottom, front, back, left or right (+z, -z, -y, +y, -x, +x).");
            const double a = has("angle") ? angle : 30.0;
            faces = meshFacesFacing(*m, d, a);
            how = "the faces facing " + w + " (within " + num(a) + " degrees)";
        } else {
            faces.resize(size_t(m->FaceCount()));
            for (int i = 0; i < m->FaceCount(); ++i) faces[size_t(i)] = i;
            how = "the whole mesh";
        }
        if (faces.size() < 3) return refuse("MeshFit: the region (" + how + ") has " + std::to_string(faces.size()) + " faces; it needs 3 or more.");
        std::optional<FitShape> want;
        const std::string shape = lower(opt("shape", "auto"));
        if (shape != "auto" && shape != "best") {
            want = fitShapeNamed(shape);
            if (!want) return refuse("MeshFit: Shape is Auto, Plane, Cylinder, Sphere or Cone, not " + opt("shape") + ".");
        }
        const std::vector<ShapeFit> all = fitMeshRegionAll(*m, faces);
        const ShapeFit* chosen = &all[0];
        if (want)
            for (const ShapeFit& f : all)
                if (f.shape == *want) chosen = &f;
        const double area = meshFacesArea(*m, faces);
        std::string text = "MeshFit on mesh " + std::to_string(id) + ": " + std::to_string(faces.size()) + " faces (" + how + "), area " + num(area) + ".\n";
        const bool good = std::string(fitQuality(*chosen)) != "poor";
        text += (want ? "Fitted " : "Best: ") + fitText(*chosen) + "\n";
        if (!good) {
            const ShapeFit* other = nullptr;
            for (const ShapeFit& f : all)
                if (&f != chosen && f.valid) {
                    other = &f;
                    break;
                }
            if (want) {
                text += "This region is not like a " + std::string(fitShapeName(*want)) + ".";
                if (other) text += " The next best is " + std::string(fitShapeName(other->shape)) + " (" + fitQuality(*other) + ").";
            } else
                text += "This region is not like any of the four well: it may be free-form, or take in more than one shape (pick fewer faces: Grow=, or "
                        "Near= with a smaller Radius=).";
            text += "\n";
        }
        text += "Others:";
        for (const ShapeFit& f : all)
            if (&f != chosen) text += "\n  " + fitText(f);
        if (has("create") && yes(opt("create"))) {
            if (!good) return refuse(text + "\nNothing was made: the fit is poor (Create=Yes makes only a good or rough fit).");
            auto b = brepOfFit(*chosen);
            if (!b) return refuse(text + "\nThe " + std::string(fitShapeName(chosen->shape)) + " could not be made.");
            const ObjectId made = ctx.doc.add(*b);
            if (!made) return refuse(text + "\nThe shape could not be added.");
            ctx.doc.setSelection({made});
            text += "\nMade the " + std::string(fitShapeName(chosen->shape)) + ": object " + std::to_string(made) +
                    (chosen->shape == FitShape::Plane ? " (a plane trimmed to the region's outline)." : " (a closed solid over the region's extent).");
        }
        return done(text);
    }
};

ON_3dPoint faceMiddle(const ON_Mesh& m, int f)
{
    const ON_MeshFace& fc = m.m_F[f];
    const int n = fc.IsQuad() ? 4 : 3;
    ON_3dPoint c(0, 0, 0);
    for (int k = 0; k < n; ++k) c += ON_3dPoint(m.m_V[fc.vi[k]]);
    return c / n;
}

// ---------------------------------------------------------------- MeshRegions
class MeshRegionsCommand : public OptionCommand {
public:
    const char* name() const override { return "MeshRegions"; }
    bool recordsUndo() const override { return false; }

protected:
    const char* promptText() const override { return "Press Enter to list the mesh's big regions (Id= Count= Angle=)"; }
    std::vector<OptionState> shownOptions() const override { return {{"Id", opt("id")}, {"Count", opt("count", "10")}, {"Angle", opt("angle", "20")}}; }
    Step run(CommandContext& ctx) override
    {
        std::string why;
        ObjectId id = 0;
        const ON_Mesh* m = meshFor(ctx, m_opt, id, why);
        if (!m) return refuse("MeshRegions: " + why);
        const auto a = numbers(opt("angle", "20"));
        const double angle = a.empty() ? 20 : a[0];
        const auto c = numbers(opt("count", "10"));
        const size_t count = size_t(std::clamp(c.empty() ? 10.0 : c[0], 1.0, 50.0));
        const auto regions = meshSmoothRegions(*m, angle);
        double total = 0;
        std::vector<double> areas;
        for (const auto& r : regions) areas.push_back(meshFacesArea(*m, r)), total += areas.back();
        if (total <= 0) return refuse("MeshRegions: the mesh has no area.");
        std::string text = "MeshRegions on mesh " + std::to_string(id) + " (" + std::to_string(m->FaceCount()) + " faces, area " + num(total) + "): " +
                           std::to_string(regions.size()) + " smooth regions (split where the surface turns more than " + num(angle) +
                           " degrees across an edge); the biggest, by area:\n";
        std::map<std::string, int> kinds;
        double shapedArea = 0, listedArea = 0;
        size_t listed = 0;
        for (size_t i = 0; i < regions.size() && listed < count; ++i) {
            if (areas[i] < 0.01 * total || regions[i].size() < 4) break;
            const auto fits = fitMeshRegionAll(*m, regions[i]);
            const ShapeFit& best = fits[0];
            const std::string q = fitQuality(best);
            const std::string kind = q == "poor" ? "free-form" : fitShapeName(best.shape);
            ++kinds[kind];
            listedArea += areas[i];
            if (q != "poor") shapedArea += areas[i];
            ON_BoundingBox b;
            for (int f : regions[i]) {
                const ON_MeshFace& fc = m->m_F[f];
                for (int k = 0; k < (fc.IsQuad() ? 4 : 3); ++k) b.Set(ON_3dPoint(m->m_V[fc.vi[k]]), true);
            }
            // A point inside the region (the middle of the face nearest its centroid), so Grow= picks it again.
            ON_3dPoint mid(0, 0, 0), seed;
            for (int f : regions[i]) mid += faceMiddle(*m, f);
            mid = mid / double(regions[i].size());
            double closest = 1e300;
            for (int f : regions[i])
                if (const ON_3dPoint c = faceMiddle(*m, f); c.DistanceTo(mid) < closest) closest = c.DistanceTo(mid), seed = c;
            char head[160];
            std::snprintf(head, sizeof head, "%zu. %s (%s), %zu faces, area %s (%.0f%%), box ", listed + 1, kind.c_str(), q.c_str(), regions[i].size(),
                          num(areas[i]).c_str(), 100 * areas[i] / total);
            text += head + pt(b.m_min) + " to " + pt(b.m_max) + "\n   " + fitText(best) + "\n   again: MeshFit Id=" + std::to_string(id) + " Grow=" +
                    num(seed.x) + "," + num(seed.y) + "," + num(seed.z) + (angle != 20 ? " Angle=" + num(angle) : std::string()) + "\n";
            ++listed;
        }
        std::string sum;
        for (const auto& [k, n] : kinds) sum += (sum.empty() ? "" : ", ") + std::to_string(n) + " " + k + (n == 1 ? "" : (k == "sphere" ? "s" : "s"));
        char tail[200];
        std::snprintf(tail, sizeof tail, "Listed %zu regions, %.0f%% of the area: %s; %.0f%% of the area is in basic shapes.", listed,
                      100 * listedArea / total, sum.c_str(), 100 * shapedArea / total);
        text += tail;
        if (shapedArea < 0.5 * total)
            text += "\nThis mesh does not split cleanly into basic shapes (less than half its area fits one): fit picked parts with MeshFit "
                    "(Grow=, Near=), try a larger Angle=, or for an organic form go QuadRemesh -> SubD -> NURBS.";
        return done(text);
    }
};

// ---------------------------------------------------------------- MeshSkeleton (card 39Y)
std::function<bool(double)> progressOf(const CommandContext& ctx, std::string what)
{
    if (!ctx.progress) return {};
    auto f = ctx.progress;
    return [f, what](double x) { return f(what, x); };
}
void progressDone(const CommandContext& ctx)
{
    if (ctx.progress) ctx.progress("", 1);
}

// A centre line every so many points, evenly along the branch.
std::vector<ON_3dPoint> evenly(const std::vector<ON_3dPoint>& p, int n)
{
    std::vector<double> acc(p.size(), 0);
    for (size_t i = 1; i < p.size(); ++i) acc[i] = acc[i - 1] + p[i - 1].DistanceTo(p[i]);
    std::vector<ON_3dPoint> out;
    if (p.size() < 2 || acc.back() <= 0) return p;
    for (int k = 0; k < n; ++k) {
        const double at = acc.back() * double(k) / double(n - 1);
        size_t i = size_t(std::lower_bound(acc.begin(), acc.end(), at) - acc.begin());
        i = std::clamp<size_t>(i, 1, p.size() - 1);
        const double span = acc[i] - acc[i - 1];
        const double t = span > 0 ? (at - acc[i - 1]) / span : 0;
        out.push_back(p[i - 1] + t * (p[i] - p[i - 1]));
    }
    return out;
}

class MeshSkeletonCommand : public OptionCommand {
public:
    const char* name() const override { return "MeshSkeleton"; }

protected:
    const char* promptText() const override { return "Press Enter to find the mesh's centre lines and sections (Id= Cells= Sections= Points= Create=)"; }
    std::vector<OptionState> shownOptions() const override
    {
        return {{"Id", opt("id")}, {"Cells", opt("cells", "160")}, {"Sections", opt("sections", "3")}, {"Points", opt("points", "No")},
                {"Create", opt("create", "No")}};
    }
    bool recordsUndo() const override { return has("create") && yes(opt("create")); }
    Step run(CommandContext& ctx) override
    {
        std::string why;
        ObjectId id = 0;
        const ON_Mesh* m = meshFor(ctx, m_opt, id, why);
        if (!m) return refuse("MeshSkeleton: " + why);
        SkeletonSettings s;
        if (const auto v = numbers(opt("cells")); !v.empty()) s.cells = int(std::clamp(v[0], 16.0, 400.0));
        if (const auto v = numbers(opt("voxel")); !v.empty() && v[0] > 0) s.voxel = v[0];
        if (const auto v = numbers(opt("sections")); !v.empty()) s.sectionsPerBranch = int(std::clamp(v[0], 1.0, 9.0));
        const MeshSkeletonResult r = meshSkeleton(*m, s, progressOf(ctx, "Finding centre lines"));
        progressDone(ctx);
        if (!r.ok) return refuse("MeshSkeleton on mesh " + std::to_string(id) + ": " + r.why);
        std::string text = "MeshSkeleton on mesh " + std::to_string(id) + ": " + skeletonText(r);
        const bool points = has("points") && yes(opt("points"));
        if (points) {
            text += "\nCentre-line points (evenly along each branch):";
            for (size_t i = 0; i < r.branches.size() && i < 60; ++i) {
                const auto& b = r.branches[i];
                const int n = int(std::clamp(b.length / (4 * r.voxel), 3.0, 12.0));
                text += "\n  b" + std::to_string(i) + ":";
                for (const auto& p : evenly(b.points, n)) text += " " + num(p.x) + "," + num(p.y) + "," + num(p.z);
            }
        }
        if (has("create") && yes(opt("create"))) {
            // Card 77F: the options are read after the runner asked recordsUndo(), so the step begins here (without it
            // Undo took back whatever came before, and the curves stayed).
            ctx.doc.beginUndo(name());
            std::vector<ObjectId> made;
            for (size_t i = 0; i < r.branches.size(); ++i) {
                const auto& b = r.branches[i];
                const bool loop = b.from == b.to && b.points.front().DistanceTo(b.points.back()) < 2 * r.voxel;
                const int n = int(std::clamp(b.length / (3 * r.voxel), 4.0, 40.0));
                std::vector<ON_3dPoint> pts = evenly(b.points, n);
                if (loop) pts.pop_back();
                auto c = curveFromPoints(pts, 3, true, loop);
                if (!c) continue;
                const ObjectId cid = ctx.doc.add(*c);
                if (!cid) continue;
                ctx.doc.setObjectName(cid, "skeleton b" + std::to_string(i));
                made.push_back(cid);
            }
            // Card 39Y round 2: each plate's outline (its mid-plane's cut), named "plate p<n>".
            for (size_t i = 0; i < r.plates.size(); ++i) {
                if (r.plates[i].outline.size() < 4) continue;
                ON_Polyline poly;
                for (const auto& p : r.plates[i].outline) poly.Append(p);
                const ObjectId cid = ctx.doc.add(ON_PolylineCurve(poly));
                if (!cid) continue;
                ctx.doc.setObjectName(cid, "plate p" + std::to_string(i));
                made.push_back(cid);
            }
            ctx.doc.setSelection(made);
            std::string list;
            for (ObjectId c : made) list += (list.empty() ? "" : ", ") + std::to_string(c);
            text += "\nMade " + std::to_string(made.size()) + " curves (centre lines named \"skeleton b<n>\", plate outlines \"plate p<n>\", selected): " + list +
                    ". MultiPipe on the centre lines (with the radii above at its nodes) makes a SubD frame; a plate outline extruded by its "
                    "thickness (ExtrudeCrv Solid=Yes) makes the plate; one undo step.";
        } else if (!points)
            text += "\nPoints=Yes lists each branch's centre-line points; Create=Yes makes them curves (for MultiPipe, Sweep, Pipe).";
        return done(text);
    }
};

// ---------------------------------------------------------------- MeshSections (card 39Y)
class MeshSectionsCommand : public OptionCommand {
public:
    const char* name() const override { return "MeshSections"; }

protected:
    const char* promptText() const override { return "Press Enter to cut the mesh (Id= X= / Y= / Z= heights, or Plane=ox,oy,oz,nx,ny,nz; Points= Create=)"; }
    std::vector<OptionState> shownOptions() const override
    {
        return {{"Id", opt("id")}, {"X", opt("x")}, {"Y", opt("y")}, {"Z", opt("z")}, {"Plane", opt("plane")}, {"Points", opt("points", "0")},
                {"Create", opt("create", "No")}};
    }
    bool recordsUndo() const override { return has("create") && yes(opt("create")); }
    Step run(CommandContext& ctx) override
    {
        std::string why;
        ObjectId id = 0;
        const ON_Mesh* m = meshFor(ctx, m_opt, id, why);
        if (!m) return refuse("MeshSections: " + why);
        std::vector<std::pair<std::string, ON_Plane>> planes;
        const char* axes[3] = {"x", "y", "z"};
        for (int a = 0; a < 3; ++a)
            for (double v : numbers(opt(axes[a]))) {
                ON_3dPoint o(0, 0, 0);
                ON_3dVector n(0, 0, 0);
                o[a] = v, n[a] = 1;
                ON_Plane pl(o, n);
                if (a == 2) pl = ON_Plane(o, ON_3dVector(1, 0, 0), ON_3dVector(0, 1, 0));
                planes.emplace_back(std::string(axes[a]) + " = " + num(v), pl);
            }
        if (has("plane")) {
            const auto v = numbers(opt("plane"));
            if (v.size() != 6) return refuse("MeshSections: Plane is a point and a normal, ox,oy,oz,nx,ny,nz.");
            const ON_3dVector n(v[3], v[4], v[5]);
            if (n.Length() <= 0) return refuse("MeshSections: the plane's normal has no length.");
            planes.emplace_back("plane through " + pt(ON_3dPoint(v[0], v[1], v[2])) + " across (" + num(v[3]) + ", " + num(v[4]) + ", " + num(v[5]) + ")",
                                ON_Plane(ON_3dPoint(v[0], v[1], v[2]), n));
        }
        if (planes.empty()) return refuse("MeshSections: give the planes: Z=30,200,380 (heights), X= / Y= likewise, or Plane=ox,oy,oz,nx,ny,nz.");
        if (planes.size() > 40) return refuse("MeshSections: 40 planes at most at once.");
        const auto pn = numbers(opt("points", "0"));
        const int perLoop = pn.empty() ? 0 : int(std::clamp(pn[0], 0.0, 200.0));
        const bool create = has("create") && yes(opt("create"));
        if (create) ctx.doc.beginUndo(name());  // card 77F: as MeshSkeleton
        std::string text = "MeshSections on mesh " + std::to_string(id) + " (each loop: centre, size across = width x thickness with the width's direction, "
                           "area, box on the world axes):";
        std::vector<ObjectId> made;
        for (const auto& [label, pl] : planes) {
            const auto loops = meshSectionsAt(*m, pl);
            text += "\n" + label + ": " + (loops.empty() ? std::string("no closed loop") : std::to_string(loops.size()) + (loops.size() == 1 ? " loop" : " loops"));
            for (size_t i = 0; i < loops.size() && i < 30; ++i) {
                const auto& L = loops[i];
                text += "\n  " + std::to_string(i + 1) + ". centre " + pt(L.centre) + ", " + num(L.width) + " x " + num(L.thickness) + " (width along (" +
                        num(L.widthDir.x) + ", " + num(L.widthDir.y) + ", " + num(L.widthDir.z) + ")), area " + num(L.area) + ", box " + pt(L.box.m_min) +
                        " to " + pt(L.box.m_max);
                if (perLoop > 0) {
                    text += "\n     points:";
                    for (const auto& p : evenly(L.points, std::max(4, perLoop + 1))) text += " " + num(p.x) + "," + num(p.y) + "," + num(p.z);
                }
                if (create) {
                    ON_Polyline poly;
                    for (const auto& p : L.points) poly.Append(p);
                    ON_PolylineCurve c(poly);
                    if (const ObjectId cid = ctx.doc.add(c)) made.push_back(cid);
                }
            }
            if (loops.size() > 30) text += "\n  ... " + std::to_string(loops.size() - 30) + " smaller loops not listed";
        }
        if (create) {
            ctx.doc.setSelection(made);
            text += "\nMade " + std::to_string(made.size()) + " closed polylines (selected); one undo step.";
        }
        return done(text);
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("MeshSkeleton", dn::MeshSkeletonCommand())
DN_COMMAND("MeshSections", dn::MeshSectionsCommand())
DN_COMMAND("SetReference", dn::SetReferenceCommand())
DN_COMMAND("AlignReference", dn::AlignReferenceCommand())
DN_COMMAND("MeshFit", dn::MeshFitCommand())
DN_COMMAND("MeshRegions", dn::MeshRegionsCommand())
