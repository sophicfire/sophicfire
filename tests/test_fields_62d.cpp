// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 62D (docs/commands/batch62_live_modeling.md, "62D 场"): fields (core/Fields.h). Each kind against its analytic value;
// each blend mode, remap and clamp; a field masking each modifier type; a field handle dragged with the masked modifier
// following live (timed); Field to Attribute against card 44C's distance measure, into Element Code and Copy to Points;
// save and reload; undo and redo; the commands.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Fields.h"
#include "core/File3dm.h"
#include "core/MeshPrimitives.h"
#include "core/Modifiers.h"
#include "core/ObjectDesign.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/MeasureFields.h"
#include "core/nodes/ModelRefs.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol = 1e-9) { return std::abs(a - b) <= tol; }

std::string num(double v)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.15g", v);
    return buf;
}

dn::FieldLayer layer(dn::FieldKind k, std::vector<std::pair<std::string, std::string>> values, const dn::Document* doc = nullptr)
{
    dn::FieldLayer l = dn::defaultFieldLayer(k, ON_BoundingBox(P(-5, -5, -5), P(5, 5, 5)));
    l.id = "f1";
    for (const auto& [n, v] : values) {
        std::string why;
        if (!dn::setFieldParam(l, n, v, doc, why)) std::printf("    setFieldParam %s=%s: %s\n", n.c_str(), v.c_str(), why.c_str());
    }
    return l;
}

dn::FieldDef one(const dn::FieldLayer& l)
{
    dn::FieldDef f;
    f.layers.push_back(l);
    f.nextId = 2;
    return f;
}

// A mesh column 4 x 4 x 24 centred on the z axis, finely divided (each vertex moves on its own under a deformation).
std::unique_ptr<ON_Mesh> column(int nz = 24)
{
    const std::array<ON_3dPoint, 8> c = {P(-2, -2, 0), P(2, -2, 0), P(2, 2, 0), P(-2, 2, 0), P(-2, -2, 24), P(2, -2, 24), P(2, 2, 24), P(-2, 2, 24)};
    return dn::meshBox(c, 4, 4, nz);
}

bool addLayer(dn::Document& doc, dn::ObjectId id, dn::ModKind k, std::vector<std::pair<std::string, std::string>> values, std::string* why = nullptr)
{
    const dn::Object* o = doc.find(id);
    auto s = dn::stackOf(doc, *o);
    dn::evaluateStack(*s, doc.absoluteTolerance(), true);
    dn::Modifier m = dn::defaultModifier(k, s->layers.empty() ? *s->base : *s->cache.back().geometry, ON_Plane::World_xy);
    m.id = "m" + std::to_string(s->nextId++);
    std::string w;
    for (const auto& [n, v] : values)
        if (!dn::setParam(m, n, v, &doc, w)) {
            if (why) *why = w;
            std::printf("    setParam %s: %s\n", n.c_str(), w.c_str());
            return false;
        }
    s->layers.push_back(m);
    doc.beginUndo("add modifier");
    const bool ok = dn::applyStack(doc, id, s, why);
    doc.endUndo();
    return ok;
}

// The largest distance between matching mesh vertices (1e300 when the counts differ).
double meshDiff(const ON_Geometry& a, const ON_Geometry& b)
{
    const auto* ma = ON_Mesh::Cast(&a);
    const auto* mb = ON_Mesh::Cast(&b);
    if (!ma || !mb || ma->VertexCount() != mb->VertexCount()) return 1e300;
    double w = 0;
    for (int i = 0; i < ma->VertexCount(); ++i) w = std::max(w, ON_3dPoint(ma->Vertex(i)).DistanceTo(ON_3dPoint(mb->Vertex(i))));
    return w;
}

int vertexCount(const ON_Geometry& g)
{
    const auto* m = ON_Mesh::Cast(&g);
    return m ? m->VertexCount() : -1;
}

std::string tmpFile(const char* name) { return (std::filesystem::temp_directory_path() / name).string(); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<std::string> in)
    {
        for (const std::string& t : in) run.typed(t);
    }
    // A whole command line: its name, then the rest as its arguments (as run_command gives it).
    void line(const std::string& text)
    {
        const size_t sp = text.find(' ');
        run.start(text.substr(0, sp), sp == std::string::npos ? std::string() : text.substr(sp + 1));
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
};

}  // namespace

// ---- 1. every kind against its analytic value ----------------------------------------------------------------------------------

TEST(fields_62d_1_kinds_analytic)
{
    // Sphere: 1 within Radius - Falloff, 0 from Radius, straight between.
    {
        const auto f = one(layer(dn::FieldKind::Sphere, {{"Center", "1,2,3"}, {"Radius", "4"}, {"Falloff", "2"}, {"Smooth", "No"}}));
        CHECK(near(dn::fieldValue(f, P(1, 2, 3)), 1));
        CHECK(near(dn::fieldValue(f, P(2, 2, 3)), 1));
        CHECK(near(dn::fieldValue(f, P(1, 5, 3)), 0.5));    // 3 away
        CHECK(near(dn::fieldValue(f, P(1, 2, 5.5)), 0.75));  // 2.5 away
        CHECK(near(dn::fieldValue(f, P(5, 2, 3)), 0));       // 4 away
        CHECK(near(dn::fieldValue(f, P(9, 9, 9)), 0));
        // Smooth (the default for a sphere): eased by 3t² - 2t³.
        const auto s = one(layer(dn::FieldKind::Sphere, {{"Center", "1,2,3"}, {"Radius", "4"}, {"Falloff", "2"}}));
        CHECK(s.layers[0].smooth);
        CHECK(near(dn::fieldValue(s, P(1, 5, 3)), 0.5));
        CHECK(near(dn::fieldValue(s, P(1, 2, 5.5)), 0.84375));
        CHECK(near(dn::fieldValue(s, P(1, 2, 6.5)), 0.15625));
    }
    // Box: 1 inside the box shrunk by Falloff, 0 outside, straight between (per side); turned with its object.
    {
        auto f = one(layer(dn::FieldKind::Box, {{"Center", "0,0,0"}, {"Size", "10,6,4"}, {"Falloff", "1"}, {"Smooth", "No"}}));
        CHECK(near(dn::fieldValue(f, P(0, 0, 0)), 1));
        CHECK(near(dn::fieldValue(f, P(3.9, 1.9, 0.9)), 1));
        CHECK(near(dn::fieldValue(f, P(4.5, 0, 0)), 0.5));
        CHECK(near(dn::fieldValue(f, P(0, 2.75, 0)), 0.25));
        CHECK(near(dn::fieldValue(f, P(4.5, 2.75, 0)), 0.25));  // the side furthest in wins
        CHECK(near(dn::fieldValue(f, P(5.5, 0, 0)), 0));
        ON_Xform turn;
        turn.Rotation(ON_PI / 2, ON_3dVector::ZAxis, ON_3dPoint::Origin);
        const auto t = dn::transformedField(f, turn);  // now 6 along x, 10 along y
        CHECK(near(dn::fieldValue(t, P(0, 4.5, 0)), 0.5));
        CHECK(near(dn::fieldValue(t, P(4.5, 0, 0)), 0));
    }
    // Linear: a ramp from Start (0) to End (1), flat across.
    {
        const auto f = one(layer(dn::FieldKind::Linear, {{"Start", "0,0,0"}, {"End", "10,0,0"}}));
        CHECK(near(dn::fieldValue(f, P(2.5, 0, 0)), 0.25));
        CHECK(near(dn::fieldValue(f, P(2.5, 7, -3)), 0.25));
        CHECK(near(dn::fieldValue(f, P(-1, 0, 0)), 0));
        CHECK(near(dn::fieldValue(f, P(12, 0, 0)), 1));
    }
    // Radial: by angle round the axis from the start direction; by the distance from the axis.
    {
        const auto f = one(layer(dn::FieldKind::Radial, {{"Center", "0,0,0"}, {"Axis", "0,0,1"}, {"Mode", "Angle"}, {"Angle", "360"}, {"Smooth", "No"}}));
        CHECK(near(dn::fieldValue(f, P(1, 0, 0)), 0));
        CHECK(near(dn::fieldValue(f, P(0, 1, 5)), 0.25));
        CHECK(near(dn::fieldValue(f, P(-3, 0, 0)), 0.5));
        CHECK(near(dn::fieldValue(f, P(0, -1, 0)), 0.75));
        const auto h = one(layer(dn::FieldKind::Radial, {{"Center", "0,0,0"}, {"Axis", "0,0,1"}, {"Mode", "Angle"}, {"Angle", "90"}, {"Smooth", "No"}}));
        CHECK(near(dn::fieldValue(h, P(1, 1, 0)), 0.5));
        CHECK(near(dn::fieldValue(h, P(-1, 1, 0)), 1));
        const auto d = one(layer(dn::FieldKind::Radial, {{"Center", "0,0,0"}, {"Axis", "0,0,1"}, {"Mode", "Distance"}, {"Radius", "4"}, {"Falloff", "4"}, {"Smooth", "No"}}));
        CHECK(near(dn::fieldValue(d, P(2, 0, 7)), 0.5));
        CHECK(near(dn::fieldValue(d, P(0, 3, -9)), 0.25));
    }
    // Curve and Object: by the distance to them (the objects come from a document, by #id).
    {
        dn::Document doc;
        const auto line = doc.add(ON_LineCurve(P(0, 0, 0), P(10, 0, 0)));
        const auto f = one(layer(dn::FieldKind::Curve, {{"Curve", "#" + std::to_string(line)}, {"Radius", "2"}, {"Falloff", "2"}, {"Smooth", "No"}}, &doc));
        CHECK(near(dn::fieldValue(f, P(5, 0, 0)), 1));
        CHECK(near(dn::fieldValue(f, P(5, 1, 0)), 0.5, 1e-7));
        CHECK(near(dn::fieldValue(f, P(5, 0, 1.5)), 0.25, 1e-7));
        CHECK(near(dn::fieldValue(f, P(12, 0, 0)), 0, 1e-7));
        ON_3dPoint c[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)};
        std::unique_ptr<ON_Brep> box(ON_BrepBox(c));
        const auto b = doc.add(*box);
        const auto o = one(layer(dn::FieldKind::Object, {{"Target", "#" + std::to_string(b)}, {"Radius", "4"}, {"Falloff", "4"}, {"Smooth", "No"}}, &doc));
        CHECK(near(dn::fieldValue(o, P(12, 5, 5)), 0.5, 1e-6));
        CHECK(near(dn::fieldValue(o, P(5, 5, 13)), 0.25, 1e-6));
        CHECK(near(dn::fieldValue(o, P(5, 5, 5)), 1));  // inside the closed box
        CHECK(near(dn::fieldValue(o, P(15, 5, 5)), 0, 1e-6));
        std::string why;
        dn::FieldLayer bad = o.layers[0];
        CHECK(!dn::setFieldParam(bad, "Target", "#999", &doc, why) && why.find("no object") != std::string::npos);
    }
    // Noise: 0.5 on its lattice's points (each octave's gradient noise is 0 there), 0..1 everywhere, the same each time,
    // another seed another pattern.
    {
        const auto f = one(layer(dn::FieldKind::Noise, {{"Center", "0,0,0"}, {"Scale", "5"}, {"Seed", "3"}, {"Octaves", "3"}}));
        for (int i = -2; i <= 2; ++i) CHECK(near(dn::fieldValue(f, P(5.0 * i, 10, -5)), 0.5));
        double lo = 1, hi = 0;
        bool same = true, differs = false;
        const auto g = one(layer(dn::FieldKind::Noise, {{"Center", "0,0,0"}, {"Scale", "5"}, {"Seed", "4"}, {"Octaves", "3"}}));
        for (int i = 0; i < 400; ++i) {
            const ON_3dPoint p(std::sin(i * 1.3) * 17, std::cos(i * 0.7) * 13, i * 0.11);
            const double v = dn::fieldValue(f, p);
            lo = std::min(lo, v), hi = std::max(hi, v);
            same = same && dn::fieldValue(f, p) == v;
            differs = differs || std::abs(dn::fieldValue(g, p) - v) > 1e-3;
        }
        CHECK(lo >= 0 && hi <= 1 && hi - lo > 0.3);
        CHECK(same && differs);
    }
    // Image: a picture's brightness projected along the plane's normal (bilinear between the pixels' middles).
    {
        dn::FieldLayer l = layer(dn::FieldKind::Image, {{"Origin", "0,0,0"}, {"Width", "10"}, {"Height", "10"}});
        auto img = std::make_shared<dn::GrayImage>();
        img->width = 2, img->height = 2;
        img->values = {0.0f, 1.0f, 0.5f, 0.25f};  // row 0 is the top
        l.image = img;
        const auto f = one(l);
        CHECK(near(dn::fieldValue(f, P(2.5, 7.5, 33)), 0, 1e-7));    // the top left pixel's middle
        CHECK(near(dn::fieldValue(f, P(7.5, 7.5, -4)), 1, 1e-7));    // top right
        CHECK(near(dn::fieldValue(f, P(2.5, 2.5, 0)), 0.5, 1e-7));   // bottom left
        CHECK(near(dn::fieldValue(f, P(5, 5, 0)), 0.4375, 1e-7));     // the middle: the four's mean
        CHECK(near(dn::fieldValue(f, P(5, 7.5, 0)), 0.5, 1e-7));     // between the top two
        CHECK(near(dn::fieldValue(f, P(-1, 5, 0)), 0));               // off the picture
        // A picture file goes through the reader given (the window's; here a made-up one), kept at most 256 across.
        dn::FieldLayer m = l;
        std::string why;
        CHECK(dn::setFieldParam(m, "Image", "/no/such/pic.png", nullptr, why, [](const std::string& path) -> std::optional<dn::GrayImage> {
            if (path != "/no/such/pic.png") return std::nullopt;
            dn::GrayImage g;
            g.width = 512, g.height = 4;
            g.values.assign(512 * 4, 0.75f);
            return g;
        }));
        CHECK(m.image && m.image->width == 256 && m.image->height == 4 && m.imageName == "pic.png");
        CHECK(near(dn::fieldValue(one(m), P(3, 3, 0)), 0.75, 1e-6));
    }
}

// ---- 2. blending, strength, remap, clamp --------------------------------------------------------------------------------------

TEST(fields_62d_2_blend_remap_clamp)
{
    // Two linear ramps crossing: at (2.5, 7.5) the first is 0.25, the second 0.75.
    const dn::FieldLayer a = layer(dn::FieldKind::Linear, {{"Start", "0,0,0"}, {"End", "10,0,0"}});
    const double av = 0.25, bv = 0.75;
    const ON_3dPoint at = P(2.5, 7.5, 0);
    struct Case {
        const char* blend;
        double want;
    };
    const Case cases[] = {{"Add", 1.0},          {"Multiply", av * bv}, {"Max", bv},
                          {"Min", av},           {"Subtract", 0.0},     {"Invert", av + bv - 2 * av * bv}};
    for (const Case& c : cases) {
        dn::FieldDef f = one(a);
        dn::FieldLayer b = layer(dn::FieldKind::Linear, {{"Start", "0,0,0"}, {"End", "0,10,0"}, {"Blend", c.blend}});
        b.id = "f2";
        f.layers.push_back(b);
        const double v = dn::fieldValue(f, at);
        CHECK(near(v, c.want));
        if (!near(v, c.want)) std::printf("    %s: %g, want %g\n", c.blend, v, c.want);
    }
    // Subtract the other way round: 0.75 - 0.25.
    {
        dn::FieldDef f = one(layer(dn::FieldKind::Linear, {{"Start", "0,0,0"}, {"End", "0,10,0"}}));
        dn::FieldLayer b = a;
        b.id = "f2";
        b.blend = dn::FieldBlend::Subtract;
        f.layers.push_back(b);
        CHECK(near(dn::fieldValue(f, at), 0.5));
        // Add over 1 stays 1; Strength 0.5 mixes half of the change in; a layer turned off does nothing.
        f.layers[1].blend = dn::FieldBlend::Add;
        CHECK(near(dn::fieldValue(f, at), 1));
        f.layers[1].strength = 0.5;
        CHECK(near(dn::fieldValue(f, at), 0.875));
        f.layers[1].enabled = false;
        CHECK(near(dn::fieldValue(f, at), 0.75));
    }
    // Invert of a layer that is 1 everywhere turns the field over.
    {
        dn::FieldDef f = one(a);
        dn::FieldLayer all = layer(dn::FieldKind::Sphere, {{"Center", "0,0,0"}, {"Radius", "1000"}, {"Falloff", "0"}, {"Blend", "Invert"}});
        all.id = "f2";
        f.layers.push_back(all);
        CHECK(near(dn::fieldValue(f, P(2.5, 0, 0)), 0.75));
        CHECK(near(dn::fieldValue(f, P(8, 0, 0)), 0.2));
    }
    // Remap: through points (straight between); clamp after it.
    {
        dn::FieldLayer r = a;
        std::string why;
        CHECK(dn::setFieldParam(r, "Remap", "0,0;0.5,1;1,0", nullptr, why));  // a tent
        CHECK(near(dn::fieldValue(one(r), P(2.5, 0, 0)), 0.5));
        CHECK(near(dn::fieldValue(one(r), P(5, 0, 0)), 1));
        CHECK(near(dn::fieldValue(one(r), P(7.5, 0, 0)), 0.5));
        CHECK(dn::setFieldParam(r, "ClampMax", "0.6", nullptr, why) && dn::setFieldParam(r, "ClampMin", "0.1", nullptr, why));
        CHECK(near(dn::fieldValue(one(r), P(5, 0, 0)), 0.6));
        CHECK(near(dn::fieldValue(one(r), P(0, 0, 0)), 0.1));
        CHECK(near(dn::fieldValue(one(r), P(2.5, 0, 0)), 0.5));
        CHECK(dn::setFieldParam(r, "Remap", "None", nullptr, why) && r.remap.empty());
        CHECK(!dn::setFieldParam(r, "Remap", "a,b", nullptr, why));
        CHECK(!dn::setFieldParam(r, "Blend", "Screen", nullptr, why) && why.find("Add, Multiply") != std::string::npos);
        CHECK(!dn::setFieldParam(r, "Wobble", "3", nullptr, why) && why.find("Start, End") != std::string::npos);
    }
    // Every result stays 0..1 whatever the layers do.
    {
        dn::FieldDef f = one(a);
        for (int k = 0; k < 6; ++k) {
            dn::FieldLayer b = layer(dn::FieldKind::Noise, {{"Scale", "3"}, {"Seed", std::to_string(k)}});
            b.id = "f" + std::to_string(k + 2);
            b.blend = dn::FieldBlend(k);
            f.layers.push_back(b);
        }
        bool inside = true;
        for (int i = 0; i < 200; ++i) {
            const double v = dn::fieldValue(f, P(i * 0.07, std::sin(i) * 4, std::cos(i) * 3));
            inside = inside && v >= 0 && v <= 1;
        }
        CHECK(inside);
    }
}

// ---- 3. a field masking each modifier type ---------------------------------------------------------------------------------------

TEST(fields_62d_3_mask_per_modifier)
{
    dn::Document doc;
    // A sphere field round the top of the column, hard (no falloff) and soft.
    const auto hard = dn::addField(doc, one(layer(dn::FieldKind::Sphere, {{"Center", "0,0,24"}, {"Radius", "9"}, {"Falloff", "0"}})));
    const auto soft = dn::addField(doc, one(layer(dn::FieldKind::Sphere, {{"Center", "0,0,24"}, {"Radius", "14"}, {"Falloff", "14"}})));
    CHECK(hard && soft && dn::isField(*doc.find(hard)->geometry));
    const auto hardDef = dn::fieldOf(*doc.find(hard)->geometry);
    const auto softDef = dn::fieldOf(*doc.find(soft)->geometry);
    // Deformations: each vertex moved by the value at its place times the full movement.
    for (dn::ModKind k : {dn::ModKind::Twist, dn::ModKind::Bend, dn::ModKind::Taper}) {
        const auto plain = doc.add(*column());
        const auto masked = doc.add(*column());
        const auto half = doc.add(*column());
        std::vector<std::pair<std::string, std::string>> v;
        if (k == dn::ModKind::Twist) v = {{"Start", "0,0,0"}, {"End", "0,0,24"}, {"Degrees", "180"}};
        if (k == dn::ModKind::Bend) v = {{"Start", "0,0,0"}, {"End", "0,0,24"}, {"Degrees", "60"}, {"Direction", "1,0,0"}};
        if (k == dn::ModKind::Taper) v = {{"Start", "0,0,0"}, {"End", "0,0,24"}, {"Factor", "0.3"}};
        CHECK(addLayer(doc, plain, k, v));
        auto vm = v;
        vm.push_back({"Mask", "#" + std::to_string(hard)});
        CHECK(addLayer(doc, masked, k, vm));
        auto vh = v;
        vh.push_back({"Mask", "#" + std::to_string(soft)});
        CHECK(addLayer(doc, half, k, vh));
        const auto* base = ON_Mesh::Cast(doc.find(plain)->modifiers->base.get());
        const auto* full = ON_Mesh::Cast(doc.find(plain)->geometry.get());
        const auto* m = ON_Mesh::Cast(doc.find(masked)->geometry.get());
        const auto* h = ON_Mesh::Cast(doc.find(half)->geometry.get());
        CHECK(base && full && m && h && m->VertexCount() == base->VertexCount() && h->VertexCount() == base->VertexCount());
        if (!base || !full || !m || !h) continue;
        double worstIn = 0, worstOut = 0, worstHalf = 0;
        int in = 0, out = 0;
        for (int i = 0; i < base->VertexCount(); ++i) {
            const ON_3dPoint p = base->Vertex(i), q = full->Vertex(i);
            const double w = dn::fieldValue(*hardDef, p);
            if (w >= 1) worstIn = std::max(worstIn, ON_3dPoint(m->Vertex(i)).DistanceTo(q)), ++in;
            else worstOut = std::max(worstOut, ON_3dPoint(m->Vertex(i)).DistanceTo(p)), ++out;
            const double ws = dn::fieldValue(*softDef, p);
            worstHalf = std::max(worstHalf, ON_3dPoint(h->Vertex(i)).DistanceTo(p + (q - p) * ws));
        }
        CHECK(in > 10 && out > 10);
        CHECK(worstIn < 1e-5 && worstOut < 1e-5 && worstHalf < 1e-5);
        if (!(worstIn < 1e-5 && worstOut < 1e-5 && worstHalf < 1e-5))
            std::printf("    %s masked: inside off by %g, outside by %g, soft by %g\n", dn::modifierKindName(k), worstIn, worstOut, worstHalf);
        // get_object says the mask, which field and what it means for this type.
        dn::Info details = dn::Info::mapOf();
        dn::addDesignDetails(doc, *doc.find(masked), details);
        const std::string j = details.json();
        CHECK(j.find("\"mask\":\"field object " + std::to_string(hard) + " (Sphere)\"") != std::string::npos);
        CHECK(j.find("\"mask_field\":" + std::to_string(hard)) != std::string::npos && j.find("mask_means") != std::string::npos);
    }
    // Smooth: each vertex goes the value's share of the way from where it was to where Smooth puts it.
    {
        const auto plain = doc.add(*column(8));
        const auto masked = doc.add(*column(8));
        CHECK(addLayer(doc, plain, dn::ModKind::Smooth, {{"Factor", "1"}, {"Steps", "3"}, {"FixBoundaries", "No"}}));
        CHECK(addLayer(doc, masked, dn::ModKind::Smooth, {{"Factor", "1"}, {"Steps", "3"}, {"FixBoundaries", "No"}, {"Mask", "#" + std::to_string(soft)}}));
        const auto* base = ON_Mesh::Cast(doc.find(plain)->modifiers->base.get());
        const auto* full = ON_Mesh::Cast(doc.find(plain)->geometry.get());
        const auto* m = ON_Mesh::Cast(doc.find(masked)->geometry.get());
        CHECK(base && full && m && m->VertexCount() == base->VertexCount());
        double worst = 0;
        if (base && full && m && m->VertexCount() == base->VertexCount())
            for (int i = 0; i < base->VertexCount(); ++i) {
                const ON_3dPoint p = base->Vertex(i), q = full->Vertex(i);
                worst = std::max(worst, ON_3dPoint(m->Vertex(i)).DistanceTo(p + (q - p) * dn::fieldValue(*softDef, p)));
            }
        CHECK(worst < 1e-5);
    }
    // Copies: a copy only where the value at its middle is at least 0.5 (the one in place always).
    {
        const auto row = doc.add(*column(2));
        const auto ramp = dn::addField(doc, one(layer(dn::FieldKind::Linear, {{"Start", "0,0,0"}, {"End", "40,0,0"}})));
        // Copies at x 0, 10, 20, 30, 40: values 0, 0.25, 0.5, 0.75, 1 -> the one in place and the three from 0.5 on.
        CHECK(addLayer(doc, row, dn::ModKind::Repeat, {{"Count", "5"}, {"Spacing", "10"}, {"Axis", "0"}, {"Mask", "#" + std::to_string(ramp)}}));
        const int per = vertexCount(*doc.find(row)->modifiers->base);
        CHECK(vertexCount(*doc.find(row)->geometry) == 4 * per);
        const ON_BoundingBox bb = doc.find(row)->geometry->BoundingBox();
        CHECK(near(bb.m_min.x, -2) && near(bb.m_max.x, 42));
        // Mirror (Keep=Yes) where the mirrored half has 0 there: only the input.
        const auto mir = doc.add(*column(2));
        CHECK(addLayer(doc, mir, dn::ModKind::Mirror, {{"Axis", "0"}, {"Origin", "-5,0,0"}, {"Keep", "Yes"}, {"Mask", "#" + std::to_string(ramp)}}));
        CHECK(vertexCount(*doc.find(mir)->geometry) == per);
        const auto mir2 = doc.add(*column(2));
        CHECK(addLayer(doc, mir2, dn::ModKind::Mirror, {{"Axis", "0"}, {"Origin", "25,0,0"}, {"Keep", "Yes"}, {"Mask", "#" + std::to_string(ramp)}}));
        CHECK(vertexCount(*doc.find(mir2)->geometry) == 2 * per);
    }
    // Shell: the thickness scaled by the value at the object's middle.
    {
        const std::array<ON_3dPoint, 4> c = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0)};
        const auto plate = doc.add(*dn::meshPlane(c, 4, 4));
        const auto half = dn::addField(doc, one(layer(dn::FieldKind::Linear, {{"Start", "0,0,0"}, {"End", "10,0,0"}})));  // 0.5 at the middle
        CHECK(addLayer(doc, plate, dn::ModKind::Shell, {{"Thickness", "2"}, {"Mask", "#" + std::to_string(half)}}));
        const ON_BoundingBox bb = doc.find(plate)->geometry->BoundingBox();
        CHECK(near(bb.m_max.z - bb.m_min.z, 1, 1e-6));
        CHECK(doc.find(plate)->modifiers->cache[0].problem.empty());
    }
    // Fillet: only the edges whose middle the field is on (here: those near x = 10).
    {
        ON_3dPoint c[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)};
        std::unique_ptr<ON_Brep> b(ON_BrepBox(c));
        const auto both = doc.add(*b);
        const auto masked = doc.add(*b);
        const auto east = dn::addField(doc, one(layer(dn::FieldKind::Box, {{"Center", "10,5,5"}, {"Size", "4,30,30"}, {"Falloff", "0"}})));
        // Two top edges: the one along y at x = 10 and the one along y at x = 0.
        const ON_Brep& bb = *ON_Brep::Cast(doc.find(both)->geometry.get());
        std::string list;
        for (int e = 0; e < bb.m_E.Count(); ++e) {
            const ON_3dPoint m = bb.m_E[e].PointAt(bb.m_E[e].Domain().Mid());
            if (near(m.z, 10, 1e-6) && (near(m.x, 10, 1e-6) || near(m.x, 0, 1e-6)) && near(m.y, 5, 1e-6)) list += (list.empty() ? "" : ",") + std::to_string(e);
        }
        CHECK(std::count(list.begin(), list.end(), ',') == 1);
        CHECK(addLayer(doc, both, dn::ModKind::Fillet, {{"Edges", list}, {"Radius", "1"}}));
        CHECK(addLayer(doc, masked, dn::ModKind::Fillet, {{"Edges", list}, {"Radius", "1"}, {"Mask", "#" + std::to_string(east)}}));
        const int fb = ON_Brep::Cast(doc.find(both)->geometry.get())->m_F.Count();
        const int fm = ON_Brep::Cast(doc.find(masked)->geometry.get())->m_F.Count();
        CHECK(fb == 8 && fm == 7);
        if (fb != 8 || fm != 7) std::printf("    fillet faces: both %d, masked %d\n", fb, fm);
    }
    // A mask that is not a field is refused; None takes it off.
    {
        const auto plain = doc.add(*column(2));
        std::string why;
        CHECK(!addLayer(doc, plain, dn::ModKind::Twist, {{"Mask", "#" + std::to_string(plain)}}, &why));
        CHECK(why.find("is no field") != std::string::npos);
        dn::Modifier m;
        CHECK(dn::setParam(m, "Mask", "#" + std::to_string(hard), &doc, why) && m.maskField);
        CHECK(dn::setParam(m, "Mask", "None", &doc, why) && !m.maskField && ON_UuidIsNil(m.mask));
    }
    for (int k = 0; k <= int(dn::ModKind::MorphBlend); ++k) CHECK(std::string(dn::modifierMaskMeaning(dn::ModKind(k))).size() > 20);
}

// ---- 4. dragging a field handle: the masked modifier follows live --------------------------------------------------------------

TEST(fields_62d_4_handle_drag_live_bench)
{
    dn::Document doc;
    const auto field = dn::addField(doc, one(layer(dn::FieldKind::Sphere, {{"Center", "0,0,20"}, {"Radius", "8"}, {"Falloff", "6"}})));
    const auto col = doc.add(*column());
    CHECK(addLayer(doc, col, dn::ModKind::Twist, {{"Start", "0,0,0"}, {"End", "0,0,24"}, {"Degrees", "180"}, {"Mask", "#" + std::to_string(field)}}));
    CHECK(addLayer(doc, col, dn::ModKind::Taper, {{"Start", "0,0,0"}, {"End", "0,0,24"}, {"Factor", "0.6"}}));
    CHECK(dn::maskedBy(doc, field) == std::vector<dn::ObjectId>{col});
    const auto stackBefore = doc.find(col)->modifiers;
    const auto geoBefore = doc.find(col)->geometry;
    const auto fieldGeoBefore = doc.find(field)->geometry;
    const size_t undoBefore = doc.undoCount();
    // The handles: center, radius, falloff.
    const auto hs = dn::fieldHandles(*dn::fieldOf(*fieldGeoBefore));
    CHECK(hs.size() == 3 && hs[0].name == "center" && hs[1].name == "radius" && near(hs[1].at.DistanceTo(P(0, 0, 20)), 8));
    // Drag the centre down 16 in 24 frames: each frame the field (coarse preview) and the masked column, nothing recorded.
    std::vector<std::pair<dn::ObjectId, std::shared_ptr<const ON_Geometry>>> before;
    double worst = 0, total = 0;
    int frames = 0;
    bool followed = true;
    dn::FieldDef f = *dn::fieldOf(*fieldGeoBefore);
    for (int i = 1; i <= 24; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        CHECK(dn::moveFieldHandle(f, "f1", "center", P(0, 0, 20 - 16.0 * i / 24)));
        doc.swapGeometry(field, dn::fieldGeometry(f, 1500));
        const int shown = dn::showMaskedLive(doc, field, f, &before);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        worst = std::max(worst, ms), total += ms, ++frames;
        followed = followed && shown == 1;
        // What is shown is the stack with this field, worked out coarse.
        auto st = dn::editedCopy(*doc.find(col)->modifiers, 0);
        st->layers[0].maskField = std::make_shared<const dn::FieldDef>(f);
        const auto want = dn::evaluateStack(*st, doc.absoluteTolerance(), false).geometry;
        followed = followed && want && meshDiff(*want, *doc.find(col)->geometry) < 1e-9;
    }
    CHECK(followed);
    CHECK(doc.undoCount() == undoBefore && doc.find(col)->modifiers == stackBefore);
    CHECK(meshDiff(*geoBefore, *doc.find(col)->geometry) > 0.5);  // it did move
    // Let go: everything put back as it was, then one undo step that sets the field (the column follows in it).
    for (const auto& [id, g] : before) doc.swapGeometry(id, g);
    doc.swapGeometry(field, fieldGeoBefore);
    const auto t0 = std::chrono::steady_clock::now();
    doc.beginUndo("drag field");
    CHECK(dn::setField(doc, field, f));
    doc.endUndo();
    const double releaseMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(doc.undoCount() == undoBefore + 1);
    const auto stAfter = doc.find(col)->modifiers;
    CHECK(stAfter != stackBefore && stAfter->layers[0].maskField && *stAfter->layers[0].maskField == f);
    const auto fine = dn::evaluateStack(*dn::editedCopy(*stAfter, 0), doc.absoluteTolerance(), true).geometry;
    CHECK(fine && meshDiff(*fine, *doc.find(col)->geometry) < 1e-9);
    // Undo: the field and the column as before the drag; redo: as after.
    const auto geoAfter = doc.find(col)->geometry;
    CHECK(doc.undo());
    CHECK(doc.find(col)->modifiers == stackBefore && doc.find(col)->geometry == geoBefore && doc.find(field)->geometry == fieldGeoBefore);
    CHECK(doc.redo());
    CHECK(doc.find(col)->geometry == geoAfter && doc.find(col)->modifiers == stAfter);
    std::printf("  drag a sphere field's centre (24 frames; the field's coarse preview and a %d-vertex column, Twist masked + Taper): "
                "frame mean %.2f ms, worst %.2f ms; release (fine, one undo step) %.2f ms\n",
                vertexCount(*geoBefore), total / frames, worst, releaseMs);
    // A move of the field object (Move) takes the field along and the column follows, in the same step.
    ON_Xform up = ON_Xform::TranslationTransformation(0, 0, 4);
    std::unique_ptr<ON_Geometry> moved(doc.find(field)->geometry->Duplicate());
    moved->Transform(up);
    doc.beginUndo("Move");
    CHECK(doc.replace(field, *moved, &up));
    doc.endUndo();
    const auto movedDef = dn::fieldOf(*doc.find(field)->geometry);
    CHECK(movedDef && near(movedDef->layers[0].frame.origin.z, 4 + 4));
    CHECK(doc.find(col)->modifiers->layers[0].maskField == movedDef);
    // Masks on several objects follow one field.
    const auto col2 = doc.add(*column(6));
    CHECK(addLayer(doc, col2, dn::ModKind::Bend, {{"Start", "0,0,0"}, {"End", "0,0,24"}, {"Degrees", "40"}, {"Mask", "#" + std::to_string(field)}}));
    CHECK(dn::maskedBy(doc, field).size() == 2);
    dn::FieldDef g2 = *movedDef;
    g2.layers[0].radius = 12;
    doc.beginUndo("EditField");
    CHECK(dn::setField(doc, field, g2));
    doc.endUndo();
    CHECK(doc.find(col)->modifiers->layers[0].maskField->layers[0].radius == 12 && doc.find(col2)->modifiers->layers[0].maskField->layers[0].radius == 12);
}

// The 62A bench's object (an 8 x 8 surface with six layers: Twist, Bend, Taper, Smooth, Shell, Mirror), its first layer
// masked by a sphere field whose centre is dragged: every frame works out all six layers coarse.
TEST(fields_62d_4b_bench_six_layers_masked)
{
    dn::Document doc;
    ON_NurbsSurface ns;
    ns.Create(3, false, 4, 4, 8, 8);
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 8; ++j) ns.SetCV(i, j, P(i * 2.0, j * 2.0, std::sin(i * 0.7) * std::cos(j * 0.6)));
    for (int k = 0; k < ns.KnotCount(0); ++k) ns.SetKnot(0, k, std::clamp(k - 2, 0, 5));
    for (int k = 0; k < ns.KnotCount(1); ++k) ns.SetKnot(1, k, std::clamp(k - 2, 0, 5));
    ON_Brep b;
    ON_Surface* srf = ns.DuplicateSurface();
    b.Create(srf);
    const auto id = doc.add(b);
    const auto field = dn::addField(doc, one(layer(dn::FieldKind::Sphere, {{"Center", "4,7,0"}, {"Radius", "8"}, {"Falloff", "6"}})));
    const std::string mask = "#" + std::to_string(field);
    CHECK(addLayer(doc, id, dn::ModKind::Twist, {{"Start", "7,7,0"}, {"End", "7,7,4"}, {"Degrees", "20"}, {"Infinite", "Yes"}, {"Mask", mask}}));
    CHECK(addLayer(doc, id, dn::ModKind::Bend, {{"Start", "0,7,0"}, {"End", "14,7,0"}, {"Degrees", "40"}, {"Direction", "0,0,1"}}));
    CHECK(addLayer(doc, id, dn::ModKind::Taper, {{"Start", "0,7,0"}, {"End", "14,7,0"}, {"Factor", "0.6"}}));
    CHECK(addLayer(doc, id, dn::ModKind::Smooth, {{"Factor", "0.3"}, {"Steps", "2"}}));
    CHECK(addLayer(doc, id, dn::ModKind::Shell, {{"Thickness", "0.4"}}));
    CHECK(addLayer(doc, id, dn::ModKind::Mirror, {{"Axis", "1"}, {"Origin", "0,-1,0"}, {"Keep", "Yes"}}));
    const auto* o = doc.find(id);
    CHECK(o->modifiers && o->modifiers->layers.size() == 6);
    for (const auto& c : o->modifiers->cache) CHECK(c.problem.empty());
    dn::FieldDef f = *dn::fieldOf(*doc.find(field)->geometry);
    std::vector<std::pair<dn::ObjectId, std::shared_ptr<const ON_Geometry>>> before;
    const auto fieldBefore = doc.find(field)->geometry;
    double worst = 0, total = 0;
    int frames = 0;
    std::shared_ptr<const ON_Geometry> last = doc.find(id)->geometry;
    bool moved = true;
    for (int i = 1; i <= 20; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        dn::moveFieldHandle(f, "f1", "center", P(4 + 0.3 * i, 7, 0));
        doc.swapGeometry(field, dn::fieldGeometry(f, 1500));
        CHECK(dn::showMaskedLive(doc, field, f, &before) == 1);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        worst = std::max(worst, ms), total += ms, ++frames;
        moved = moved && doc.find(id)->geometry != last;
        last = doc.find(id)->geometry;
    }
    CHECK(moved);
    for (const auto& [x, g] : before) doc.swapGeometry(x, g);
    doc.swapGeometry(field, fieldBefore);
    const auto t0 = std::chrono::steady_clock::now();
    doc.beginUndo("drag");
    CHECK(dn::setField(doc, field, f));
    doc.endUndo();
    const double fineMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    // The field's preview alone, coarse and fine.
    const auto p0 = std::chrono::steady_clock::now();
    const auto coarse = dn::fieldGeometry(f, 1500);
    const double coarseMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - p0).count();
    const auto p1 = std::chrono::steady_clock::now();
    const auto full = dn::fieldGeometry(f);
    const double fullMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - p1).count();
    std::printf("  bench 62A's six layers, the first (Twist) masked by a sphere field whose centre is dragged (20 frames): frame mean %.1f ms, "
                "worst %.1f ms; release (fine, one undo step) %.1f ms; the field's preview %.2f ms coarse (%d points) / %.2f ms fine (%d points)\n",
                total / frames, worst, fineMs, coarseMs, coarse->m_P.Count(), fullMs, full->m_P.Count());
}

// ---- 5. Field to Attribute and card 44C's distance measure ------------------------------------------------------------------------

TEST(fields_62d_5_field_to_attribute_matches_44c)
{
    using namespace dn::nodes;
    namespace at = dn::nodes::attr;
    dn::Document model;
    ON_3dPoint c[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 6), P(10, 0, 6), P(10, 10, 6), P(0, 10, 6)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(c));
    const auto target = model.add(*box);
    const double R = 8;
    const auto field = dn::addField(model, one(layer(dn::FieldKind::Object, {{"Target", "#" + std::to_string(target)}, {"Radius", num(R)}, {"Falloff", num(R)}}, &model)));
    BuildOptions opts;
    opts.objectRefs = [&](const std::vector<long long>& ids, std::string&) {
        std::vector<dn::ObjectId> found;
        for (long long x : ids) found.push_back(dn::ObjectId(x));
        return uuidsOf(model, found);
    };
    const std::string req = R"({"nodes": [
        {"name": "f", "kind": "model.pick", "refs": {"object_ids": [)" + std::to_string(field) + R"(]}},
        {"name": "t", "kind": "model.pick", "refs": {"object_ids": [)" + std::to_string(target) + R"(]}},
        {"name": "p", "kind": "mesh.plane", "set": {"Width": 40, "Height": 40, "Width Count": 12, "Height Count": 12}},
        {"name": "fa", "kind": "attr.from_field"},
        {"name": "d", "kind": "measure.distance", "set": {"Signed": true}},
        {"name": "code", "kind": "attr.code", "set": {"Code": "@twice = @field * 2"}},
        {"name": "dot", "kind": "mesh.plane", "set": {"Width": 1, "Height": 1, "Width Count": 1, "Height Count": 1}},
        {"name": "copy", "kind": "scatter.copy", "set": {"Scale": "field", "Mode": "separate"}}],
        "links": ["p.Mesh -> fa.Geometry", "f.Geometry -> fa.Field", "p.Mesh -> d.Geometry", "t.Geometry -> d.Target",
                  "fa.Geometry -> code.Geometry", "dot.Mesh -> copy.Geometry", "fa.Geometry -> copy.Points"]})";
    std::string why;
    const auto parsed = dn::json::parse(req, &why);
    CHECK(parsed.has_value());
    if (!parsed) return;
    Graph g;
    const BuildResult b = buildGraph(g, *parsed, opts);
    CHECK(b.ok);
    if (!b.ok) {
        std::printf("    %s\n", b.error.c_str());
        return;
    }
    g.modelChanged(model);
    Evaluator ev(g);
    EvalContext ctx;
    ctx.model = &model;
    ev.runAll(ctx);
    auto output = [&](const char* node, const char* port) -> const Data* {
        const NodeId n = findNamedNode(g, node);
        const NodeKind* k = g.kindOf(n);
        const NodeState* s = g.state(n);
        const int o = k ? k->outputIndex(port) : -1;
        if (s && !s->error.empty()) std::printf("    %s: %s\n", node, s->error.c_str());
        return s && o >= 0 && size_t(o) < s->outputs.size() ? &s->outputs[size_t(o)] : nullptr;
    };
    const Data* fv = output("fa", "Values");
    const Data* dv = output("d", "Values");
    CHECK(fv && dv && fv->size() == 169 && dv->size() == 169);
    if (!fv || !dv || fv->size() != dv->size()) return;
    // The same points, the same distance: the field's value is t = 1 - d / R (clamped), eased (Smooth, the default for an
    // Object field: 3t² - 2t³), d as 44C measures it.
    double worst = 0;
    int mid = 0;
    for (size_t i = 0; i < fv->size(); ++i) {
        const double v = *(*fv)[i].asNumber(), d = *(*dv)[i].asNumber();
        const double t = std::clamp(1 - d / R, 0.0, 1.0);
        const double want = t * t * (3 - 2 * t);
        worst = std::max(worst, std::abs(v - want));
        mid += v > 0.05 && v < 0.95;
    }
    CHECK(worst < 1e-12);
    CHECK(mid > 20);
    std::printf("  Field to Attribute vs 44C Distance Field on 169 points: largest difference %.3g (%d points between 0 and 1)\n", worst, mid);
    // The attribute is on the geometry: Element Code reads it, Copy to Points scales each copy by it.
    const Data* cg = output("code", "Geometry");
    const at::Column* twice = cg && !cg->empty() ? at::attributesOf(*(*cg)[0].asGeometry())->find("twice") : nullptr;
    CHECK(twice && twice->num.size() == 169 && near(twice->num[0], 2 * *(*fv)[0].asNumber()));
    const Data* copies = output("copy", "Geometry");
    CHECK(copies && !copies->empty());
    if (copies) {
        // Copies of value 0 are not made (scaled to nothing); each made one is the dot scaled by its point's value.
        int checked = 0;
        bool sized = true;
        for (const Value& v : *copies) {
            const auto* gp = v.asGeometry();
            if (!gp || !*gp) continue;
            const ON_BoundingBox bb = (*gp)->BoundingBox();
            const double size = bb.m_max.x - bb.m_min.x;
            const ON_3dPoint m = bb.Center();
            sized = sized && near(size, dn::fieldValue(*dn::fieldOf(*model.find(field)->geometry), m), 1e-6);
            ++checked;
        }
        CHECK(checked > 20 && sized);
    }
}

// ---- 6. save and reload ----------------------------------------------------------------------------------------------------------

TEST(fields_62d_6_file_round_trip)
{
    dn::initOpenNurbs();
    dn::Document doc;
    dn::FieldDef f = one(layer(dn::FieldKind::Linear, {{"Start", "-10,0,0"}, {"End", "10,0,0"}, {"Remap", "0,0;1,0.8"}}));
    dn::FieldLayer s = layer(dn::FieldKind::Sphere, {{"Center", "0,0,12"}, {"Radius", "9"}, {"Falloff", "4"}, {"Blend", "Multiply"}, {"Strength", "0.9"}});
    s.id = "f2";
    f.layers.push_back(s);
    dn::FieldLayer im = layer(dn::FieldKind::Image, {{"Origin", "-5,-5,0"}, {"Width", "10"}, {"Height", "10"}, {"Blend", "Max"}, {"ClampMax", "0.7"}});
    im.id = "f3";
    auto img = std::make_shared<dn::GrayImage>();
    img->width = 3, img->height = 2;
    img->values = {0.f, 0.2f, 0.4f, 0.6f, 0.8f, 1.f};
    im.image = img;
    im.imageName = "ramp.png";
    im.enabled = false;
    f.layers.push_back(im);
    f.nextId = 4;
    const auto field = dn::addField(doc, f, "my field");
    const auto col = doc.add(*column(8));
    CHECK(addLayer(doc, col, dn::ModKind::Twist, {{"Start", "0,0,0"}, {"End", "0,0,24"}, {"Degrees", "120"}, {"Mask", "#" + std::to_string(field)}}));
    CHECK(addLayer(doc, col, dn::ModKind::Taper, {{"Start", "0,0,0"}, {"End", "0,0,24"}, {"Factor", "0.5"}}));
    const auto plain = doc.add(*column(2));
    const std::string path = tmpFile("dn_62d_roundtrip.3dm");
    CHECK(dn::write3dm(doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const dn::Object *bf = back.findUuid(doc.find(field)->uuid), *bc = back.findUuid(doc.find(col)->uuid), *bp = back.findUuid(doc.find(plain)->uuid);
    CHECK(bf && bc && bp);
    if (!bf || !bc || !bp) return;
    const auto rf = dn::fieldOf(*bf->geometry);
    CHECK(rf && rf->layers.size() == 3 && rf->nextId == 4 && bf->name == "my field");
    if (!rf) {
        std::printf("    the field object came back without its field (%s)\n", bf->geometry->ClassId()->ClassName());
        return;
    }
    if (rf && rf->layers.size() == 3) {
        CHECK(rf->layers[0].remap.size() == 2 && near(rf->layers[0].remap[1].y, 0.8));
        CHECK(rf->layers[1].blend == dn::FieldBlend::Multiply && near(rf->layers[1].strength, 0.9) && near(rf->layers[1].falloff, 4));
        CHECK(!rf->layers[2].enabled && rf->layers[2].image && rf->layers[2].image->width == 3 && rf->layers[2].imageName == "ramp.png" &&
              near(rf->layers[2].clampMax, 0.7));
        CHECK(near(rf->layers[2].image->values[3], 0.6, 1.0 / 255));
        bool same = true;
        for (int i = 0; i < 60; ++i) {
            const ON_3dPoint p(std::sin(i) * 12, std::cos(i * 0.3) * 6, i * 0.3);
            same = same && near(dn::fieldValue(*rf, p), dn::fieldValue(f, p), 1e-12);
        }
        CHECK(same);
    }
    // The mask: the field's uuid and its last shape, and the result worked out again from the read stack is the same.
    CHECK(bc->modifiers && bc->modifiers->layers.size() == 2 && bc->modifiers->layers[0].maskField && bc->modifiers->layers[0].mask == bf->uuid);
    CHECK(!bc->modifiers->layers[1].maskField);
    CHECK(!bp->modifiers);
    if (bc->modifiers) {
        const auto r = dn::evaluateStack(*dn::editedCopy(*bc->modifiers, 0), back.absoluteTolerance(), true);
        CHECK(r.geometry && meshDiff(*r.geometry, *doc.find(col)->geometry) < 1e-5);
        // And it still follows the field read back.
        CHECK(dn::maskedBy(back, bf->id) == std::vector<dn::ObjectId>{bc->id});
        dn::FieldDef g2 = *rf;
        g2.layers[1].radius = 4;
        back.beginUndo("EditField");
        CHECK(dn::setField(back, bf->id, g2));
        back.endUndo();
        CHECK(back.findUuid(doc.find(col)->uuid)->modifiers->layers[0].maskField->layers[1].radius == 4);
    }
    std::filesystem::remove(path);
    // A file without fields (Rhino's) opens as before.
    if (!std::filesystem::exists(std::string(DNURBS_SOURCE_DIR) + "/examples/rhino_made_objects.3dm")) {
        std::printf("  (skipped: examples/rhino_made_objects.3dm is not in the public source)\n");
        return;
    }
    dn::Document rhino;
    CHECK(dn::read3dm(rhino, std::string(DNURBS_SOURCE_DIR) + "/examples/rhino_made_objects.3dm"));
    bool none = !rhino.objects().empty();
    for (const auto& x : rhino.objects()) none = none && x.geometry && !dn::isField(*x.geometry);
    CHECK(none);
}

// ---- 7. the commands, undo and redo ------------------------------------------------------------------------------------------------

TEST(fields_62d_7_commands_undo_redo)
{
    Session s;
    s.doc.add(*column());
    const auto col = s.last();
    s.doc.setSelection({col});
    s.line("AddField Type=Sphere Center=0,0,20 Radius=7 Falloff=3");
    const auto field = s.last();
    CHECK(field != col && s.doc.find(field)->geometry && dn::isField(*s.doc.find(field)->geometry));
    CHECK(s.said.find("Field object " + std::to_string(field) + " added") != std::string::npos);
    if (s.said.find("added") == std::string::npos) std::printf("    said: %s\n", s.said.c_str());
    const size_t afterAdd = s.doc.undoCount();
    // Defaults round the selection: a linear ramp along the column's longest side (its height).
    s.doc.setSelection({col});
    s.line("AddField Linear");
    const auto ramp = s.last();
    const auto rd = dn::fieldOf(*s.doc.find(ramp)->geometry);
    CHECK(rd && rd->layers.size() == 1 && rd->layers[0].kind == dn::FieldKind::Linear && near(rd->layers[0].start.z, 0) && near(rd->layers[0].end.z, 24));
    // EditModifiers masks a layer with it.
    s.doc.setSelection({col});
    s.line("AddModifier Type=Twist Degrees=180");
    s.doc.setSelection({col});
    s.line("EditModifiers Layer=m1 Mask=#" + std::to_string(field));
    CHECK(s.doc.find(col)->modifiers && s.doc.find(col)->modifiers->layers[0].maskField);
    s.doc.setSelection({col});
    s.type({"EditModifiers", "List"});
    s.run.input(dn::Input::escape());
    CHECK(s.said.find("Mask=field object " + std::to_string(field)) != std::string::npos);
    const auto colGeo = s.doc.find(col)->geometry;
    // EditField: a value, a layer added on top (Multiply by default), the list, a layer removed: each one undo step.
    s.doc.setSelection({field});
    const size_t u0 = s.doc.undoCount();
    s.line("EditField Layer=f1 Radius=12");
    CHECK(s.doc.undoCount() == u0 + 1 && dn::fieldOf(*s.doc.find(field)->geometry)->layers[0].radius == 12);
    CHECK(s.doc.find(col)->geometry != colGeo && s.said.find("1 object it masks followed") != std::string::npos);
    s.doc.setSelection({field});
    s.line("EditField Add=Linear Start=0,0,0 End=0,0,24");
    auto fd = dn::fieldOf(*s.doc.find(field)->geometry);
    CHECK(fd->layers.size() == 2 && fd->layers[1].id == "f2" && fd->layers[1].blend == dn::FieldBlend::Multiply);
    s.doc.setSelection({field});
    s.line("EditField List");
    CHECK(s.said.find("f2 Linear Multiply") != std::string::npos);
    s.doc.setSelection({field});
    s.line("EditField Layer=f2 Blend=Add Strength=0.5");
    fd = dn::fieldOf(*s.doc.find(field)->geometry);
    CHECK(fd->layers[1].blend == dn::FieldBlend::Add && near(fd->layers[1].strength, 0.5));
    s.doc.setSelection({field});
    s.line("EditField Layer=f2 Remove");
    CHECK(dn::fieldOf(*s.doc.find(field)->geometry)->layers.size() == 1);
    s.doc.setSelection({field});
    s.line("EditField Layer=f1 Wobble=2");
    CHECK(s.said.find("has no value \"Wobble\"") != std::string::npos);
    s.run.input(dn::Input::escape());
    // Undo back to before the radius change: the field and the column as they were; redo all.
    const auto geoNow = s.doc.find(col)->geometry;
    while (s.doc.undoCount() > u0) CHECK(s.doc.undo());
    CHECK(dn::fieldOf(*s.doc.find(field)->geometry)->layers[0].radius == 7 && s.doc.find(col)->geometry == colGeo);
    while (s.doc.canRedo()) CHECK(s.doc.redo());
    CHECK(s.doc.find(col)->geometry == geoNow);
    // Undo the field's adding (and all after it): the mask's object is gone but the layer keeps the field's last shape.
    while (s.doc.undoCount() >= afterAdd) CHECK(s.doc.undo());
    CHECK(!s.doc.find(field));
}

// ---- 8. get_object, kinds, a field on its own ------------------------------------------------------------------------------------

TEST(fields_62d_8_info_preview_handles)
{
    dn::Document doc;
    dn::FieldDef f = one(layer(dn::FieldKind::Sphere, {{"Center", "0,0,0"}, {"Radius", "5"}, {"Falloff", "5"}}));
    const auto id = dn::addField(doc, f);
    dn::Info d = dn::Info::mapOf();
    dn::addDesignDetails(doc, *doc.find(id), d);
    const std::string j = d.json();
    CHECK(j.find("\"field\":{\"layers\":[{\"id\":\"f1\"") != std::string::npos && j.find("\"kind\":\"Sphere\"") != std::string::npos);
    CHECK(j.find("\"handles\"") != std::string::npos);
    // The preview: points coloured by value, none under 0.02, red at the middle.
    const auto* pc = ON_PointCloud::Cast(doc.find(id)->geometry.get());
    CHECK(pc && pc->m_P.Count() > 500 && pc->HasPointColors());
    bool ok = true;
    for (int i = 0; pc && i < pc->m_P.Count(); ++i) ok = ok && dn::fieldValue(f, pc->m_P[i]) >= 0.02;
    CHECK(ok);
    CHECK(dn::fieldColour(1) == ON_Color(220, 40, 30) && dn::fieldColour(0) == ON_Color(40, 70, 200));
    // Every kind has handles that move it.
    const dn::FieldKind kinds[] = {dn::FieldKind::Sphere, dn::FieldKind::Box, dn::FieldKind::Linear, dn::FieldKind::Radial, dn::FieldKind::Noise, dn::FieldKind::Image};
    for (dn::FieldKind k : kinds) {
        dn::FieldDef g = one(dn::defaultFieldLayer(k, ON_BoundingBox(P(0, 0, 0), P(10, 10, 10))));
        g.layers[0].id = "f1";
        const auto hs = dn::fieldHandles(g);
        CHECK(hs.size() >= 2);
        for (const auto& h : hs) {
            dn::FieldDef moved = g;
            CHECK(dn::moveFieldHandle(moved, h.layer, h.name, h.at + ON_3dVector(1.5, 1, 0.5)));
            CHECK(!(moved == g));
        }
    }
    // A sphere's radius handle sets the radius; the falloff keeps its share.
    dn::FieldDef g = f;
    CHECK(dn::moveFieldHandle(g, "f1", "radius", P(0, 8, 0)) && near(g.layers[0].radius, 8) && near(g.layers[0].falloff, 8));
    CHECK(!dn::moveFieldHandle(g, "f9", "radius", P(0, 8, 0)) && !dn::moveFieldHandle(g, "f1", "corner", P(0, 8, 0)));
    // The kinds, with the sentences that ask for them.
    const std::string kj = dn::fieldKindsInfo().json();
    CHECK(kj.find("gets bigger from left to right") != std::string::npos && kj.find("open near the entrance") != std::string::npos);
}
