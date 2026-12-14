// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66S-2 (docs/commands/batch66_jewelry_language.md, 66S step 3): Ornament, Relief, Lattice, TextOn, Dome and Hinge.
// Each takes Scale=Auto|Jewelry|Product|Sculpture|Architecture like card 66S-1's tools (ScaleToolCommands.cpp): the scale
// gives the defaults (data/scales.json, "made"), never the method. Lengths are in the model's units.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <sstream>

#include "core/Boolean.h"
#include "core/CountLimit.h"
#include "core/CrvOnSrf.h"
#include "core/Fields.h"
#include "core/Jewelry.h"
#include "core/Make2D.h"
#include "core/PointInput.h"
#include "core/ScaleDecor.h"
#include "core/Units.h"
#include "core/commands/ScaleToolCommands.h"

namespace dn::scaletools {
namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

bool isCurve(const Object& o) { return ON_Curve::Cast(o.geometry.get()) != nullptr; }
bool isClosedCurve(const Object& o)
{
    const auto* c = ON_Curve::Cast(o.geometry.get());
    return c && c->IsClosed();
}
bool isSurfaceLike(const Object& o)
{
    const ON_Geometry* g = o.geometry.get();
    return (ON_Brep::Cast(g) || ON_Extrusion::Cast(g) || ON_Mesh::Cast(g) || ON_SubD::Cast(g)) && !isField(*g);
}
bool isBrepLike(const Object& o) { return ON_Brep::Cast(o.geometry.get()) || ON_Extrusion::Cast(o.geometry.get()); }
std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
std::string unitsOf(const Document& doc) { return unitsShort(doc.units()); }
std::string len(const Document& doc, double v) { return numText(v) + " " + unitsOf(doc); }
double tolOf(const Document& doc) { return std::max(doc.absoluteTolerance(), 1e-9); }

// A brep of an object (an extrusion made one); null for others.
std::unique_ptr<ON_Brep> brepOf(const Object* o)
{
    if (!o || !o->geometry) return nullptr;
    if (const auto* b = ON_Brep::Cast(o->geometry.get())) return std::make_unique<ON_Brep>(*b);
    if (const auto* e = ON_Extrusion::Cast(o->geometry.get())) return std::unique_ptr<ON_Brep>(e->BrepForm());
    return nullptr;
}

// One at a time (many disjoint tools at once do not always join), each only where it reaches; false when none took.
bool booleanEach(ON_Brep& body, const std::vector<const ON_Brep*>& tools, BooleanOp op, double tol, std::string& why, int* took = nullptr)
{
    std::unique_ptr<ON_Brep> now = std::make_unique<ON_Brep>(body);
    int n = 0;
    for (const ON_Brep* t : tools) {
        if (!t) continue;
        ON_BoundingBox a = now->BoundingBox(), b = t->BoundingBox();
        if (!a.Intersection(b)) continue;
        BooleanResult r = booleanSolids(*now, *t, op, tol);
        if (!r.error.empty() || r.breps.empty()) {
            why = r.error.empty() ? "a boolean gave nothing" : r.error;
            continue;
        }
        if (r.breps.size() > 1 && op != BooleanOp::Difference) {
            // Union: the pieces that did not join stay apart; keep the largest (the body).
            size_t best = 0;
            double big = 0;
            for (size_t i = 0; i < r.breps.size(); ++i) {
                const double d = r.breps[i]->BoundingBox().Diagonal().Length();
                if (d > big) big = d, best = i;
            }
            now = std::move(r.breps[best]);
        } else {
            now = std::move(r.breps.front());
        }
        n += r.meet ? 1 : 0;
    }
    if (took) *took = n;
    body = *now;
    return n > 0;
}

void groupThem(Document& doc, const std::vector<ObjectId>& ids)
{
    if (ids.size() < 2) return;
    GroupRef g;
    g.id = doc.newGroupId();
    g.name = doc.newGroupName();
    for (ObjectId id : ids) {
        auto groups = doc.find(id) ? doc.find(id)->groups : std::vector<GroupRef>{};
        groups.push_back(g);
        doc.setGroups(id, groups);
    }
}

// A word option (one of `values`, any case, a unique start).
bool wordValue(const std::string& value, const std::vector<std::string>& values, std::string& out)
{
    const std::string t = lowerWord(value);
    int n = 0;
    for (const auto& v : values) {
        if (lowerWord(v) == t) return out = v, true;
        if (!t.empty() && lowerWord(v).rfind(t, 0) == 0) out = v, ++n;
    }
    return n == 1;
}
std::string joinWords(const std::vector<std::string>& v)
{
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) s += (i ? (i + 1 == v.size() ? " or " : ", ") : "") + v[i];
    return s;
}

// A command of these six: the Scale and number options (ScaleToolCommand) plus word options of its own.
class DecorCommand : public ScaleToolCommand {
protected:
    struct WordOpt {
        std::string name;
        std::vector<std::string> values;
        std::string value;
    };
    std::vector<WordOpt> m_words;
    void addWord(const std::string& name, std::vector<std::string> values, std::string start)
    {
        m_words.push_back({name, std::move(values), std::move(start)});
    }
    const std::string& word(const std::string& name) const
    {
        static const std::string none;
        for (const auto& w : m_words)
            if (w.name == name) return w.value;
        return none;
    }
    void setWord(const std::string& name, const std::string& v)
    {
        for (auto& w : m_words)
            if (w.name == name) w.value = v;
    }
    // A free option (Text="...", Image=<path>): its value as typed.
    virtual bool freeOption(const std::string& /*name*/, const std::string& /*value*/) { return false; }
    virtual std::vector<std::string> freeNames() const { return {}; }
    virtual std::vector<OptionState> freeOptions() const { return {}; }

    std::vector<std::string> ownOptionNames() const override
    {
        std::vector<std::string> n;
        for (const auto& w : m_words) n.push_back(w.name);
        for (const auto& f : freeNames()) n.push_back(f);
        return n;
    }
    bool ownOption(const std::string& name, const std::string& value) override
    {
        if (freeOption(name, value)) return true;
        for (auto& w : m_words) {
            if (w.name != name) continue;
            if (value.empty()) {
                // A Yes/No option flips; others are asked for.
                if (w.values.size() == 2 && w.values[0] == "Yes") return w.value = w.value == "Yes" ? "No" : "Yes", true;
                return m_asking = name, true;
            }
            std::string v;
            if (!wordValue(value, w.values, v)) return m_why = name + ": " + joinWords(w.values) + ".", true;
            w.value = v;
            changed(name);
            return true;
        }
        return false;
    }
    virtual void changed(const std::string& /*name*/) {}
    std::vector<OptionState> ownOptions() const override
    {
        std::vector<OptionState> o;
        for (const auto& w : m_words) o.push_back({w.name, w.value, w.values});
        for (auto& f : freeOptions()) o.push_back(f);
        return o;
    }
    std::string askText() const
    {
        for (const auto& w : m_words)
            if (w.name == m_asking) return w.name + " (" + joinWords(w.values) + ")";
        return askingText();
    }
};

// "Up" for an ornament or a dome: a surface's normal when there is one, else the curve's plane's (towards the
// construction plane's z), else the construction plane's z.
UpAt upFor(const Document& doc, ObjectId base, const ON_Curve& c, const ON_Plane& cplane, double tol)
{
    if (const Object* o = doc.find(base); o && o->geometry) {
        std::shared_ptr<const ON_Geometry> g = o->geometry;
        return [g, z = cplane.zaxis](const ON_3dPoint& p, const ON_3dVector&) {
            ON_3dPoint at;
            ON_3dVector n;
            if (surfaceFrameAt(*g, p, at, n) && n.Unitize()) return n;
            return z;
        };
    }
    ON_Plane pl;
    if (c.IsPlanar(&pl, tol) && !c.IsLinear(tol)) {
        ON_3dVector n = pl.zaxis;
        if (n * cplane.zaxis < 0 || (std::abs(n * cplane.zaxis) < 1e-9 && n * cplane.yaxis < 0)) n = -n;
        return [n](const ON_3dPoint&, const ON_3dVector&) { return n; };
    }
    return [z = cplane.zaxis](const ON_3dPoint&, const ON_3dVector&) { return z; };
}

// ================================================================ Ornament

std::string& ornamentScale()
{
    static std::string s = "Auto";
    return s;
}

class OrnamentCommand : public DecorCommand {
public:
    OrnamentCommand()
    {
        addNum("Size", "Ornament across", 0, true);
        addNum("Pitch", "From one motif to the next", 0, true);
        addNum("Sink", "Share of its height below the curve", -1);
        addNum("Strands", "Rope strands", 2, false, true);
        addWord("Motif", {"Auto", "Milgrain", "Rope", "Beads", "Moulding", "EggDart", "Dentil", "Band", "Pick"}, motifSetting());
        addWord("Flip", {"Yes", "No"}, "No");
    }
    const char* name() const override { return "Ornament"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        options(args);
        m_curves = selectedWhere(ctx.doc, isCurve);
        for (ObjectId id : selectedWhere(ctx.doc, isSurfaceLike))
            if (!m_base) m_base = id;
        if (!m_curves.empty()) {
            ctx.doc.clearSelection();
            m_stage = word("Motif") == "Pick" ? Stage::Motif : Stage::Base;
            if (m_stage == Stage::Base && m_base && !ctx.optionsWaiting) return make(ctx);
        }
        Prompt p = prompt();
        if (m_stage == Stage::Base && m_base) p.enterAfterOptions = true;
        return cont(p, m_why);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        Step st;
        if (common(in, st, [this] { return prompt(); })) return st;
        if (in.kind == Input::Kind::Curve && in.object && m_stage == Stage::Curves) {
            m_curves.push_back(in.object);
            return cont(prompt());
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        switch (m_stage) {
        case Stage::Curves:
            for (ObjectId id : selectedWhere(ctx.doc, isCurve))
                if (std::find(m_curves.begin(), m_curves.end(), id) == m_curves.end()) m_curves.push_back(id);
            if (m_curves.empty()) return cancelled("No curve selected.");
            ctx.doc.clearSelection();
            m_stage = word("Motif") == "Pick" ? Stage::Motif : Stage::Base;
            return cont(prompt());
        case Stage::Motif: {
            const auto sel = ctx.doc.selected();
            if (sel.empty()) return cancelled("No motif selected.");
            m_motif = sel.front();
            ctx.doc.clearSelection();
            m_stage = Stage::Base;
            return cont(prompt());
        }
        case Stage::Base: {
            if (word("Motif") == "Pick" && !m_motif) {
                m_stage = Stage::Motif;
                return cont(prompt());
            }
            const auto sel = selectedWhere(ctx.doc, isSurfaceLike);
            if (!sel.empty()) m_base = sel.front();
            ctx.doc.clearSelection();
            return make(ctx);
        }
        }
        return cont(prompt());
    }

private:
    enum class Stage { Curves, Motif, Base };
    Stage m_stage = Stage::Curves;
    std::vector<ObjectId> m_curves;
    ObjectId m_base = 0, m_motif = 0;

    static std::string& motifSetting()
    {
        static std::string s = "Auto";
        return s;
    }
    void changed(const std::string& name) override
    {
        if (name == "Motif") motifSetting() = word("Motif");
    }
    std::string& scaleSetting() const override { return ornamentScale(); }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) return p.text = askText(), p;
        p.selectObjects = true;
        switch (m_stage) {
        case Stage::Curves:
            p.text = "Select the curves the ornament runs along (an edge, a ring's rim, a cornice line). Press Enter when done";
            p.selectKinds = SelectCurves;
            break;
        case Stage::Motif: p.text = "Select the motif: any object (repeated) or a closed planar curve (a profile swept along). Press Enter when done"; break;
        case Stage::Base:
            p.text = "Select the surface the ornament sits on (it stands out along its normal), or press Enter for none";
            p.selectKinds = SelectSurfaces | SelectPolysurfaces | SelectMeshes | SelectSubD;
            break;
        }
        p.options = promptOptions();
        return p;
    }
    Step make(CommandContext& ctx)
    {
        bool guessed = false;
        const ON_BoundingBox box = objectsBox(ctx.doc, m_curves);
        const double diag = box.IsValid() ? box.Diagonal().Length() : 0;
        const scales::Scale& sc = resolveScale(scaleSetting(), diag, ctx.doc.units(), &guessed);
        const double k = scales::toModel(sc, ctx.doc);
        const double tol = tolOf(ctx.doc);
        OrnamentSettings s;
        std::vector<std::shared_ptr<const ON_Geometry>> object;
        std::unique_ptr<ON_Curve> profile;
        const std::string mw = word("Motif");
        if (mw == "Pick") {
            const Object* mo = ctx.doc.find(m_motif);
            if (!mo || !mo->geometry) return cancelled("The motif is gone.");
            if (const auto* c = ON_Curve::Cast(mo->geometry.get()); c && c->IsClosed()) {
                s.motif = Motif::Profile;
                profile.reset(c->DuplicateCurve());
            } else {
                s.motif = Motif::Object;
                object = objectParts(ctx.doc, m_motif);
            }
        } else {
            s.motif = motifNamed(mw == "Auto" ? sc.made.motif : mw).value_or(Motif::Milgrain);
        }
        const double across = sc.bead * k * motifAcross(s.motif);
        // A picked object keeps its own size unless Size is given.
        s.size = num("Size", s.motif == Motif::Object || s.motif == Motif::Profile ? 0 : across);
        s.pitch = num("Pitch", 0), s.sink = num("Sink", -1), s.strands = int(num("Strands", 3));
        s.flip = word("Flip") == "Yes", s.tol = tol;
        if (const std::string coarse = toleranceTooCoarse(s.size, tol, "The motifs are"); !coarse.empty()) return cancelled(coarse);  // card 77N
        std::vector<ObjectId> made;
        int motifs = 0;
        double pitch = 0;
        std::string why;
        for (ObjectId cid : m_curves) {
            const Object* co = ctx.doc.find(cid);
            const auto* c = co ? ON_Curve::Cast(co->geometry.get()) : nullptr;
            if (!c) continue;
            const UpAt up = upFor(ctx.doc, m_base, *c, ctx.cplane, tol);
            auto r = ornament(*c, s, up, object.empty() ? nullptr : &object, profile.get());
            if (r.pieces.empty()) {
                why = r.why;
                continue;
            }
            std::vector<ObjectId> ids;
            for (const auto& g : r.pieces)
                if (const ObjectId id = ctx.doc.add(*g)) {
                    ids.push_back(id);
                    ctx.doc.setObjectName(id, std::string("Ornament / ") + lowerWord(motifName(s.motif)));
                }
            groupThem(ctx.doc, ids);
            made.insert(made.end(), ids.begin(), ids.end());
            motifs += r.count, pitch = r.pitch;
            if (!r.why.empty()) why = r.why;
        }
        if (made.empty()) return cancelled(why.empty() ? "No ornament could be made." : why);
        ctx.doc.setSelection(made);
        const bool repeated = s.motif != Motif::Moulding && s.motif != Motif::Band && s.motif != Motif::Profile;
        std::string msg = std::string(motifName(s.motif)) + " along " + count(m_curves.size(), "curve", "curves") + ": " +
                          count(made.size(), "piece", "pieces") +
                          (s.size > 0 ? ", " + len(ctx.doc, s.size) + " across" : std::string(", the motif's own size")) +
                          (repeated ? ", " + std::to_string(motifs) + " motifs " + len(ctx.doc, pitch) + " apart" : std::string()) + ". " +
                          scaleWords(sc, guessed, diag, ctx.doc.units()) + "." + (m_base ? "" : " No base surface: it stands up from the curve's plane.");
        if (!why.empty()) msg += " (" + why + ")";
        return done(msg);
    }
};

// ================================================================ Relief

std::string& reliefScale()
{
    static std::string s = "Auto";
    return s;
}

class ReliefCommand : public DecorCommand {
public:
    ReliefCommand()
    {
        addNum("Depth", "How far white stands out", 0, true);
        addNum("Tile", "One picture across (it repeats)", 0, true);
        addNum("Threshold", "Where outlines are traced (0 black to 1 white)", 0);
        addNum("Face", "Which face (index; Auto: all)", 0, false, true);
        addNum("Samples", "Points across one tile", 4, false, true);
        addWord("Seamless", {"Blend", "Mirror", "None"}, "Blend");
        addWord("Output", {"Mesh", "Surface", "Curves"}, "Mesh");
        addWord("Invert", {"Yes", "No"}, "No");
        addWord("Flip", {"Yes", "No"}, "No");
    }
    const char* name() const override { return "Relief"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        options(args);
        m_targets = selectedWhere(ctx.doc, isBrepLike);
        if (!m_targets.empty()) {
            ctx.doc.clearSelection();
            m_stage = Stage::Done;
            if (!ctx.optionsWaiting) return make(ctx);
        }
        Prompt p = prompt();
        if (m_stage == Stage::Done) p.enterAfterOptions = true;
        return cont(p, m_why);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        Step st;
        if (common(in, st, [this] { return prompt(); })) return st;
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        if (m_stage == Stage::Targets) {
            m_targets = selectedWhere(ctx.doc, isBrepLike);
            ctx.doc.clearSelection();
            if (m_targets.empty() && word("Output") != "Curves") return cancelled("No surface selected (Output=Curves traces the picture flat).");
        }
        return make(ctx);
    }

private:
    enum class Stage { Targets, Done };
    Stage m_stage = Stage::Targets;
    std::vector<ObjectId> m_targets;
    std::string m_image = "Hammered";

    std::string& scaleSetting() const override { return reliefScale(); }
    std::vector<std::string> freeNames() const override { return {"Image"}; }
    bool freeOption(const std::string& name, const std::string& value) override
    {
        if (name != "Image") return false;
        if (value.empty()) return m_asking = "Image", true;
        std::string v = value;
        if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'') && v.back() == v.front()) v = v.substr(1, v.size() - 2);
        m_image = v;
        return true;
    }
    std::vector<OptionState> freeOptions() const override
    {
        std::vector<std::string> v = builtinPictures();
        v.push_back("Pick");
        return {{"Image", m_image, v}};
    }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) {
            p.text = m_asking == "Image" ? "Image (a picture file's path, Pick, or " + joinWords(builtinPictures()) + ")" : askText();
            return p;
        }
        if (m_stage == Stage::Targets) {
            p.text = "Select the surfaces to put the relief on (Output=Curves: Enter traces it flat). Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectSurfaces | SelectPolysurfaces;
        } else {
            p.text = "Press Enter to make the relief";
        }
        p.options = promptOptions();
        return p;
    }
    std::optional<GrayImage> picture(CommandContext& ctx, std::string& why)
    {
        if (auto b = builtinPicture(m_image)) return b;
        std::string path = m_image;
        if (lowerWord(path) == "pick") {
            if (!ctx.askImageToOpen) return why = "No picture window here: give Image=<path> or a built-in one.", std::nullopt;
            auto p = ctx.askImageToOpen();
            if (!p) return why = "No picture chosen.", std::nullopt;
            path = *p;
        }
        if (!ctx.readImage) return why = "Pictures cannot be read here: use a built-in one (" + joinWords(builtinPictures()) + ").", std::nullopt;
        auto img = ctx.readImage(path);
        if (!img) why = "The picture could not be read: " + path;
        return img;
    }
    Step make(CommandContext& ctx)
    {
        bool guessed = false;
        const ON_BoundingBox box = objectsBox(ctx.doc, m_targets);
        const double diag = box.IsValid() ? box.Diagonal().Length() : 0;
        const scales::Scale& sc = resolveScale(scaleSetting(), diag, ctx.doc.units(), &guessed);
        const double k = scales::toModel(sc, ctx.doc);
        std::string why;
        auto img = picture(ctx, why);
        if (!img) return cancelled(why);
        ReliefSettings s;
        s.depth = num("Depth", sc.made.reliefDepth * k), s.tile = num("Tile", sc.made.reliefTile * k);
        s.seam = seamlessNamed(word("Seamless")).value_or(Seamless::Blend);
        s.invert = word("Invert") == "Yes";
        if (word("Flip") == "Yes") s.depth = -s.depth;  // into the surface's back
        s.samples = int(num("Samples", 48));
        const std::string output = word("Output");
        const double threshold = num("Threshold", 0.5);
        const double tol = tolOf(ctx.doc);
        std::vector<ObjectId> made;
        int faces = 0, perTile = 0;
        // Each face: its sheet (lengths along its parameter lines), the picture tiled over it.
        auto onSheet = [&](const SheetMap& map) {
            if (output != "Curves")  // card 58G: far too many tiles (millimetres over metres) refused, not run out of memory
                if (std::string many = reliefTooMany(map, s); !many.empty()) return void(why = many);
            if (output == "Curves") {
                const double tx = map.closedX ? map.lengthX / std::max(1.0, std::round(map.lengthX / s.tile)) : s.tile;
                const double ty = map.closedY ? map.lengthY / std::max(1.0, std::round(map.lengthY / s.tile)) : s.tile;
                const int nx = std::max(1, int(std::ceil(map.lengthX / tx - 1e-6))), ny = std::max(1, int(std::ceil(map.lengthY / ty - 1e-6)));
                if (nx * ny > 400) return void(why = "Over 400 tiles of outlines: make the tile larger.");
                for (int i = 0; i < nx; ++i)
                    for (int j = 0; j < ny; ++j) {
                        auto curves = traceOutlines(*img, threshold, tx, [&](double x, double y) {
                            return map.point(map.startX + i * tx + x, map.startY + j * ty + y * ty / tx * img->width / std::max(1, img->height) * img->height / std::max(1, img->width), 0);
                        }, tol);
                        for (auto& c : curves) {
                            // Outlines past the surface's edge (the last, partial tiles) are left out.
                            ON_BoundingBox cb = c->BoundingBox();
                            (void)cb;
                            if (const ObjectId id = ctx.doc.add(*c)) made.push_back(id), ctx.doc.setObjectName(id, "Relief / outline");
                        }
                    }
                return;
            }
            if (output == "Surface") {
                if (auto srf = reliefSurface(map, *img, s)) {
                    ON_Brep b;
                    ON_NurbsSurface* raw = srf.release();
                    if (b.Create(raw)) {
                        if (const ObjectId id = ctx.doc.add(b)) made.push_back(id), ctx.doc.setObjectName(id, "Relief");
                    } else {
                        delete raw;
                    }
                }
                return;
            }
            if (auto m = reliefMesh(map, *img, s, &perTile))
                if (const ObjectId id = ctx.doc.add(*m)) made.push_back(id), ctx.doc.setObjectName(id, "Relief");
        };
        if (m_targets.empty()) {
            // Outlines alone: one picture Tile across on the construction plane.
            const ON_Plane pl = ctx.cplane;
            for (auto& c : traceOutlines(*img, threshold, s.tile, [&](double x, double y) { return pl.PointAt(x, y); }, tol))
                if (const ObjectId id = ctx.doc.add(*c)) made.push_back(id), ctx.doc.setObjectName(id, "Relief / outline");
        }
        for (ObjectId t : m_targets) {
            auto b = brepOf(ctx.doc.find(t));
            if (!b) continue;
            for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                if (given("Face") && fi != int(num("Face", 0))) continue;
                std::shared_ptr<const ON_Surface> srf(b->m_F[fi].DuplicateSurface());
                if (!srf) continue;
                onSheet(SheetMap::fit(srf, sheetFlipped(*b, fi)));
                ++faces;
            }
        }
        if (made.empty()) return cancelled(why.empty() ? "No relief could be made." : why);
        ctx.doc.setSelection(made);
        std::string msg = output == "Curves" ? count(made.size(), "outline", "outlines") + " traced from " + m_image + " (threshold " + numText(threshold) + ")"
                                             : "Relief of " + m_image + " on " + count(size_t(faces), "face", "faces") + ": " + len(ctx.doc, std::abs(s.depth)) + " deep";
        msg += ", one picture every " + len(ctx.doc, s.tile) + (output == "Curves" ? "" : std::string(", seamless ") + seamlessName(s.seam)) + ". " +
               scaleWords(sc, guessed, diag, ctx.doc.units()) + ".";
        if (!why.empty()) msg += " " + why;
        return done(msg);
    }
};

// ================================================================ Lattice

std::string& latticeScale()
{
    static std::string s = "Auto";
    return s;
}

class LatticeCommand : public DecorCommand {
public:
    LatticeCommand()
    {
        addNum("Cell", "Cell across", 0, true);
        addNum("Frame", "Bar width (and the rim)", 0, true);
        addNum("Thickness", "Sheet thickness", 0, true);
        addNum("Smooth", "Corner rounding (0 sharp to 1 round)", 0);
        addNum("Seed", "Voronoi seed", 1, false, true);
        addNum("Face", "Which face (index; Auto: all)", 0, false, true);
        addWord("Pattern", {"Voronoi", "Hex"}, patternSetting());
        addWord("Flip", {"Yes", "No"}, "No");
        addWord("Cells", {"Auto", "Pick"}, "Auto");
    }
    const char* name() const override { return "Lattice"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        options(args);
        take(ctx);
        if (!m_shapes.empty()) {
            m_stage = word("Cells") == "Pick" ? Stage::Cells : Stage::Done;
            if (m_stage == Stage::Done && !ctx.optionsWaiting) return make(ctx);
        }
        Prompt p = prompt();
        if (m_stage == Stage::Done) p.enterAfterOptions = true;
        return cont(p, m_why);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        Step st;
        if (common(in, st, [this] { return prompt(); })) return st;
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        if (m_stage == Stage::Shapes) {
            take(ctx);
            if (m_shapes.empty()) return cancelled("No closed planar curve or surface selected.");
            m_stage = word("Cells") == "Pick" ? Stage::Cells : Stage::Done;
            if (m_stage == Stage::Cells) return cont(prompt());
        } else if (m_stage == Stage::Cells) {
            m_cells = selectedWhere(ctx.doc, isClosedCurve);
            ctx.doc.clearSelection();
        } else if (word("Cells") == "Pick" && m_cells.empty()) {
            m_stage = Stage::Cells;
            return cont(prompt());
        }
        return make(ctx);
    }

private:
    enum class Stage { Shapes, Cells, Done };
    Stage m_stage = Stage::Shapes;
    std::vector<ObjectId> m_shapes, m_cells;
    ObjectId m_field = 0;

    static std::string& patternSetting()
    {
        static std::string s = "Voronoi";
        return s;
    }
    void changed(const std::string& name) override
    {
        if (name == "Pattern") patternSetting() = word("Pattern");
    }
    void take(CommandContext& ctx)
    {
        for (ObjectId id : selectedWhere(ctx.doc, [](const Object& o) { return o.geometry && isField(*o.geometry); })) m_field = id;
        m_shapes = selectedWhere(ctx.doc, [](const Object& o) { return isClosedCurve(o) || isBrepLike(o); });
        if (!m_shapes.empty()) ctx.doc.clearSelection();
    }
    std::string& scaleSetting() const override { return latticeScale(); }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) return p.text = askText(), p;
        p.selectObjects = true;
        if (m_stage == Stage::Shapes) {
            p.text = "Select closed planar curves (flat shapes) or surfaces to open up (and a field for the cell sizes). Press Enter when done";
            p.selectKinds = SelectCurves | SelectSurfaces | SelectPolysurfaces | SelectPoints;
        } else if (m_stage == Stage::Cells) {
            p.text = "Select the closed curves that are the openings (a tracery pattern's cells, any closed curves). Press Enter when done";
            p.selectKinds = SelectCurves;
        } else {
            p.text = "Press Enter to make the lattice";
            p.selectObjects = false;
        }
        p.options = promptOptions();
        return p;
    }
    Step make(CommandContext& ctx)
    {
        bool guessed = false;
        const ON_BoundingBox box = objectsBox(ctx.doc, m_shapes);
        const double diag = box.IsValid() ? box.Diagonal().Length() : 0;
        const scales::Scale& sc = resolveScale(scaleSetting(), diag, ctx.doc.units(), &guessed);
        const double k = scales::toModel(sc, ctx.doc);
        const double tol = tolOf(ctx.doc);
        LatticeSettings s;
        s.kind = latticeKindNamed(word("Pattern")).value_or(LatticeKind::Voronoi);
        s.cell = num("Cell", sc.made.cell * k), s.frame = num("Frame", sc.made.frame * k);
        s.thickness = num("Thickness", sc.made.panel * k), s.smooth = num("Smooth", sc.made.smooth);
        s.seed = int(num("Seed", 1)), s.flip = word("Flip") == "Yes", s.tol = tol;
        if (!(s.frame < s.cell * 0.8)) return cancelled("The frame must be well under the cell (" + len(ctx.doc, s.frame) + " for a " + len(ctx.doc, s.cell) + " cell).");
        if (const std::string coarse = toleranceTooCoarse(std::min(s.frame, std::abs(s.thickness)), tol, "The lattice's bars are"); !coarse.empty()) return cancelled(coarse);  // card 77N
        std::shared_ptr<const FieldDef> field;
        if (const Object* fo = ctx.doc.find(m_field); fo && fo->geometry) field = fieldOf(*fo->geometry);
        std::vector<ObjectId> made;
        int openings = 0;
        std::string why;
        std::vector<const ON_Curve*> cellCurves;
        for (ObjectId id : m_cells)
            if (const Object* o = ctx.doc.find(id))
                if (const auto* c = ON_Curve::Cast(o->geometry.get())) cellCurves.push_back(c);
        auto add = [&](LatticeResult r) {
            if (!r.why.empty()) why = r.why;
            if (!r.brep) return;
            if (const ObjectId id = ctx.doc.add(*r.brep)) {
                made.push_back(id), openings += r.openings;
                ctx.doc.setObjectName(id, std::string("Lattice / ") + lowerWord(latticeKindName(s.kind)));
            }
        };
        for (ObjectId sid : m_shapes) {
            const Object* o = ctx.doc.find(sid);
            if (!o) continue;
            if (const auto* c = ON_Curve::Cast(o->geometry.get())) {
                ON_Plane pl;
                if (!c->IsPlanar(&pl, tol)) {
                    why = "a curve is not planar";
                    continue;
                }
                if (pl.zaxis * ctx.cplane.zaxis < 0) pl.Flip();
                LatticeSettings one = s;
                if (field) one.field = [field, pl](double x, double y) { return fieldValue(*field, pl.PointAt(x, y)); };
                add(cellCurves.empty() ? latticeFlat(*c, pl, one) : latticeFromCells(*c, cellCurves, pl, one));
                continue;
            }
            auto b = brepOf(o);
            if (!b) continue;
            for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                if (given("Face") && fi != int(num("Face", 0))) continue;
                std::shared_ptr<const ON_Surface> srf(b->m_F[fi].DuplicateSurface());
                if (!srf) continue;
                const SheetMap map = SheetMap::fit(srf, sheetFlipped(*b, fi));
                LatticeSettings one = s;
                if (field) one.field = [field, map](double x, double y) { return fieldValue(*field, map.point(x, y, 0)); };
                add(latticeOn(map, one));
            }
        }
        if (made.empty()) return cancelled(why.empty() ? "No lattice could be made." : why);
        ctx.doc.setSelection(made);
        std::string msg = count(made.size(), "lattice", "lattices") + " (" + latticeKindName(s.kind) + ", " + std::to_string(openings) + " openings, cell " +
                          len(ctx.doc, s.cell) + ", frame " + len(ctx.doc, s.frame) + ", " + len(ctx.doc, s.thickness) + " thick). " +
                          scaleWords(sc, guessed, diag, ctx.doc.units()) + ".";
        if (s.frame < sc.minWall * k - 1e-12) msg += " The frame is thinner than the scale's standard (" + len(ctx.doc, sc.minWall * k) + ").";
        if (!why.empty()) msg += " (" + why + ")";
        return done(msg);
    }
};

// ================================================================ TextOn

std::string& textScale()
{
    static std::string s = "Auto";
    return s;
}

// Card 58E: the face Enter writes on. Among the large faces (each at least 0.8 of the largest's size: a box's top and
// bottom are as large as each other), the one whose outside looks most toward the viewer of the active view, then most
// up the construction plane: a box's top, not its bottom, where the letters could not be seen.
static int textOnFace(const ON_Brep& body, const CommandContext& ctx)
{
    std::optional<Make2DView> view;
    if (ctx.viewNamed) view = ctx.viewNamed("");
    std::vector<double> size(size_t(body.m_F.Count()), 0.0);
    double largest = 0;
    for (int fi = 0; fi < body.m_F.Count(); ++fi) {
        size[size_t(fi)] = body.m_F[fi].BoundingBox().Diagonal().Length();
        largest = std::max(largest, size[size_t(fi)]);
    }
    int face = -1;
    double best = -1e300;
    for (int fi = 0; fi < body.m_F.Count(); ++fi) {
        if (size[size_t(fi)] < 0.8 * largest) continue;
        const ON_BrepFace& f = body.m_F[fi];
        ON_3dPoint at;
        ON_3dVector n;
        const double u = f.Domain(0).Mid(), v = f.Domain(1).Mid();
        if (!f.EvNormal(u, v, at, n)) continue;
        if (f.m_bRev) n = -n;
        ON_3dVector toViewer = ctx.cplane.zaxis;
        if (view) {
            toViewer = view->perspective ? ON_3dVector(view->eye - at) : -view->forward;
            toViewer.Unitize();
        }
        const double score = ON_DotProduct(n, toViewer) + 0.5 * ON_DotProduct(n, ctx.cplane.zaxis) + 0.05 * size[size_t(fi)] / std::max(largest, 1e-12);
        if (score > best) best = score, face = fi;
    }
    return face;
}

class TextOnCommand : public DecorCommand {
public:
    TextOnCommand()
    {
        addNum("Height", "Letter height", 0, true);
        addNum("Raise", "How far raised letters stand out", 0, true);
        addNum("Depth", "How deep engraved letters go", 0, true);
        addWord("Mode", {"Raised", "Engraved"}, "Raised");
        addWord("Join", {"Yes", "No"}, "Yes");
    }
    const char* name() const override { return "TextOn"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        // Text="two words" keeps its spaces.
        std::string rest = args;
        for (const char* key : {"Text=", "Font="}) {
            const auto at = rest.find(key);
            if (at == std::string::npos) continue;
            size_t b = at + std::string(key).size(), e;
            if (b < rest.size() && (rest[b] == '"' || rest[b] == '\'')) {
                e = rest.find(rest[b], b + 1);
                if (e == std::string::npos) e = rest.size();
                freeOption(std::string(key).substr(0, std::string(key).size() - 1), rest.substr(b + 1, e - b - 1));
                ++e;
            } else {
                e = rest.find(' ', b);
                if (e == std::string::npos) e = rest.size();
                freeOption(std::string(key).substr(0, std::string(key).size() - 1), rest.substr(b, e - b));
            }
            rest.erase(at, e - at);
        }
        options(rest);
        for (ObjectId id : selectedWhere(ctx.doc, isBrepLike))
            if (!m_target) m_target = id;
        if (m_target) {
            ctx.doc.clearSelection();
            m_stage = Stage::Point;
        }
        return cont(prompt(), m_why);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        Step st;
        if (!m_asking.empty() && in.kind == Input::Kind::Text && (m_asking == "Text" || m_asking == "Font")) {
            const std::string a = m_asking;
            m_asking.clear();
            freeOption(a, in.text);
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text) {
            const auto [n, v] = splitOpt(in.text);
            if (lowerWord(n) == "text" || lowerWord(n) == "font") {
                freeOption(lowerWord(n) == "text" ? "Text" : "Font", v);
                return cont(prompt());
            }
        }
        if (common(in, st, [this] { return prompt(); })) return st;
        if (m_stage == Stage::Target) {
            if (in.kind != Input::Kind::Enter) return cont(prompt());
            for (ObjectId id : selectedWhere(ctx.doc, isBrepLike))
                if (!m_target) m_target = id;
            if (!m_target) return cancelled("No surface or solid selected.");
            ctx.doc.clearSelection();
            m_stage = Stage::Point;
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Face) return make(ctx, in.point);
        if (in.kind == Input::Kind::Text)
            if (const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return make(ctx, *p);
        if (in.kind == Input::Kind::Enter) return make(ctx, ON_3dPoint::UnsetPoint);
        return cont(prompt());
    }

private:
    enum class Stage { Target, Point };
    Stage m_stage = Stage::Target;
    ObjectId m_target = 0;
    std::string m_text = "Text", m_font;

    std::string& scaleSetting() const override { return textScale(); }
    std::vector<std::string> freeNames() const override { return {"Text", "Font"}; }
    bool freeOption(const std::string& name, const std::string& value) override
    {
        if (name != "Text" && name != "Font") return false;
        if (value.empty()) return m_asking = name, true;
        std::string v = value;
        if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'') && v.back() == v.front()) v = v.substr(1, v.size() - 2);
        (name == "Text" ? m_text : m_font) = v;
        return true;
    }
    std::vector<OptionState> freeOptions() const override { return {{"Text", m_text}, {"Font", m_font.empty() ? "Auto" : m_font}}; }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) return p.text = m_asking == "Text" ? "The text" : m_asking == "Font" ? "Font family" : askText(), p;
        if (m_stage == Stage::Target) {
            p.text = "Select the surface or solid the text goes on. Press Enter when done";
            p.selectObjects = true;
            p.selectKinds = SelectSurfaces | SelectPolysurfaces;
        } else {
            p.text = "Pick the point the text is centred on (Enter: the middle of the largest face facing the view)";
            p.pointOffFace = false;
        }
        p.options = promptOptions();
        return p;
    }
    Step make(CommandContext& ctx, const ON_3dPoint& at)
    {
        const Object* to = ctx.doc.find(m_target);
        auto body = brepOf(to);
        if (!body) return cancelled("The surface is gone.");
        if (!ctx.makeText) return cancelled("Letters cannot be made here (no fonts).");
        bool guessed = false;
        const ON_BoundingBox box = objectsBox(ctx.doc, {m_target});
        const double diag = box.IsValid() ? box.Diagonal().Length() : 0;
        const scales::Scale& sc = resolveScale(scaleSetting(), diag, ctx.doc.units(), &guessed);
        const double k = scales::toModel(sc, ctx.doc);
        // Card 58H (batch58_scores item 15): Scale=Auto's height follows the object written on too: at most a fifth of
        // its smallest side (the scale's usual height is for objects of its usual size); a scale named keeps its height.
        // The letters are made to a 400th of their height when the model's tolerance is coarser.
        double autoHeight = sc.made.textHeight * k;
        if (box.IsValid() && guessed) {
            const ON_3dVector ext = box.Diagonal();
            double side = ON_DBL_MAX;
            for (double e : {ext.x, ext.y, ext.z})
                if (e > 1e-9 * diag) side = std::min(side, e);
            if (side < ON_DBL_MAX) autoHeight = std::min(autoHeight, 0.2 * side);
        }
        TextGiven tg;
        tg.text = m_text, tg.font = m_font, tg.height = num("Height", autoHeight), tg.align = 1, tg.output = TextOutput::Curves;
        const double tol = std::max(std::min(tolOf(ctx.doc), *tg.height / 400), 1e-9);
        auto req = ctx.makeText(tg);
        if (!req || req->loops.empty()) return cancelled("No letters for that text.");
        // The face and the point on it.
        int face = -1;
        double u = 0, v = 0;
        if (at.IsValid()) {
            const BrepNearest bn = nearestOnBrep(*body, at, tol);
            face = bn.face, u = bn.u, v = bn.v;
        }
        if (face < 0) {
            face = textOnFace(*body, ctx);
            if (face < 0) return cancelled("No face to write on.");
            u = body->m_F[face].Domain(0).Mid(), v = body->m_F[face].Domain(1).Mid();
        }
        std::shared_ptr<const ON_Surface> srf(body->m_F[face].DuplicateSurface());
        const SheetMap map = SheetMap::upright(srf, body->m_F[face].m_bRev, u, v, ctx.cplane.zaxis, ctx.cplane.yaxis);
        TextOnSettings s;
        s.engrave = word("Mode") == "Engraved";
        const double shrink = given("Height") ? 1.0 : *tg.height / std::max(sc.made.textHeight * k, 1e-12);  // raise and depth with it
        s.raise = num("Raise", sc.made.textRaise * k * shrink), s.depth = num("Depth", sc.made.textDepth * k * shrink), s.tol = tol;
        auto r = textOn(req->loops, map, s);
        if (r.letters.empty()) return cancelled(r.why.empty() ? "No letters could be made." : r.why);
        const std::string u2 = " " + unitsOf(ctx.doc);
        std::string tail = " (" + numText(*tg.height) + u2 + " letters, " + (s.engrave ? numText(s.depth) + u2 + " deep" : numText(s.raise) + u2 + " high") + "). " +
                           scaleWords(sc, guessed, diag, ctx.doc.units()) + ".";
        // Joined: into the solid (raised: added; engraved: cut).
        if (word("Join") == "Yes" && body->IsSolid()) {
            std::vector<const ON_Brep*> tools;
            for (const auto& l : r.letters) tools.push_back(l.get());
            std::string why;
            int took = 0;
            ON_Brep joined(*body);
            if (booleanEach(joined, tools, s.engrave ? BooleanOp::Difference : BooleanOp::Union, std::min(tol, 0.01 * (s.engrave ? s.depth : s.raise)), why, &took) && joined.IsValid()) {
                ctx.doc.replace(m_target, joined);
                ctx.doc.setSelection({m_target});
                return done("\"" + m_text + "\" " + (s.engrave ? "engraved into" : "raised on") + " the solid, " + std::to_string(took) + " of " +
                            count(r.letters.size(), "letter piece", "letter pieces") + " joined" + tail + (why.empty() ? "" : " Some did not join: " + why + "."));
            }
            tail += " They could not be joined (" + (why.empty() ? std::string("no overlap") : why) + "): left as solids.";
        }
        std::vector<ObjectId> ids;
        for (const auto& l : r.letters)
            if (const ObjectId id = ctx.doc.add(*l)) ids.push_back(id), ctx.doc.setObjectName(id, s.engrave ? "TextOn / cutter" : "TextOn / letter");
        groupThem(ctx.doc, ids);
        ctx.doc.setSelection(ids);
        return done("\"" + m_text + "\": " + count(ids.size(), "letter piece", "letter pieces") + " following the surface" + tail);
    }
};

// ================================================================ Dome

std::string& domeScale()
{
    static std::string s = "Auto";
    return s;
}

class DomeCommand : public DecorCommand {
public:
    DomeCommand()
    {
        addNum("Height", "Dome height", 0, true);
        addNum("Rise", "Height as a share of the span", 0, true);
        addNum("Shell", "Wall (0: solid)", 0);
        addWord("Profile", {"Round", "Low", "Pointed", "Onion", "Pick"}, profileSetting());
        addWord("Flip", {"Yes", "No"}, "No");
    }
    const char* name() const override { return "Dome"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        options(args);
        m_bases = selectedWhere(ctx.doc, isClosedCurve);
        if (!m_bases.empty()) {
            ctx.doc.clearSelection();
            m_stage = word("Profile") == "Pick" ? Stage::Profile : Stage::Done;
            if (m_stage == Stage::Done && !ctx.optionsWaiting) return make(ctx);
        }
        Prompt p = prompt();
        if (m_stage == Stage::Done) p.enterAfterOptions = true;
        return cont(p, m_why);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        Step st;
        if (common(in, st, [this] { return prompt(); })) return st;
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        if (m_stage == Stage::Bases) {
            m_bases = selectedWhere(ctx.doc, isClosedCurve);
            if (m_bases.empty()) return cancelled("No closed curve selected.");
            ctx.doc.clearSelection();
            m_stage = word("Profile") == "Pick" ? Stage::Profile : Stage::Done;
            if (m_stage == Stage::Profile) return cont(prompt());
        } else if (m_stage == Stage::Profile) {
            const auto sel = selectedWhere(ctx.doc, isCurve);
            if (sel.empty()) return cancelled("No profile curve selected.");
            m_profile = sel.front();
            ctx.doc.clearSelection();
        } else if (word("Profile") == "Pick" && !m_profile) {
            m_stage = Stage::Profile;
            return cont(prompt());
        }
        return make(ctx);
    }

private:
    enum class Stage { Bases, Profile, Done };
    Stage m_stage = Stage::Bases;
    std::vector<ObjectId> m_bases;
    ObjectId m_profile = 0;

    static std::string& profileSetting()
    {
        static std::string s = "Round";
        return s;
    }
    void changed(const std::string& name) override
    {
        if (name == "Profile") profileSetting() = word("Profile");
    }
    std::string& scaleSetting() const override { return domeScale(); }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) return p.text = askText(), p;
        p.selectObjects = true;
        if (m_stage == Stage::Bases) {
            p.text = "Select the closed planar curves to raise domes on. Press Enter when done";
            p.selectKinds = SelectCurves;
        } else if (m_stage == Stage::Profile) {
            p.text = "Select the profile curve, from the base (its lower end) up to the top. Press Enter when done";
            p.selectKinds = SelectCurves;
        } else {
            p.text = "Press Enter to raise the domes";
            p.selectObjects = false;
        }
        p.options = promptOptions();
        return p;
    }
    Step make(CommandContext& ctx)
    {
        bool guessed = false;
        const ON_BoundingBox box = objectsBox(ctx.doc, m_bases);
        const double diag = box.IsValid() ? box.Diagonal().Length() : 0;
        const scales::Scale& sc = resolveScale(scaleSetting(), diag, ctx.doc.units(), &guessed);
        const double k = scales::toModel(sc, ctx.doc);
        DomeSettings s;
        s.profile = domeProfileNamed(word("Profile")).value_or(DomeProfile::Round);
        // Card 58E: a pointed dome rises higher than a round one by default (1.4 x the scale's rise): a point reads.
        const double rise = s.profile == DomeProfile::Pointed ? 1.4 * sc.made.domeRise : sc.made.domeRise;
        s.height = num("Height", 0), s.rise = num("Rise", rise), s.shell = num("Shell", sc.made.domeShell * k);
        s.flip = word("Flip") == "Yes", s.tol = tolOf(ctx.doc);
        if (const std::string coarse = toleranceTooCoarse(std::abs(s.shell), s.tol, "The dome's shell is"); !coarse.empty()) return cancelled(coarse);  // card 77N
        const ON_Curve* profile = nullptr;
        if (const Object* po = ctx.doc.find(m_profile)) profile = ON_Curve::Cast(po->geometry.get());
        std::vector<ObjectId> made;
        std::string why, sizes;
        bool notStar = false;
        for (ObjectId bid : m_bases) {
            const Object* o = ctx.doc.find(bid);
            const auto* c = o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
            if (!c) continue;
            auto r = dome(*c, ctx.cplane.zaxis, s, profile);
            if (!r.why.empty()) why = r.why;
            if (!r.brep) continue;
            notStar = notStar || !r.starShaped;
            if (const ObjectId id = ctx.doc.add(*r.brep)) {
                made.push_back(id);
                ctx.doc.setObjectName(id, std::string("Dome / ") + lowerWord(domeProfileName(s.profile)));
                if (sizes.empty()) sizes = len(ctx.doc, r.span) + " span, " + len(ctx.doc, r.height) + " high";
            }
        }
        if (made.empty()) return cancelled(why.empty() ? "No dome could be made." : why);
        ctx.doc.setSelection(made);
        std::string msg = count(made.size(), "dome", "domes") + " (" + domeProfileName(s.profile) + ", " + sizes + ", " +
                          (s.shell > 0 ? "a shell " + len(ctx.doc, s.shell) + " thick" : std::string("solid")) + "). " +
                          scaleWords(sc, guessed, diag, ctx.doc.units()) + ".";
        if (s.shell > 0 && s.shell < sc.minWall * k - 1e-12) msg += " The shell is thinner than the scale's standard (" + len(ctx.doc, sc.minWall * k) + ").";
        if (notStar) msg += " The base bends in on itself: rings scaled about its middle cross; check the dome.";
        if (!why.empty()) msg += " (" + why + ")";
        return done(msg);
    }
};

// ================================================================ Hinge

std::string& hingeScale()
{
    static std::string s = "Auto";
    return s;
}
constexpr const char* kHingeAxisKey = "DNURBS.Hinge.axis";  // "x0,y0,z0,x1,y1,z1"
constexpr const char* kHingeOpenKey = "DNURBS.Hinge.open";  // degrees, with the sign it opens by
constexpr const char* kHingeIdKey = "DNURBS.Hinge.id";      // "<id>|A" or "<id>|B"

std::string stringOf(const Object& o, const std::string& key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

class HingeCommand : public DecorCommand {
public:
    HingeCommand()
    {
        addNum("Knuckle", "Knuckle across", 0, true);
        addNum("Pin", "Pin across", 0, true);
        addNum("Play", "Play round the pin and the knuckles");
        addNum("Gap", "Gap between knuckles");
        addNum("Knuckles", "Knuckles in one hinge (odd)", 3, false, true);
        addNum("Length", "One hinge's length (0: the whole axis)");
        addNum("Sets", "Hinges along the axis (Auto)", 1, false, true);
        addNum("Open", "Open angle (degrees)", -360);
        addWord("Join", {"Yes", "No"}, "Yes");
    }
    const char* name() const override { return "Hinge"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        options(args);
        const auto sel = ctx.doc.selected();
        // One hinged part selected: turn it to the Open angle.
        if (sel.size() == 1)
            if (const Object* o = ctx.doc.find(sel.front()); o && !stringOf(*o, kHingeAxisKey).empty()) {
                if (!given("Open")) return cancelled("Give Open=<degrees> to turn this hinged part.");
                return repose(ctx, *o);
            }
        if (sel.size() >= 2) {
            m_a = sel[0], m_b = sel[1];
            ctx.doc.clearSelection();
            m_stage = Stage::Axis;
        }
        return cont(prompt(), m_why);
    }
    Step input(CommandContext& ctx, const Input& in0) override
    {
        Step st;
        if (common(in0, st, [this] { return prompt(); })) return st;
        // Typed coordinates for the axis's points.
        Input in = in0;
        if ((m_stage == Stage::Axis || m_stage == Stage::AxisEnd) && in.kind == Input::Kind::Text)
            if (const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) in = Input::picked(*p);
        switch (m_stage) {
        case Stage::A:
        case Stage::B: {
            if (in.kind != Input::Kind::Enter) return cont(prompt());
            const auto sel = ctx.doc.selected();
            if (sel.empty()) return cancelled("Nothing selected.");
            if (m_stage == Stage::A && sel.size() >= 2) {
                m_a = sel[0], m_b = sel[1];
                m_stage = Stage::Axis;
            } else if (m_stage == Stage::A) {
                m_a = sel.front();
                m_stage = Stage::B;
            } else {
                m_b = sel.front() == m_a && sel.size() > 1 ? sel[1] : sel.front();
                m_stage = Stage::Axis;
            }
            ctx.doc.clearSelection();
            return cont(prompt());
        }
        case Stage::Axis:
            if (in.kind == Input::Kind::Enter) return make(ctx, std::nullopt);
            if (in.kind == Input::Kind::Point) {
                m_from = in.point;
                m_stage = Stage::AxisEnd;
                return cont(prompt());
            }
            return cont(prompt());
        case Stage::AxisEnd:
            if (in.kind == Input::Kind::Point && in.point.DistanceTo(m_from) > tolOf(ctx.doc)) return make(ctx, ON_Line(m_from, in.point));
            if (in.kind == Input::Kind::Enter) return make(ctx, std::nullopt);
            return cont(prompt());
        }
        return cont(prompt());
    }

private:
    enum class Stage { A, B, Axis, AxisEnd };
    Stage m_stage = Stage::A;
    ObjectId m_a = 0, m_b = 0;
    ON_3dPoint m_from;

    std::string& scaleSetting() const override { return hingeScale(); }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) return p.text = askText(), p;
        switch (m_stage) {
        case Stage::A: p.text = "Select the part that stays (or both parts: it first). Press Enter when done", p.selectObjects = true; break;
        case Stage::B: p.text = "Select the part that turns. Press Enter when done", p.selectObjects = true; break;
        case Stage::Axis: p.text = "Pick the hinge axis's start (Enter: Auto, along where the parts meet)"; break;
        case Stage::AxisEnd: p.text = "Pick the hinge axis's end"; break;
        }
        p.options = promptOptions();
        return p;
    }
    Step repose(CommandContext& ctx, const Object& o)
    {
        double v[6];
        if (std::sscanf(stringOf(o, kHingeAxisKey).c_str(), "%lf,%lf,%lf,%lf,%lf,%lf", v, v + 1, v + 2, v + 3, v + 4, v + 5) != 6)
            return cancelled("Its hinge axis cannot be read.");
        const ON_Line axis(ON_3dPoint(v[0], v[1], v[2]), ON_3dPoint(v[3], v[4], v[5]));
        double old = 0, sign = 1;
        std::sscanf(stringOf(o, kHingeOpenKey).c_str(), "%lf,%lf", &old, &sign);
        const double now = num("Open", old);
        ON_Xform r;
        r.Rotation(sign * (now - old) * ON_PI / 180, axis.Direction(), axis.from);
        // Every turning piece of that hinge.
        const std::string id = stringOf(o, kHingeIdKey);
        std::vector<ObjectId> moved;
        for (const Object& x : ctx.doc.objects())
            if (x.id == o.id || (!id.empty() && stringOf(x, kHingeIdKey) == id)) moved.push_back(x.id);
        for (ObjectId mid : moved) {
            const Object* x = ctx.doc.find(mid);
            if (!x || !x->geometry) continue;
            std::unique_ptr<ON_Geometry> g(x->geometry->Duplicate());
            if (!g || !g->Transform(r)) continue;
            ctx.doc.replace(mid, *g);
            auto strings = ctx.doc.find(mid)->userStrings;
            for (auto& [k, val] : strings)
                if (k == kHingeOpenKey) val = numText(now) + "," + numText(sign);
            ctx.doc.setObjectUserStrings(mid, strings);
        }
        ctx.doc.setSelection(moved);
        return done("Turned to " + numText(now) + " degrees open about its hinge (" + count(moved.size(), "piece", "pieces") + ").");
    }
    Step make(CommandContext& ctx, std::optional<ON_Line> picked)
    {
        const Object* oa = ctx.doc.find(m_a);
        const Object* ob = ctx.doc.find(m_b);
        if (!oa || !ob || m_a == m_b) return cancelled("Two different parts are needed.");
        bool guessed = false;
        const ON_BoundingBox box = objectsBox(ctx.doc, {m_a, m_b});
        const double diag = box.IsValid() ? box.Diagonal().Length() : 0;
        const scales::Scale& sc = resolveScale(scaleSetting(), diag, ctx.doc.units(), &guessed);
        const double k = scales::toModel(sc, ctx.doc);
        const double tol = tolOf(ctx.doc);
        HingeSettings s;
        s.knuckle = num("Knuckle", sc.made.knuckle * k), s.pin = num("Pin", sc.made.pin * k), s.play = num("Play", sc.made.play * k);
        s.gap = num("Gap", sc.made.knuckleGap * k), s.knuckles = int(num("Knuckles", sc.made.knuckles));
        s.length = num("Length", sc.made.hingeLength * k), s.sets = int(num("Sets", 0)), s.open = num("Open", 0), s.tol = tol;
        if (const std::string coarse = toleranceTooCoarse(std::min(s.knuckle, s.pin), tol, "The hinge's pin is"); !coarse.empty()) return cancelled(coarse);  // card 77N
        const auto pa = objectPoints(ctx.doc, m_a, 2500), pb = objectPoints(ctx.doc, m_b, 2500);
        auto mean = [](const std::vector<ON_3dPoint>& v) {
            ON_3dVector sum(0, 0, 0);
            for (const auto& p : v) sum += ON_3dVector(p);
            return v.empty() ? ON_3dPoint::Origin : ON_3dPoint(sum / double(v.size()));
        };
        HingeParts parts;
        parts.midA = mean(pa), parts.midB = mean(pb);
        ON_Line axis;
        if (picked) {
            axis = *picked;
            auto towards = [&](const ON_3dPoint& m) {
                double t = 0;
                axis.ClosestPointTo(m, &t);
                return m - axis.PointAt(t);
            };
            parts.dirA = towards(parts.midA), parts.dirB = towards(parts.midB);
        } else {
            const auto h = hingeAxis(pa, pb, ctx.cplane);
            if (!h) return cancelled("The parts do not face each other: pick the axis.");
            axis = h->line, parts.dirA = -h->across - h->out, parts.dirB = h->across - h->out;  // leaves slanting in, under the surface
        }
        // Each leaf reaches two and a half knuckle radii into its part, less where the part is thinner (it stops before
        // it would come out of the far side).
        auto ba0 = brepOf(oa), bb0 = brepOf(ob);
        const double Rk = s.knuckle / 2;
        auto reachIn = [&](const ON_Brep* b, ON_3dVector dir) {
            if (!b || !b->IsSolid()) return 2.5 * Rk;
            ON_3dVector D = axis.Direction();
            D.Unitize();
            dir = dir - (dir * D) * D;
            if (!dir.Unitize()) return 2.5 * Rk;
            const ON_3dPoint at = axis.PointAt(0.5);
            double last = 0;
            bool entered = false;
            for (double t = 0.25 * Rk; t <= 2.5 * Rk + 1e-12; t += Rk / 8) {
                if (insideSolid(*b, at + t * dir)) entered = true, last = t;
                else if (entered) break;
            }
            return std::clamp(last - 0.35 * Rk, 1.2 * Rk, 2.5 * Rk);
        };
        parts.reachA = reachIn(ba0.get(), parts.dirA), parts.reachB = reachIn(bb0.get(), parts.dirB);
        HingeResult r = hinge(axis, parts, s);
        if (r.knucklesA.empty() && r.knucklesB.empty()) return cancelled(r.why.empty() ? "No hinge could be made." : r.why);
        auto ptrs = [](const std::vector<std::unique_ptr<ON_Brep>>& v) {
            std::vector<const ON_Brep*> p;
            for (const auto& b : v) p.push_back(b.get());
            return p;
        };
        const std::string hid = std::to_string(m_a) + "-" + std::to_string(m_b);
        char axisText[256];
        std::snprintf(axisText, sizeof axisText, "%.10g,%.10g,%.10g,%.10g,%.10g,%.10g", axis.from.x, axis.from.y, axis.from.z, axis.to.x, axis.to.y, axis.to.z);
        const std::vector<std::pair<std::string, std::string>> turnStrings{
            {kHingeAxisKey, axisText}, {kHingeOpenKey, numText(s.open) + "," + numText(r.openSign)}, {kHingeIdKey, hid + "|B"}};
        std::string note;
        bool joined = false;
        std::vector<ObjectId> out;
        auto ba = brepOf(oa), bb = brepOf(ob);
        if (word("Join") == "Yes" && ba && bb && ba->IsSolid() && bb->IsSolid()) {
            // Each part: clear of the other's knuckles, its own knuckles added, the pin's hole bored through.
            std::string why;
            const double btol = std::min(tol, 0.05 * std::min(s.play, s.gap));
            ON_Brep A(*ba), B(*bb);
            booleanEach(A, ptrs(r.sleevesA), BooleanOp::Difference, btol, why);
            booleanEach(B, ptrs(r.sleevesB), BooleanOp::Difference, btol, why);
            int tookA = 0, tookB = 0;
            booleanEach(A, ptrs(r.blanksA), BooleanOp::Union, btol, why, &tookA);
            booleanEach(B, ptrs(r.blanksB), BooleanOp::Union, btol, why, &tookB);
            // Card 77L: a hole that was not bored counts as not joined (it went unsaid: the pin stood in solid metal).
            int boredA = 0, boredB = 0;
            booleanEach(A, ptrs(r.bores), BooleanOp::Difference, btol, why, &boredA);
            booleanEach(B, ptrs(r.bores), BooleanOp::Difference, btol, why, &boredB);
            if (boredA == int(r.bores.size()) && boredB == int(r.bores.size()) && tookA == int(r.knucklesA.size()) && tookB == int(r.knucklesB.size()) && A.IsSolid() && B.IsSolid()) {
                B.Transform(r.open);
                ctx.doc.replace(m_a, A);
                ctx.doc.replace(m_b, B);
                ctx.doc.setObjectUserStrings(m_b, turnStrings);
                out = {m_a, m_b};
                joined = true;
            } else {
                note = " The knuckles could not all be joined to the parts (" + (why.empty() ? std::string("they do not reach them") : why) + "): left apart.";
            }
        } else if (word("Join") == "Yes") {
            note = " The parts are not both closed solids: the knuckles are left apart.";
        }
        if (!joined) {
            for (const auto& kn : r.knucklesA)
                if (const ObjectId id = ctx.doc.add(*kn)) out.push_back(id), ctx.doc.setObjectName(id, "Hinge / knuckle A");
            for (const auto& kn : r.knucklesB) {
                ON_Brep t(*kn);
                t.Transform(r.open);
                if (const ObjectId id = ctx.doc.add(t)) {
                    out.push_back(id), ctx.doc.setObjectName(id, "Hinge / knuckle B");
                    ctx.doc.setObjectUserStrings(id, turnStrings);
                }
            }
            if (std::abs(s.open) > 1e-9)
                if (const Object* x = ctx.doc.find(m_b); x && x->geometry) {
                    std::unique_ptr<ON_Geometry> g(x->geometry->Duplicate());
                    if (g && g->Transform(r.open)) ctx.doc.replace(m_b, *g);
                }
            ctx.doc.setObjectUserStrings(m_b, turnStrings);
        }
        for (const auto& pin : r.pins)
            if (const ObjectId id = ctx.doc.add(*pin)) out.push_back(id), ctx.doc.setObjectName(id, "Hinge / pin");
        ctx.doc.setSelection(out);
        const int perSet = std::max(3, s.knuckles % 2 ? s.knuckles : s.knuckles + 1);
        std::string msg = std::string(r.sets > 1 ? std::to_string(r.sets) + " hinges" : std::string("A hinge")) + " of " + std::to_string(perSet) +
                          " knuckles (" + len(ctx.doc, s.knuckle) + " across, pin " + len(ctx.doc, s.pin) + ", play " + len(ctx.doc, s.play) + ", gap " +
                          len(ctx.doc, s.gap) + ") along " + len(ctx.doc, axis.Length()) + (picked ? "" : " (Auto axis, where the parts meet)") +
                          (joined ? ", joined to both parts" : "") + (std::abs(s.open) > 1e-9 ? ", opened " + numText(s.open) + " degrees" : "") + ". " +
                          scaleWords(sc, guessed, diag, ctx.doc.units()) + "." + note;
        if (!r.why.empty()) msg += " (" + r.why + ")";
        msg += " Hinge Open=<degrees> on the turning part turns it again.";
        return done(msg);
    }
};

}  // namespace
}  // namespace dn::scaletools

DN_COMMAND("Ornament", dn::scaletools::OrnamentCommand())
DN_COMMAND("Relief", dn::scaletools::ReliefCommand())
DN_COMMAND("Lattice", dn::scaletools::LatticeCommand())
DN_COMMAND("TextOn", dn::scaletools::TextOnCommand())
DN_COMMAND("Dome", dn::scaletools::DomeCommand())
DN_COMMAND("Hinge", dn::scaletools::HingeCommand())
