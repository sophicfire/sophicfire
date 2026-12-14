// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SDF nodes (docs/commands/sdf.md, 节点; batch 23): primitives, operations and modifiers that pass an SDF tree along,
// ending in SDF To Mesh. An SDF travels as a geometry value: a mesh with no faces carrying the tree (sdfCarrier), so it
// costs nothing until SDF To Mesh meshes it. A real SDF object picked from the model goes in the same way (its place
// in the model comes along). Registered with addKindSource, so no shared file lists them.
#include <cmath>
#include <memory>

#include "core/Sdf.h"
#include "core/SdfExact.h"
#include "core/SdfRegion.h"
#include "core/Fields.h"
#include "core/Tr.h"
#include "core/nodes/KindsCommon.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

// A curve's length, from points along it (enough to pick how many points an outline gets).
inline double sampledLength(const ON_Curve& c)
{
    double len = 0;
    ON_3dPoint prev = c.PointAtStart();
    for (int i = 1; i <= 256; ++i) {
        const ON_3dPoint p = c.PointAt(c.Domain().ParameterAt(i / 256.0));
        len += p.DistanceTo(prev);
        prev = p;
    }
    return len;
}

// The SDF a value carries, put into its own place (the tree's space is the model's).
std::optional<SdfNode> sdfValue(const Data& d)
{
    const ON_Geometry* g = geometryOf(d);
    if (!g) return std::nullopt;
    auto o = sdfOf(*g);
    if (!o) return std::nullopt;
    SdfNode root = o->tree.root;
    root.xform = o->toWorld * root.xform;
    root.op = SdfOp::Union, root.blend = 0;
    return root;
}

Value carry(SdfNode root)
{
    SdfTree t;
    if (root.isGroup() && root.xform.IsIdentity() && root.mods.empty()) t.root = std::move(root);
    else t.root.children.push_back(std::move(root));
    t.root.name = "SDF";
    return Value::geometry(std::make_shared<const ON_Mesh>(sdfCarrier(t)));
}

bool sdfIn(RunArgs& a, size_t i, SdfNode& out, std::string& error)
{
    auto s = sdfValue(a.in[i]);
    if (!s) {
        error = tr("SDF takes an SDF (from an SDF node, or an SDF object from the model).");
        return false;
    }
    out = std::move(*s);
    return true;
}

ON_Xform frameXform(const ON_Plane& p)
{
    ON_Xform x;
    x.ChangeBasis(p, ON_xy_plane);
    return x;
}

bool positive(double v, std::string& error)
{
    if (!(v > 0) || !std::isfinite(v)) {
        error = tr("Sizes must be more than zero.");
        return false;
    }
    return true;
}

NodeKind primitive(const char* key, const char* name, SdfShape shape, std::vector<Port> sizes,
                   std::function<bool(const RunArgs&, SdfNode&, std::string&)> set)
{
    NodeKind k = kind(key, name, "SDF");
    k.inputs = {in("Plane", Type::Plane, plane(ON_Plane::World_xy))};
    for (Port& p : sizes) k.inputs.push_back(std::move(p));
    k.outputs = {out("SDF", Type::Geometry)};
    k.run = [shape, set](RunArgs& a, std::string& error) {
        SdfNode n = sdfDefaultPart(shape, 1);
        n.name = sdfShapeName(shape);
        if (!set(a, n, error)) return false;
        n.xform = frameXform(planeOf(a.in[0]));
        a.out[0].push_back(carry(std::move(n)));
        return true;
    };
    return k;
}

NodeKind combineKind(const char* key, const char* name, std::optional<SdfOp> fixed)
{
    NodeKind k = kind(key, name, "SDF");
    k.inputs = {in("A", Type::Geometry), in("B", Type::Geometry), in("Blend", Type::Number, num(0))};
    if (!fixed) {
        k.inputs.push_back(in("Op", Type::Text, text("Union")));
        k.inputs.push_back(in("Depth", Type::Number, num(0.5)));
    }
    k.outputs = {out("SDF", Type::Geometry)};
    k.run = [fixed](RunArgs& a, std::string& error) {
        SdfNode A, B;
        if (!sdfIn(a, 0, A, error) || !sdfIn(a, 1, B, error)) return false;
        const double blend = number(a.in[2]);
        if (blend < 0) return error = tr("Blend cannot be less than zero."), false;
        SdfOp op = fixed ? *fixed : SdfOp::Union;
        if (!fixed) {
            const auto o = sdfOpNamed(words(a.in[3]));
            if (!o) return error = tr("Op takes Union, Subtract, Intersect, Push, Emboss or Deboss."), false;
            op = *o;
            B.depth = number(a.in[4]);
        }
        B.op = op;
        B.blend = blend;
        SdfNode g;
        g.shape = SdfShape::Group;
        g.name = "SDF";
        g.children = {std::move(A), std::move(B)};
        a.out[0].push_back(carry(std::move(g)));
        return true;
    };
    return k;
}

NodeKind modifierKind(const char* key, const char* name, SdfModKind kindOf, std::vector<Port> params,
                      std::function<bool(const RunArgs&, SdfModifier&, std::string&)> set)
{
    NodeKind k = kind(key, name, "SDF");
    k.inputs = {in("SDF", Type::Geometry)};
    for (Port& p : params) k.inputs.push_back(std::move(p));
    k.outputs = {out("SDF", Type::Geometry)};
    k.run = [kindOf, set](RunArgs& a, std::string& error) {
        SdfNode s;
        if (!sdfIn(a, 0, s, error)) return false;
        SdfModifier m;
        m.kind = kindOf;
        if (!set(a, m, error)) return false;
        // In the model's axes: the modifier on a group round the SDF.
        SdfNode g;
        g.shape = SdfShape::Group;
        g.name = sdfModName(kindOf);
        g.children.push_back(std::move(s));
        g.mods.push_back(m);
        SdfNode outer;
        outer.shape = SdfShape::Group;
        outer.children.push_back(std::move(g));
        a.out[0].push_back(carry(std::move(outer)));
        return true;
    };
    return k;
}

int axisOf(const Data& d) { return int(std::clamp<long long>(integerOf(d), 0, 2)); }

}  // namespace

static std::vector<NodeKind> sdfKinds()
{
    std::vector<NodeKind> ks;
    ks.push_back(primitive("sdf.sphere", QT_TRANSLATE_NOOP("DNURBS", "SDF Sphere"), SdfShape::Sphere,
                           {in("Radius", Type::Number, num(5))}, [](const RunArgs& a, SdfNode& n, std::string& e) {
                               n.size = ON_3dVector(number(a.in[1]), 0, 0);
                               return positive(n.size.x, e);
                           }));
    ks.push_back(primitive("sdf.box", QT_TRANSLATE_NOOP("DNURBS", "SDF Box"), SdfShape::Box,
                           {in("X", Type::Number, num(10)), in("Y", Type::Number, num(10)), in("Z", Type::Number, num(10)),
                            in("Rounding", Type::Number, num(0))},
                           [](const RunArgs& a, SdfNode& n, std::string& e) {
                               n.size = ON_3dVector(number(a.in[1]), number(a.in[2]), number(a.in[3]));
                               n.rounding = std::max(0.0, number(a.in[4]));
                               return positive(n.size.x, e) && positive(n.size.y, e) && positive(n.size.z, e);
                           }));
    ks.push_back(primitive("sdf.cylinder", QT_TRANSLATE_NOOP("DNURBS", "SDF Cylinder"), SdfShape::Cylinder,
                           {in("Radius", Type::Number, num(5)), in("Height", Type::Number, num(10)), in("Rounding", Type::Number, num(0))},
                           [](const RunArgs& a, SdfNode& n, std::string& e) {
                               n.size = ON_3dVector(number(a.in[1]), 0, number(a.in[2]));
                               n.rounding = std::max(0.0, number(a.in[3]));
                               return positive(n.size.x, e) && positive(n.size.z, e);
                           }));
    ks.push_back(primitive("sdf.capsule", QT_TRANSLATE_NOOP("DNURBS", "SDF Capsule"), SdfShape::Capsule,
                           {in("Radius", Type::Number, num(2)), in("Length", Type::Number, num(10))},
                           [](const RunArgs& a, SdfNode& n, std::string& e) {
                               n.size = ON_3dVector(number(a.in[1]), 0, number(a.in[2]));
                               return positive(n.size.x, e) && positive(n.size.z, e);
                           }));
    ks.push_back(primitive("sdf.cone", QT_TRANSLATE_NOOP("DNURBS", "SDF Cone"), SdfShape::Cone,
                           {in("Bottom", Type::Number, num(5)), in("Top", Type::Number, num(0)), in("Height", Type::Number, num(10))},
                           [](const RunArgs& a, SdfNode& n, std::string& e) {
                               n.size = ON_3dVector(number(a.in[1]), std::max(0.0, number(a.in[2])), number(a.in[3]));
                               return positive(n.size.x, e) && positive(n.size.z, e);
                           }));
    ks.push_back(primitive("sdf.torus", QT_TRANSLATE_NOOP("DNURBS", "SDF Torus"), SdfShape::Torus,
                           {in("Major", Type::Number, num(5)), in("Minor", Type::Number, num(1.5))},
                           [](const RunArgs& a, SdfNode& n, std::string& e) {
                               n.size = ON_3dVector(number(a.in[1]), number(a.in[2]), 0);
                               return positive(n.size.x, e) && positive(n.size.y, e);
                           }));
    ks.push_back(primitive("sdf.plane", QT_TRANSLATE_NOOP("DNURBS", "SDF Plane"), SdfShape::Plane, {},
                           [](const RunArgs&, SdfNode&, std::string&) { return true; }));
    {
        NodeKind k = kind("sdf.extrude", QT_TRANSLATE_NOOP("DNURBS", "SDF Extrude"), "SDF");
        k.inputs = {whole("Curves", Type::Geometry), in("Height", Type::Number, num(10))};
        k.outputs = {out("SDF", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const double h = number(a.in[1]);
            if (!positive(h, error)) return false;
            std::optional<ON_Plane> plane;
            SdfNode n = sdfDefaultPart(SdfShape::Extrude, 1);
            n.name = "Extrude";
            n.size = ON_3dVector(1, 1, h);
            const double tol = tolerance(a.ctx);
            for (const Value& v : a.in[0]) {
                const auto* c = ON_Curve::Cast(geometryOf(v));
                if (!c || !c->IsClosed()) continue;
                ON_Plane pl;
                if (!c->IsPlanar(&pl, tol)) continue;
                if (!plane) plane = pl.Normal() * ON_3dVector::ZAxis < 0 ? ON_Plane(pl.origin, -pl.Normal()) : pl;
                std::vector<ON_2dPoint> loop;
                const int count = std::clamp(int(sampledLength(*c) / std::max(tol * 50, 1e-9)), 32, 2048);
                for (int i = 0; i < count; ++i) {
                    double u = 0, w = 0;
                    plane->ClosestPointTo(c->PointAt(c->Domain().ParameterAt(double(i) / count)), &u, &w);
                    loop.emplace_back(u, w);
                }
                n.loops.push_back(std::move(loop));
            }
            if (!plane) return error = tr("Extrude takes closed planar curves."), false;
            n.xform = frameXform(*plane);
            a.out[0].push_back(carry(std::move(n)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        NodeKind k = kind("sdf.revolve", QT_TRANSLATE_NOOP("DNURBS", "SDF Revolve"), "SDF");
        k.inputs = {in("Profile", Type::Geometry), in("Axis", Type::Plane, plane(ON_Plane::World_xy))};
        k.outputs = {out("SDF", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            const auto* c = ON_Curve::Cast(geometryOf(a.in[0]));
            if (!c || !c->IsClosed()) return error = tr("Revolve takes a closed profile curve."), false;
            const ON_Plane ax = planeOf(a.in[1]);  // turned round its z axis
            SdfNode n = sdfDefaultPart(SdfShape::Revolve, 1);
            n.name = "Revolve";
            std::vector<ON_2dPoint> loop;
            const int count = std::clamp(int(sampledLength(*c) / std::max(tolerance(a.ctx) * 50, 1e-9)), 32, 2048);
            for (int i = 0; i < count; ++i) {
                const ON_3dVector d = c->PointAt(c->Domain().ParameterAt(double(i) / count)) - ax.origin;
                const double along = d * ax.zaxis;
                loop.emplace_back((d - along * ax.zaxis).Length(), along);
            }
            n.loops.push_back(std::move(loop));
            n.xform = frameXform(ax);
            a.out[0].push_back(carry(std::move(n)));
            return true;
        };
        ks.push_back(std::move(k));
    }
    ks.push_back(combineKind("sdf.union", QT_TRANSLATE_NOOP("DNURBS", "SDF Union"), SdfOp::Union));
    ks.push_back(combineKind("sdf.subtract", QT_TRANSLATE_NOOP("DNURBS", "SDF Subtract"), SdfOp::Subtract));
    ks.push_back(combineKind("sdf.intersect", QT_TRANSLATE_NOOP("DNURBS", "SDF Intersect"), SdfOp::Intersect));
    ks.push_back(combineKind("sdf.combine", QT_TRANSLATE_NOOP("DNURBS", "SDF Combine"), std::nullopt));
    ks.push_back(modifierKind("sdf.round", QT_TRANSLATE_NOOP("DNURBS", "SDF Round"), SdfModKind::Round,
                              {in("Radius", Type::Number, num(0.5))}, [](const RunArgs& a, SdfModifier& m, std::string&) {
                                  m.a = number(a.in[1]);
                                  return true;
                              }));
    ks.push_back(modifierKind("sdf.shell", QT_TRANSLATE_NOOP("DNURBS", "SDF Shell"), SdfModKind::Shell,
                              {in("Thickness", Type::Number, num(0.5))}, [](const RunArgs& a, SdfModifier& m, std::string& e) {
                                  m.a = number(a.in[1]);
                                  return positive(m.a, e);
                              }));
    ks.push_back(modifierKind("sdf.twist", QT_TRANSLATE_NOOP("DNURBS", "SDF Twist"), SdfModKind::Twist,
                              {in("Degrees", Type::Number, num(10))}, [](const RunArgs& a, SdfModifier& m, std::string&) {
                                  m.a = number(a.in[1]);
                                  return true;
                              }));
    ks.push_back(modifierKind("sdf.bend", QT_TRANSLATE_NOOP("DNURBS", "SDF Bend"), SdfModKind::Bend,
                              {in("Degrees", Type::Number, num(5))}, [](const RunArgs& a, SdfModifier& m, std::string&) {
                                  m.a = number(a.in[1]);
                                  return true;
                              }));
    ks.push_back(modifierKind("sdf.taper", QT_TRANSLATE_NOOP("DNURBS", "SDF Taper"), SdfModKind::Taper,
                              {in("Factor", Type::Number, num(-0.05))}, [](const RunArgs& a, SdfModifier& m, std::string&) {
                                  m.a = number(a.in[1]);
                                  return true;
                              }));
    ks.push_back(modifierKind("sdf.repeat", QT_TRANSLATE_NOOP("DNURBS", "SDF Repeat"), SdfModKind::Repeat,
                              {in("Spacing", Type::Number, num(15)), in("Count", Type::Integer, integer(3)), in("Axis", Type::Integer, integer(0))},
                              [](const RunArgs& a, SdfModifier& m, std::string& e) {
                                  m.a = number(a.in[1]);
                                  m.count = int(std::clamp<long long>(integerOf(a.in[2]), 1, 1000));
                                  m.axis = axisOf(a.in[3]);
                                  return std::abs(m.a) > 0 || (e = tr("Spacing cannot be zero."), false);
                              }));
    ks.push_back(modifierKind("sdf.radial", QT_TRANSLATE_NOOP("DNURBS", "SDF Radial Repeat"), SdfModKind::RadialRepeat,
                              {in("Count", Type::Integer, integer(6))}, [](const RunArgs& a, SdfModifier& m, std::string&) {
                                  m.count = int(std::clamp<long long>(integerOf(a.in[1]), 1, 1000));
                                  return true;
                              }));
    ks.push_back(modifierKind("sdf.mirror", QT_TRANSLATE_NOOP("DNURBS", "SDF Mirror"), SdfModKind::Mirror,
                              {in("Axis", Type::Integer, integer(0))}, [](const RunArgs& a, SdfModifier& m, std::string&) {
                                  m.axis = axisOf(a.in[1]);
                                  return true;
                              }));
    ks.push_back(modifierKind("sdf.noise", QT_TRANSLATE_NOOP("DNURBS", "SDF Noise"), SdfModKind::Noise,
                              {in("Amount", Type::Number, num(0.3)), in("Size", Type::Number, num(3))},
                              [](const RunArgs& a, SdfModifier& m, std::string& e) {
                                  m.a = number(a.in[1]);
                                  m.b = number(a.in[2]);
                                  return positive(m.b, e);
                              }));
    {
        NodeKind k = kind("sdf.mesh", QT_TRANSLATE_NOOP("DNURBS", "SDF To Mesh"), "SDF");
        k.inputs = {in("SDF", Type::Geometry), in("Resolution", Type::Integer, integer(64)), in("Keep SDF", Type::Boolean, boolean(true)),
                    in("Keep Exact", Type::Boolean, boolean(true))};
        k.outputs = {out("Mesh", Type::Geometry)};
        k.run = [](RunArgs& a, std::string& error) {
            SdfNode s;
            if (!sdfIn(a, 0, s, error)) return false;
            SdfTree t;
            t.root.children.push_back(std::move(s));
            t.resolution = int(std::clamp<long long>(integerOf(a.in[1]), 8, 512));
            ON_Mesh m;
            if (yes(a.in[2])) {
                m = sdfObjectMesh(t, ON_Xform::IdentityTransformation);  // baked: an SDF object, editable with SDFEdit
            } else if (a.in.size() < 4 || yes(a.in[3])) {
                // Card 54A: each part's own surface where nothing blends, the field only in the bands.
                SdfExactSettings es;
                es.resolution = t.resolution;
                SdfExactResult r = sdfExactMesh(t, es);
                if (r.ok()) {
                    m = std::move(r.mesh);
                } else {
                    SdfMeshSettings ms;
                    ms.resolution = t.resolution;
                    m = sdfMesh(t, ms);
                }
            } else {
                SdfMeshSettings ms;
                ms.resolution = t.resolution;
                m = sdfMesh(t, ms);
            }
            if (m.FaceCount() == 0) return error = tr("The SDF has no surface."), false;
            a.out[0].push_back(Value::geometry(std::make_shared<const ON_Mesh>(std::move(m))));
            return true;
        };
        ks.push_back(std::move(k));
    }
    {
        // Card 54B: an SDF worked into an ordinary object only where a field says (core/SdfRegion.h).
        NodeKind k = kind("sdf.region", QT_TRANSLATE_NOOP("DNURBS", "SDF Region"), "SDF");
        k.inputs = {in("Geometry", Type::Geometry), in("SDF", Type::Geometry), maybe(in("Field", Type::Geometry)),
                    in("Op", Type::Text, text("Union")), in("Blend", Type::Number, num(0)), in("Mode", Type::Text, text("Auto")),
                    in("Max Depth", Type::Number, num(0)), in("Resolution", Type::Integer, integer(64))};
        k.outputs = {out("Geometry", Type::Geometry), out("Mode", Type::Text)};
        k.run = [](RunArgs& a, std::string& error) {
            const ON_Geometry* base = geometryOf(a.in[0]);
            if (!base || isSdf(*base)) return error = tr("Geometry takes a surface, polysurface, SubD or mesh (not an SDF)."), false;
            const ON_Geometry* sg = geometryOf(a.in[1]);
            const auto part = sg ? sdfOf(*sg) : std::nullopt;
            if (!part) return error = tr("SDF takes an SDF (from an SDF node, or an SDF object from the model)."), false;
            std::shared_ptr<const FieldDef> field;
            if (const ON_Geometry* f = geometryOf(a.in[2])) field = fieldOf(*f);
            SdfRegionSettings rs;
            const auto op = sdfOpNamed(words(a.in[3]));
            if (!op || (*op != SdfOp::Union && *op != SdfOp::Subtract && *op != SdfOp::Intersect))
                return error = tr("Op takes Union, Subtract or Intersect."), false;
            rs.op = *op;
            rs.blend = std::max(0.0, number(a.in[4]));
            rs.mode = words(a.in[5]);
            rs.maxDepth = std::max(0.0, number(a.in[6]));
            rs.resolution = int(std::clamp<long long>(integerOf(a.in[7]), 8, 512));
            rs.tolerance = tolerance(a.ctx);
            SdfRegionResult r = sdfRegionApply(*base, *part, field.get(), rs);
            if (!r.geometry) return error = r.why, false;
            a.out[0].push_back(Value::geometry(std::shared_ptr<const ON_Geometry>(std::move(r.geometry))));
            a.out[1].push_back(Value::text(r.mode));
            return true;
        };
        ks.push_back(std::move(k));
    }
    return ks;
}

namespace {
// The words of the SDF nodes' category and ports, for the editor to translate (tools/i18n finds them here).
[[maybe_unused]] const char* const kSdfWords[] = {
    QT_TRANSLATE_NOOP("DNURBS", "SDF"),      QT_TRANSLATE_NOOP("DNURBS", "Radius"),   QT_TRANSLATE_NOOP("DNURBS", "Rounding"),
    QT_TRANSLATE_NOOP("DNURBS", "Length"),   QT_TRANSLATE_NOOP("DNURBS", "Bottom"),   QT_TRANSLATE_NOOP("DNURBS", "Top"),
    QT_TRANSLATE_NOOP("DNURBS", "Major"),    QT_TRANSLATE_NOOP("DNURBS", "Minor"),    QT_TRANSLATE_NOOP("DNURBS", "Profile"),
    QT_TRANSLATE_NOOP("DNURBS", "Axis"),     QT_TRANSLATE_NOOP("DNURBS", "Blend"),    QT_TRANSLATE_NOOP("DNURBS", "Op"),
    QT_TRANSLATE_NOOP("DNURBS", "Depth"),    QT_TRANSLATE_NOOP("DNURBS", "Thickness"), QT_TRANSLATE_NOOP("DNURBS", "Degrees"),
    QT_TRANSLATE_NOOP("DNURBS", "Factor"),   QT_TRANSLATE_NOOP("DNURBS", "Spacing"),  QT_TRANSLATE_NOOP("DNURBS", "Amount"),
    QT_TRANSLATE_NOOP("DNURBS", "Resolution"), QT_TRANSLATE_NOOP("DNURBS", "Keep SDF"), QT_TRANSLATE_NOOP("DNURBS", "Curves"),
    QT_TRANSLATE_NOOP("DNURBS", "Keep Exact"), QT_TRANSLATE_NOOP("DNURBS", "Max Depth"), QT_TRANSLATE_NOOP("DNURBS", "Mode"),
};
// Card N-G3 (docs/commands/node_editor_gh.md): what each SDF node does, for nodes_kinds and describe_node (they had none).
[[maybe_unused]] const bool kSdfKindsAdded = addKindSource([] {
    addKindDescription("sdf.sphere", QT_TRANSLATE_NOOP("DNURBS", "A sphere as an SDF, centred on a plane's origin"));
    addKindDescription("sdf.box", QT_TRANSLATE_NOOP("DNURBS", "A box as an SDF, centred on a plane's origin, its edges rounded by Rounding"));
    addKindDescription("sdf.cylinder", QT_TRANSLATE_NOOP("DNURBS", "A cylinder as an SDF, centred on a plane's origin along its normal"));
    addKindDescription("sdf.capsule", QT_TRANSLATE_NOOP("DNURBS", "A capsule (a cylinder with round ends) as an SDF, centred on a plane's origin"));
    addKindDescription("sdf.cone", QT_TRANSLATE_NOOP("DNURBS", "A cone or a cut cone as an SDF, from a bottom and a top radius"));
    addKindDescription("sdf.torus", QT_TRANSLATE_NOOP("DNURBS", "A torus (a ring) as an SDF, round a plane's origin"));
    addKindDescription("sdf.plane", QT_TRANSLATE_NOOP("DNURBS", "Everything on one side of a plane as an SDF (to cut other SDFs with)"));
    addKindDescription("sdf.extrude", QT_TRANSLATE_NOOP("DNURBS", "Closed flat curves pushed straight out of their plane by a Height, as an SDF"));
    addKindDescription("sdf.revolve", QT_TRANSLATE_NOOP("DNURBS", "A profile curve turned round an axis, as an SDF"));
    addKindDescription("sdf.union", QT_TRANSLATE_NOOP("DNURBS", "Two SDFs joined into one; Blend above 0 melts them together smoothly"));
    addKindDescription("sdf.subtract", QT_TRANSLATE_NOOP("DNURBS", "The SDF B cut away from the SDF A; Blend above 0 rounds the cut"));
    addKindDescription("sdf.intersect", QT_TRANSLATE_NOOP("DNURBS", "Where two SDFs overlap; Blend above 0 rounds the edges"));
    addKindDescription("sdf.combine", QT_TRANSLATE_NOOP("DNURBS", "Two SDFs combined by a chosen Op (Union, Subtract, Intersect, Push, Emboss or Deboss)"));
    addKindDescription("sdf.region", QT_TRANSLATE_NOOP("DNURBS", "An SDF worked into a surface, solid, SubD or mesh only where a Field is above 0 (none: everywhere); the rest stays exactly as it was. Mode Displace moves the surface along its normal (a NURBS surface stays NURBS), Replace rebuilds it (holes, handles), Auto picks"));
    addKindDescription("sdf.round", QT_TRANSLATE_NOOP("DNURBS", "An SDF with its edges rounded (grown by Radius and rounded)"));
    addKindDescription("sdf.shell", QT_TRANSLATE_NOOP("DNURBS", "An SDF made hollow: a wall Thickness thick round its surface"));
    addKindDescription("sdf.twist", QT_TRANSLATE_NOOP("DNURBS", "An SDF twisted round its Z axis, Degrees per unit along Z"));
    addKindDescription("sdf.bend", QT_TRANSLATE_NOOP("DNURBS", "An SDF bent round its Y axis, Degrees per unit along X"));
    addKindDescription("sdf.taper", QT_TRANSLATE_NOOP("DNURBS", "An SDF narrowing or widening up its Z axis: its section grows by Factor per unit (-0.1: 10 % smaller each unit up)"));
    addKindDescription("sdf.repeat", QT_TRANSLATE_NOOP("DNURBS", "An SDF repeated Count times along an axis (0 X, 1 Y, 2 Z), Spacing apart"));
    addKindDescription("sdf.radial", QT_TRANSLATE_NOOP("DNURBS", "An SDF repeated Count times round the Z axis"));
    addKindDescription("sdf.mirror", QT_TRANSLATE_NOOP("DNURBS", "An SDF whose negative side along an axis (0 X, 1 Y, 2 Z) is a mirror of its positive side"));
    addKindDescription("sdf.noise", QT_TRANSLATE_NOOP("DNURBS", "An SDF's surface made bumpy: bumps Amount high and about Size apart"));
    addKindDescription("sdf.mesh", QT_TRANSLATE_NOOP("DNURBS", "An SDF turned into a mesh at a Resolution (with Keep SDF, an SDF object SDFEdit can edit; with Keep Exact, each part's own surface outside the blends)"));
    return sdfKinds();
});
}

}  // namespace dn::nodes::kindlib
