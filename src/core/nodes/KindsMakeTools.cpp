// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66N-2 (docs/commands/batch66_jewelry_language.md, 66N items 12 and 13): the general making nodes (core/MakeTools66n.h)
// and two data helpers. Scale gives only the defaults (Auto: from the input's size and the model's units).
//
//   form.two_views    Front, Side, Top -> Solid, Volume                                   (Placing)
//   solid.hollow      Solid, Scale, Thickness, Opening, Vents, Vent -> Hollow, Volume, Saved (Placing)
//   ref.human         Part, Size, Plane -> Parts, Size                                    (Placing)
//   filigree          Paths, Section, Wire, Scale -> Wire                                 (Jewelry)
//   make.tree         Parts, Base, Scale, Trunk, Sprue, Angle -> Tree, Parts, Points, Height (Jewelry)
//   make.layout       Parts, Scale, Width, Depth, Gap, Turn -> Parts, Plate, Placed, Left   (Jewelry)
//   bake.layer_group  Object, Layer, Group -> Object                                      (Model)
//   filter.range      Content, Key, Min, Max -> In, Out, Values                           (Model)
#include <algorithm>
#include <cctype>
#include <cmath>

#include "core/GeometryEval.h"
#include "core/MakeTools66n.h"
#include "core/Measure.h"
#include "core/ScaleToolsDoc.h"
#include "core/Scales.h"
#include "core/Tr.h"
#include "core/nodes/Bake.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/ModelContent.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {
namespace {

namespace st = dn::scaletools;
namespace sc = dn::scales;
namespace mk = dn::maketools;

[[maybe_unused]] const char* const kWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "Two Views"),   QT_TRANSLATE_NOOP("DNURBS", "Hollow"),        QT_TRANSLATE_NOOP("DNURBS", "Human Reference"),
    QT_TRANSLATE_NOOP("DNURBS", "Filigree"),    QT_TRANSLATE_NOOP("DNURBS", "Casting Tree"),  QT_TRANSLATE_NOOP("DNURBS", "Plate Layout"),
    QT_TRANSLATE_NOOP("DNURBS", "Bake Layer Group"), QT_TRANSLATE_NOOP("DNURBS", "Filter Range"), QT_TRANSLATE_NOOP("DNURBS", "Front"),
    QT_TRANSLATE_NOOP("DNURBS", "Side"),        QT_TRANSLATE_NOOP("DNURBS", "Top"),           QT_TRANSLATE_NOOP("DNURBS", "Opening"),
    QT_TRANSLATE_NOOP("DNURBS", "Vents"),       QT_TRANSLATE_NOOP("DNURBS", "Vent"),          QT_TRANSLATE_NOOP("DNURBS", "Saved"),
    QT_TRANSLATE_NOOP("DNURBS", "Part"),        QT_TRANSLATE_NOOP("DNURBS", "Parts"),         QT_TRANSLATE_NOOP("DNURBS", "Paths"),
    QT_TRANSLATE_NOOP("DNURBS", "Section"),     QT_TRANSLATE_NOOP("DNURBS", "Wire"),          QT_TRANSLATE_NOOP("DNURBS", "Trunk"),
    QT_TRANSLATE_NOOP("DNURBS", "Sprue"),       QT_TRANSLATE_NOOP("DNURBS", "Tree"),          QT_TRANSLATE_NOOP("DNURBS", "Points"),
    QT_TRANSLATE_NOOP("DNURBS", "Gap"),         QT_TRANSLATE_NOOP("DNURBS", "Turn"),          QT_TRANSLATE_NOOP("DNURBS", "Plate"),
    QT_TRANSLATE_NOOP("DNURBS", "Placed"),      QT_TRANSLATE_NOOP("DNURBS", "Left"),          QT_TRANSLATE_NOOP("DNURBS", "Group"),
    QT_TRANSLATE_NOOP("DNURBS", "Key"),         QT_TRANSLATE_NOOP("DNURBS", "In"),            QT_TRANSLATE_NOOP("DNURBS", "Out"),
    QT_TRANSLATE_NOOP("DNURBS", "Content"),     QT_TRANSLATE_NOOP("DNURBS", "Size"),          QT_TRANSLATE_NOOP("DNURBS", "Base"),
};

ON::LengthUnitSystem unitsOf(const RunArgs& a) { return a.ctx.model ? a.ctx.model->units() : ON::LengthUnitSystem::Millimeters; }

Port scalePort()
{
    Port p = in("Scale", Type::Text, text("Auto"));
    p.choices = [] {
        std::vector<std::pair<std::string, std::string>> out{{"Auto", "Auto"}};
        for (const auto& s : sc::all()) out.push_back({s.id, s.nameZh + "  " + s.id});
        return out;
    };
    return p;
}

std::vector<std::pair<std::string, std::string>> listChoices(const std::vector<std::string>& words)
{
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& w : words) out.push_back({w, w});
    return out;
}

ON_BoundingBox boxOf(const ON_Geometry& g)
{
    ON_BoundingBox b;
    if (!g.GetTightBoundingBox(b)) g.GetBoundingBox(b);
    return b;
}

const sc::Scale& scaleFor(const RunArgs& a, size_t input, const std::vector<const ON_Geometry*>& gs)
{
    ON_BoundingBox box;
    for (const ON_Geometry* g : gs)
        if (g) box.Union(boxOf(*g));
    return st::resolveScale(words(a.in[input]), box.IsValid() ? box.Diagonal().Length() : 0, unitsOf(a));
}

std::vector<const ON_Geometry*> geometries(const Data& d)
{
    std::vector<const ON_Geometry*> v;
    for (const Value& x : d)
        if (const ON_Geometry* g = geometryOf(x)) v.push_back(g);
    return v;
}

std::vector<const ON_Curve*> curves(const Data& d)
{
    std::vector<const ON_Curve*> v;
    for (const Value& x : d)
        if (const auto* c = ON_Curve::Cast(geometryOf(x))) v.push_back(c);
    return v;
}

std::unique_ptr<ON_Brep> brepFrom(const ON_Geometry* g)
{
    if (!g) return nullptr;
    if (const auto* b = ON_Brep::Cast(g)) return std::make_unique<ON_Brep>(*b);
    if (const auto* e = ON_Extrusion::Cast(g)) return std::unique_ptr<ON_Brep>(e->BrepForm());
    return nullptr;
}

double volumeOf(const ON_Brep& b) { return std::abs(brepVolume(b).value); }

void putAll(RunArgs& a, size_t port, std::vector<std::unique_ptr<ON_Brep>>& v)
{
    for (auto& b : v)
        if (b) a.out[port].push_back(geometry(std::unique_ptr<ON_Geometry>(b.release())));
}

// ---------------------------------------------------------------- form.two_views

NodeKind twoViewsKind()
{
    NodeKind k = kind("form.two_views", "Two Views", "Placing");
    k.group = "Form and Reference";  // the node library's sub-heading (card 66N-1's groups)
    k.inputs = {whole("Front", Type::Geometry), whole("Side", Type::Geometry), maybe(whole("Top", Type::Geometry))};
    k.outputs = {out("Solid", Type::Geometry), out("Volume", Type::Number)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        auto m = mk::twoViews(curves(a.in[0]), curves(a.in[1]), curves(a.in[2]), tolerance(a.ctx));
        if (m.breps.empty()) return error = m.why, false;
        double v = 0;
        for (const auto& b : m.breps) v += volumeOf(*b);
        putAll(a, 0, m.breps);
        a.out[1].push_back(Value::number(v));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "The solid two views agree on (Two Views): Front is closed curves seen from the front (in a plane facing y: x across, z up), Side from the side (facing x), Top (optional) from above; the largest curve of a view is its outline, the others holes. A ring from its front and side outlines, a mass from a plan and a section, a product's shell from its views"));
    return k;
}

// ---------------------------------------------------------------- solid.hollow

NodeKind hollowKind()
{
    NodeKind k = kind("solid.hollow", "Hollow", "Placing");
    k.group = "Form and Reference";  // the node library's sub-heading (card 66N-1's groups)
    k.inputs = {in("Solid", Type::Geometry), scalePort(), in("Thickness", Type::Number, num(0)), in("Opening", Type::Text, text("None")),
                in("Vents", Type::Integer, integer(1)), in("Vent", Type::Number, num(0))};
    k.inputs[3].choices = [] { return listChoices({"None", "Bottom", "Top", "Front", "Back", "Left", "Right"}); };
    k.outputs = {out("Hollow", Type::Geometry), out("Volume", Type::Number), out("Saved", Type::Number)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* g = geometryOf(a.in[0]);
        auto b = brepFrom(g);
        if (!b) return error = tr("Solid: a closed polysurface."), false;
        const sc::Scale& s = scaleFor(a, 1, {g});
        const double kk = sc::toModel(s, unitsOf(a));
        const double t = number(a.in[2]) > 0 ? number(a.in[2]) : s.minThickness * kk;
        const double vent = number(a.in[5]) > 0 ? number(a.in[5]) : 2 * s.bead * kk;
        const int vents = words(a.in[3]) == "None" || words(a.in[3]).empty() ? int(std::clamp<long long>(integerOf(a.in[4]), 0, 12)) : 0;
        auto m = mk::hollow(*b, t, words(a.in[3]), vents, vent, tolerance(a.ctx));
        if (m.breps.empty()) return error = m.why, false;
        if (!m.note.empty()) a.warnings.push_back(m.note);
        a.out[1].push_back(Value::number(m.after));
        a.out[2].push_back(Value::number(m.before > 0 ? 100 * (1 - m.after / m.before) : 0));
        putAll(a, 0, m.breps);
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A solid hollowed with walls Thickness thick (Hollow; 0: the scale's thinnest wall, 0.6 mm at Jewelry, 0.2 m at Architecture), opened on its flat face toward Opening, or sealed with Vents round holes Vent across through the bottom (to drain resin or let casting gas out). Saved: the share of material saved, in percent. Lighter jewelry, cheaper casts and prints"));
    return k;
}

// ---------------------------------------------------------------- ref.human

NodeKind humanKind()
{
    NodeKind k = kind("ref.human", "Human Reference", "Placing");
    k.group = "Form and Reference";  // the node library's sub-heading (card 66N-1's groups)
    k.inputs = {in("Part", Type::Text, text("Hand")), in("Size", Type::Number, num(0)), in("Plane", Type::Plane, plane(ON_xy_plane))};
    k.inputs[0].choices = [] { return listChoices(mk::humanParts()); };
    k.outputs = {out("Parts", Type::Geometry), out("Size", Type::Number)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const double mmToModel = ON::UnitScale(ON::LengthUnitSystem::Millimeters, unitsOf(a));
        double overall = 0;
        const double size = number(a.in[1]) > 0 ? number(a.in[1]) / mmToModel : 0;
        auto parts = mk::humanReference(words(a.in[0]), size, planeOf(a.in[2]), mmToModel, &overall);
        if (parts.empty()) return error = tr("Part is Hand, Finger, Wrist, Ear, Bust, Person, Seated or Child."), false;
        putAll(a, 0, parts);
        a.out[1].push_back(Value::number(overall * mmToModel));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "A simple human reference to judge sizes by (Human Reference), our own proportions as rounded solids: Hand (185 mm, the wrist at Plane's origin, fingers along y), Finger (a ring finger a US 7 ring fits), Wrist, Ear, Bust (for necklaces), Person (1.75 m standing), Seated or Child (1.1 m), in the model's unit. Size: its overall length or height (0: standard). A ring on a finger, a person by a facade"));
    return k;
}

// ---------------------------------------------------------------- filigree

NodeKind filigreeKind()
{
    NodeKind k = kind("filigree", "Filigree", "Jewelry");
    k.group = "Line Parts";  // the node library's sub-heading (card 66N-1's groups)
    k.inputs = {whole("Paths", Type::Geometry), in("Section", Type::Text, text("Twisted")), in("Wire", Type::Number, num(0)), scalePort()};
    k.inputs[1].choices = [] { return listChoices({"Round", "Flat", "Twisted"}); };
    k.outputs = {out("Wire", Type::Geometry)};
    k.outputs[0].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const auto cs = curves(a.in[0]);
        if (cs.empty()) return error = tr("Paths: the wire's paths (curves)."), false;
        std::vector<const ON_Geometry*> gs(cs.begin(), cs.end());
        const sc::Scale& s = scaleFor(a, 3, gs);
        const double wire = number(a.in[2]) > 0 ? number(a.in[2]) : 0.8 * s.bead * sc::toModel(s, unitsOf(a));
        auto m = mk::filigree(cs, words(a.in[1]), wire, tolerance(a.ctx));
        if (m.breps.empty()) return error = m.why, false;
        if (!m.note.empty()) a.warnings.push_back(m.note);
        putAll(a, 0, m.breps);
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Wire along paths (Filigree): Round, Flat (a strip 1.6 wires wide) or Twisted (two strands round each other, a turn every three wires), Wire across (0: the scale's, 0.4 mm at Jewelry, 48 mm at Architecture). Scrolls and frames of filigree; at a building's size the scrollwork of a railing or a metal screen"));
    return k;
}

// ---------------------------------------------------------------- make.tree and make.layout

struct MakeSizes {
    double trunk, sprue, gap, plateW, plateD, plateGap;  // in the scale's unit
};
MakeSizes makeSizes(const sc::Scale& s)
{
    if (s.id == "Product") return {12, 5, 8, 250, 210, 5};
    if (s.id == "Sculpture") return {50, 20, 60, 1000, 1000, 30};
    if (s.id == "Architecture") return {0.08, 0.03, 0.1, 2.44, 1.22, 0.02};
    return {6, 2.5, 4, 120, 68, 2};  // Jewelry
}

NodeKind treeKind()
{
    NodeKind k = kind("make.tree", "Casting Tree", "Jewelry");
    k.group = "Make Ready";  // the node library's sub-heading (card 66N-1's groups)
    k.inputs = {whole("Parts", Type::Geometry), in("Base", Type::Point, point(0, 0, 0)), scalePort(), in("Trunk", Type::Number, num(0)),
                in("Sprue", Type::Number, num(0)),   in("Angle", Type::Number, num(45))};
    k.outputs = {out("Tree", Type::Geometry), out("Parts", Type::Geometry), out("Points", Type::Point), out("Height", Type::Number)};
    k.outputs[0].list = k.outputs[1].list = k.outputs[2].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const auto gs = geometries(a.in[0]);
        if (gs.empty()) return error = tr("Parts: the parts to cast."), false;
        const sc::Scale& s = scaleFor(a, 2, gs);
        const double kk = sc::toModel(s, unitsOf(a));
        const MakeSizes ms = makeSizes(s);
        mk::TreeSettings set;
        set.trunk = number(a.in[3]) > 0 ? number(a.in[3]) : ms.trunk * kk;
        set.sprue = number(a.in[4]) > 0 ? number(a.in[4]) : ms.sprue * kk;
        set.gap = ms.gap * kk, set.angle = number(a.in[5]);
        std::vector<ON_BoundingBox> boxes;
        for (const ON_Geometry* g : gs) boxes.push_back(boxOf(*g));
        auto r = mk::castingTree(boxes, pointOf(a.in[1]), set);
        if (!r.why.empty()) return error = r.why, false;
        putAll(a, 0, r.tree);
        for (size_t i = 0; i < gs.size(); ++i) {
            std::unique_ptr<ON_Geometry> c(static_cast<ON_Geometry*>(gs[i]->Duplicate()));
            c->Transform(r.moves[i]);
            a.out[1].push_back(geometry(std::move(c)));
            a.out[2].push_back(Value::point(r.attach[i]));
        }
        a.out[3].push_back(Value::number(r.height));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Parts set round a casting tree (Casting Tree): a trunk from Base up, the parts in levels of six round it (the biggest lowest), each on a sprue meeting the trunk at Angle degrees, pointing down to it (Trunk and Sprue across: 0 the scale's, a 6 mm wax tree at Jewelry, 50 mm runners at Sculpture). Points: where each sprue meets its part"));
    return k;
}

NodeKind layoutKind()
{
    NodeKind k = kind("make.layout", "Plate Layout", "Jewelry");
    k.group = "Make Ready";  // the node library's sub-heading (card 66N-1's groups)
    k.inputs = {whole("Parts", Type::Geometry), scalePort(), in("Width", Type::Number, num(0)), in("Depth", Type::Number, num(0)),
                in("Gap", Type::Number, num(0)),     in("Turn", Type::Boolean, boolean(true))};
    k.outputs = {out("Parts", Type::Geometry), out("Plate", Type::Geometry), out("Placed", Type::Integer), out("Left", Type::Geometry)};
    k.outputs[0].list = k.outputs[3].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        const auto gs = geometries(a.in[0]);
        if (gs.empty()) return error = tr("Parts: the parts to lay out."), false;
        const sc::Scale& s = scaleFor(a, 1, gs);
        const double kk = sc::toModel(s, unitsOf(a));
        const MakeSizes ms = makeSizes(s);
        const double W = number(a.in[2]) > 0 ? number(a.in[2]) : ms.plateW * kk, D = number(a.in[3]) > 0 ? number(a.in[3]) : ms.plateD * kk;
        const double gap = number(a.in[4]) > 0 ? number(a.in[4]) : ms.plateGap * kk;
        std::vector<ON_BoundingBox> boxes;
        for (const ON_Geometry* g : gs) boxes.push_back(boxOf(*g));
        const auto r = mk::plateLayout(boxes, W, D, gap, yes(a.in[5]), ON_3dPoint::Origin);
        for (size_t i = 0; i < gs.size(); ++i) {
            std::unique_ptr<ON_Geometry> c(static_cast<ON_Geometry*>(gs[i]->Duplicate()));
            c->Transform(r.moves[i]);
            a.out[r.placed[i] ? 0 : 3].push_back(geometry(std::move(c)));
        }
        ON_3dPointArray rect;
        for (const ON_3dPoint& p : {ON_3dPoint(0, 0, 0), ON_3dPoint(W, 0, 0), ON_3dPoint(W, D, 0), ON_3dPoint(0, D, 0), ON_3dPoint(0, 0, 0)}) rect.Append(p);
        a.out[1].push_back(geometry(std::make_unique<ON_PolylineCurve>(rect)));
        a.out[2].push_back(Value::integer(r.count));
        if (r.count < int(gs.size())) a.warnings.push_back(tr("%1 part(s) do not fit on the plate: they are set out beside it (Left).", int(gs.size()) - r.count));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Parts laid in rows on a plate Width by Depth from the origin, Gap apart and from the edges, their bottoms on it, turned a quarter round when that saves room (Plate Layout; 0: the scale's, a 120 x 68 mm printer plate at Jewelry, a 2.44 x 1.22 m sheet at Architecture). Those that do not fit come out as Left, set out beside the plate"));
    return k;
}

// ---------------------------------------------------------------- bake.layer_group and filter.range

NodeKind bakeLayerGroupKind()
{
    NodeKind k = kind("bake.layer_group", "Bake Layer Group", "Model");
    k.inputs = {in("Object", Type::Geometry), maybe(in("Layer", Type::Text)), maybe(in("Group", Type::Text))};
    k.outputs = {out("Object", Type::Geometry)};
    k.run = [](RunArgs& a, std::string& error) {
        const ON_Geometry* g = geometryOf(a.in[0]);
        if (!g) return error = tr("Object: geometry to bake."), false;
        model::Attrs at = model::attrsOf(*g);
        if (!a.in[1].empty() && !words(a.in[1]).empty()) at.layer = words(a.in[1]);
        if (!a.in[2].empty() && !words(a.in[2]).empty()) {
            auto ut = at.userText.value_or(std::vector<std::pair<std::string, std::string>>{});
            ut.erase(std::remove_if(ut.begin(), ut.end(), [](const auto& kv) { return kv.first == kBakeGroupKey; }), ut.end());
            ut.emplace_back(kBakeGroupKey, words(a.in[2]));
            at.userText = ut;
        }
        std::shared_ptr<ON_Geometry> c(static_cast<ON_Geometry*>(g->Duplicate()));
        model::putAttrs(*c, at);
        a.out[0].push_back(Value::geometry(c));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Where an object goes when baked (Bake Layer Group): onto Layer (a full name, Parent::Child, made when missing) and into the model group named Group (objects given the same group name in one bake become one group). Bake sorted by a list of layer or group names to keep a piece's parts or a facade's systems apart"));
    return k;
}

double measure(const ON_Geometry& g, const std::string& key, bool& ok)
{
    ok = true;
    const ON_BoundingBox b = boxOf(g);
    if (key == "x") return b.Center().x;
    if (key == "y") return b.Center().y;
    if (key == "z") return b.Center().z;
    if (key == "width") return b.m_max.x - b.m_min.x;
    if (key == "depth") return b.m_max.y - b.m_min.y;
    if (key == "height") return b.m_max.z - b.m_min.z;
    if (key == "size") return b.Diagonal().Length();
    if (key == "length")
        if (const auto* c = ON_Curve::Cast(&g)) return geval::curveLength(*c);
    std::unique_ptr<ON_Brep> keep;
    const ON_Brep* br = ON_Brep::Cast(&g);
    if (!br)
        if (const auto* e = ON_Extrusion::Cast(&g)) keep.reset(e->BrepForm()), br = keep.get();
    if (key == "volume") {
        if (br && br->IsSolid()) return std::abs(brepVolume(*br).value);
        if (const auto* m = ON_Mesh::Cast(&g); m && m->IsClosed()) return std::abs(meshVolume(*m));
    }
    if (key == "area") {
        if (br) return std::abs(brepArea(*br).value);
        if (const auto* m = ON_Mesh::Cast(&g)) return meshArea(*m);
        if (const auto* c = ON_Curve::Cast(&g)) {
            Measured mm;
            if (enclosedArea(*c, 1e-6, mm)) return std::abs(mm.value);
        }
    }
    ok = false;
    return 0;
}

NodeKind filterRangeKind()
{
    NodeKind k = kind("filter.range", "Filter Range", "Model");
    k.inputs = {whole("Content", Type::Any), in("Key", Type::Text, text("Volume")), in("Min", Type::Number, num(0)), in("Max", Type::Number, num(0))};
    k.inputs[1].choices = [] { return listChoices({"Volume", "Area", "Length", "Size", "Width", "Depth", "Height", "X", "Y", "Z"}); };
    k.outputs = {out("In", Type::Any), out("Out", Type::Any), out("Values", Type::Number)};
    k.outputs[0].list = k.outputs[1].list = k.outputs[2].list = true;
    k.run = [](RunArgs& a, std::string& error) {
        std::string key;
        for (char c : words(a.in[1])) key += char(std::tolower(static_cast<unsigned char>(c)));
        if (key.empty()) return error = tr("Key: a measure (Volume, Area, Length, Size, Width, Depth, Height, X, Y, Z) or a user text key."), false;
        const double lo = number(a.in[2]), hi = number(a.in[3]);
        int unread = 0;
        for (const Value& v : a.in[0]) {
            double x = 0;
            bool ok = false;
            if (const ON_Geometry* g = geometryOf(v)) {
                x = measure(*g, key, ok);
                if (!ok) {  // an attribute: a user text key whose value reads as a number
                    const model::Attrs at = model::attrsOf(*g);
                    if (at.userText)
                        for (const auto& [uk, uv] : *at.userText) {
                            std::string lk;
                            for (char c : uk) lk += char(std::tolower(static_cast<unsigned char>(c)));
                            if (lk != key) continue;
                            char* end = nullptr;
                            x = std::strtod(uv.c_str(), &end);
                            ok = end && end != uv.c_str();
                        }
                }
            } else if (const auto* n = v.asNumber()) {
                x = *n, ok = true;
            } else if (const auto* i = v.asInteger()) {
                x = double(*i), ok = true;
            }
            if (!ok) {
                ++unread;
                a.out[1].push_back(v);
                continue;
            }
            a.out[2].push_back(Value::number(x));
            a.out[(x >= lo - 1e-12 && (hi <= lo || x <= hi + 1e-12)) ? 0 : 1].push_back(v);
        }
        if (unread) a.warnings.push_back(tr("%1 item(s) have no %2: they went to Out.", unread, words(a.in[1])));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Objects (or numbers) kept when a measure or an attribute lies between Min and Max (Filter Range; Max at or below Min: no upper limit): Volume, Area, Length, Size (the box's diagonal), Width, Depth, Height, X, Y, Z (the box's middle), or a user text key whose value is a number. Filter Content takes names, layers and text; this takes ranges"));
    return k;
}

[[maybe_unused]] const bool kAdded = addKindSource([] {
    return std::vector<NodeKind>{twoViewsKind(), hollowKind(), humanKind(), filigreeKind(), treeKind(), layoutKind(), bakeLayerGroupKind(), filterRangeKind()};
});

}  // namespace
}  // namespace dn::nodes::kindlib
