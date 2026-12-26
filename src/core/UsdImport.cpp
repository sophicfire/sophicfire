// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
//
// Card USD-IN (docs/commands/usd_import.md): USD files read into the model. See core/UsdImport.h.
#include "core/UsdImport.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <unordered_map>

#include "core/Blocks.h"
#include "core/ControlPoints.h"
#include "core/Import.h"
#include "core/ImportedMaterials.h"  // card UVMAT, batch 3
#include "core/Meshing.h"
#include "core/SubDNet.h"
#include "core/UsdStage.h"
#include "core/UsdText.h"

#ifndef _WIN32
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace dn {

namespace {

using usd::Prim;
using usd::Property;
using usd::Value;

constexpr double kPi = 3.14159265358979323846;
// A catmullClark cage of more faces than this comes in as a mesh; so do cages once this many faces are SubD (every
// SubD is drawn through its smooth surface, which costs memory by the face).
constexpr size_t kSubdFaces = 50000, kSubdTotal = 200000;
constexpr size_t kCurvesOfOnePrim = 5000;  // more: hair, not brought in
constexpr int kInstancesOfOnePrim = 20000;

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string num(double v, int digits = 6)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.*g", digits, v);
    return b;
}

std::string count(long long n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// A colour as USD holds it (linear) to the model's (sRGB).
ON_Color colourOf(double r, double g, double b)
{
    auto c = [](double v) {
        v = std::clamp(v, 0.0, 1.0);
        v = v <= 0.0031308 ? 12.92 * v : 1.055 * std::pow(v, 1 / 2.4) - 0.055;
        return int(std::lround(v * 255));
    };
    return ON_Color(c(r), c(g), c(b));
}

bool endsWith(const std::string& s, const char* tail)
{
    const size_t n = std::strlen(tail);
    return s.size() >= n && s.compare(s.size() - n, n, tail) == 0;
}

bool isLookType(const std::string& t) { return t == "Material" || t == "Shader" || t == "NodeGraph"; }

bool isGeometryType(const std::string& t)
{
    static const std::set<std::string> kinds = {"Mesh", "Cube", "Sphere", "Cylinder", "Cylinder_1", "Cone", "Capsule", "Capsule_1", "Plane",
                                                "BasisCurves", "NurbsCurves", "NurbsPatch", "Points", "PointInstancer"};
    return kinds.count(t) != 0;
}

// Prims that only hold others.
bool isHolderType(const std::string& t) { return t.empty() || t == "Xform" || t == "Scope" || t == "SkelRoot" || t == "GeomSubset"; }

struct Look {
    std::string name;
    ON_Color colour = ON_Color::UnsetColor;
    double metallic = -1, roughness = -1, opacity = -1;
    bool textured = false;  // its colour is a texture (with `map`: followed to an image file)
    std::string map, normalMap, roughnessMap, aoMap;  // card UVMAT, batch 3: the images' files as the layers name them
    bool roughnessPacked = false;
    bool cutout = false;
    ON_Color tint = ON_Color::UnsetColor;
};

struct State {
    ON_Xform world = ON_Xform::IdentityTransformation;
    bool hidden = false;
    std::string material;                    // the bound Material's path
    ON_Color display = ON_Color::UnsetColor;  // primvars:displayColor from above
    std::vector<std::string> groups;         // the prims above that hold several objects
    const Prim* parent = nullptr;
    std::string path;  // the parent's
};

struct VKey {
    int p = 0;
    long long n = 0, t = 0;
    bool operator==(const VKey&) const = default;
};
struct VHash {
    size_t operator()(const VKey& k) const
    {
        size_t h = std::hash<long long>()(k.n * 1000003LL ^ k.t);
        return h ^ (size_t(k.p) * 0x9E3779B97F4A7C15ull);
    }
};

// A value given for each point, each corner, each face or once for the whole (a primvar, or normals).
struct Primvar {
    const std::vector<double>* v = nullptr;
    const std::vector<double>* idx = nullptr;
    int width = 0;
    int by = -1;  // 0 point, 1 corner, 2 face, 3 whole
    const double* at(size_t e) const
    {
        if (idx) {
            if (e >= idx->size() || (*idx)[e] < 0) return nullptr;
            e = size_t((*idx)[e]);
        }
        return (e + 1) * size_t(width) <= v->size() ? v->data() + e * size_t(width) : nullptr;
    }
    size_t elements() const { return idx ? idx->size() : v->size() / size_t(width); }
    long long id(size_t e) const { return idx && e < idx->size() ? (long long)((*idx)[e]) : -1; }
};

ON_Xform axisTurn(const std::string& axis)
{
    ON_Xform x = ON_Xform::IdentityTransformation;
    if (axis == "X") x.Rotation(ON_3dVector::ZAxis, ON_3dVector::XAxis, ON_3dPoint::Origin);
    else if (axis == "Y") x.Rotation(ON_3dVector::ZAxis, ON_3dVector::YAxis, ON_3dPoint::Origin);
    return x;
}

// A profile in the XZ plane turned round Z.
std::unique_ptr<ON_Brep> turned(ON_Curve* profile, bool capStart, bool capEnd)
{
    ON_RevSurface* rev = ON_RevSurface::New();
    rev->m_curve = profile;
    rev->m_axis = ON_Line(ON_3dPoint::Origin, ON_3dPoint(0, 0, 1));
    rev->m_angle.Set(0, 2 * kPi);
    rev->m_t = rev->m_angle;
    ON_Brep* b = ON_BrepRevSurface(rev, capStart, capEnd);
    if (!b && rev) delete rev;
    return std::unique_ptr<ON_Brep>(b);
}

// The geometry moved by a transform. A solid of exact faces (a sphere, a cylinder) under a stretch that is not the same
// every way is made NURBS first; a mirror image is turned to face out again.
bool put(ON_Geometry& g, const ON_Xform& xf)
{
    if (xf.IsIdentity()) return true;
    auto* b = ON_Brep::Cast(&g);
    if (b && !xf.IsSimilarity() && !bakeToNurbs(*b)) return false;
    if (!g.Transform(xf)) return false;
    if (xf.Determinant() < 0) {
        if (auto* s = ON_SubD::Cast(&g)) s->ReverseOrientation();
        if (b && b->IsSolid()) {
            b->Flip();
            b->SetSolidOrientationForExperts(1);
        }
    }
    return true;
}

class Reader {
public:
    Reader(const usd::Stage& s, UsdReadResult& out) : st(s), r(out) {}

    void run()
    {
        State top;
        for (const auto& root : st.roots) walk(*root, top, r.pieces, 0);
    }

private:
    const usd::Stage& st;
    UsdReadResult& r;
    std::unordered_map<std::string, Look> looks;
    std::unordered_map<const Prim*, int> yields;
    std::unordered_map<int, int> protoIndex;             // Stage::protos → UsdReadResult::protos
    std::unordered_map<std::string, int> instancerProto;  // a PointInstancer's prototype path → UsdReadResult::protos
    std::set<const void*> timed;
    size_t subdFaces = 0;
    int groups = 0;
    int inProto = 0;

    // ---------------------------------------------------------------------------------------------------- values
    const Value* val(const Prim& p, const std::string& name)
    {
        const Property* q = p.prop(name);
        if (!q) return nullptr;
        const bool samples = q->samples && !q->samples->empty();
        if (samples && timed.insert(q->samples.get()).second) ++r.animated;
        if (q->value) return q->value->kind == Value::Kind::Blocked ? nullptr : q->value.get();
        if (samples) {
            const Value& v = q->samples->front().second;
            return v.kind == Value::Kind::Blocked ? nullptr : &v;
        }
        return nullptr;
    }
    double number(const Prim& p, const std::string& name, double fallback)
    {
        const Value* v = val(p, name);
        if (v && v->kind == Value::Kind::Number) return v->number;
        if (v && v->kind == Value::Kind::Numbers && v->numbers.size() == 1) return v->numbers[0];
        return fallback;
    }
    std::string token(const Prim& p, const std::string& name, const std::string& fallback)
    {
        const Value* v = val(p, name);
        return v && !v->word().empty() ? v->word() : fallback;
    }
    const std::vector<double>* numbers(const Prim& p, const std::string& name)
    {
        const Value* v = val(p, name);
        return v && v->kind == Value::Kind::Numbers ? &v->numbers : nullptr;
    }
    static std::string valueText(const Value* v)
    {
        if (!v) return std::string();
        if (v->kind == Value::Kind::Text || v->kind == Value::Kind::Path) return v->text;
        if (v->kind == Value::Kind::Asset) return v->text;
        if (v->kind == Value::Kind::Number) return num(v->number, 12);
        std::string s;
        if (v->kind == Value::Kind::Numbers && !v->numbers.empty() && v->numbers.size() <= 16)
            for (double x : v->numbers) s += (s.empty() ? "" : ",") + num(x, 12);
        if (v->kind == Value::Kind::Texts && !v->texts.empty() && v->texts.size() <= 8)
            for (const std::string& x : v->texts) s += (s.empty() ? "" : ", ") + x;
        return s;
    }

    // ------------------------------------------------------------------------------------------------ transforms
    // The prim's own transform: its xformOps in the order xformOpOrder gives, the first named outermost.
    ON_Xform localXform(const Prim& p, bool& reset)
    {
        ON_Xform m = ON_Xform::IdentityTransformation;
        const Value* order = val(p, "xformOpOrder");
        if (!order || order->kind != Value::Kind::Texts) return m;
        for (std::string name : order->texts) {
            if (name == "!resetXformStack!") {
                reset = true;
                continue;
            }
            bool invert = false;
            if (name.rfind("!invert!", 0) == 0) invert = true, name = name.substr(8);
            if (name.rfind("xformOp:", 0) != 0) continue;
            std::string kind = name.substr(8);
            if (const size_t c = kind.find(':'); c != std::string::npos) kind.resize(c);
            const Value* v = val(p, name);
            auto n = [&](size_t k, double fallback) {
                if (!v) return fallback;
                if (v->kind == Value::Kind::Number) return k == 0 ? v->number : fallback;
                return v->kind == Value::Kind::Numbers && k < v->numbers.size() ? v->numbers[k] : fallback;
            };
            auto axis = [](char a) { return a == 'X' ? ON_3dVector::XAxis : a == 'Y' ? ON_3dVector::YAxis : ON_3dVector::ZAxis; };
            ON_Xform op = ON_Xform::IdentityTransformation;
            if (kind == "translate") {
                op = ON_Xform::TranslationTransformation(ON_3dVector(n(0, 0), n(1, 0), n(2, 0)));
            } else if (kind == "translateX" || kind == "translateY" || kind == "translateZ") {
                op = ON_Xform::TranslationTransformation(n(0, 0) * axis(kind[9]));
            } else if (kind == "scale") {
                op = ON_Xform::DiagonalTransformation(n(0, 1), n(1, 1), n(2, 1));
            } else if (kind == "scaleX" || kind == "scaleY" || kind == "scaleZ") {
                const double f = n(0, 1);
                op = ON_Xform::DiagonalTransformation(kind[5] == 'X' ? f : 1, kind[5] == 'Y' ? f : 1, kind[5] == 'Z' ? f : 1);
            } else if (kind == "rotateX" || kind == "rotateY" || kind == "rotateZ") {
                op.Rotation(n(0, 0) * kPi / 180, axis(kind[6]), ON_3dPoint::Origin);
            } else if (kind.size() == 9 && kind.rfind("rotate", 0) == 0) {
                // rotateXYZ: the angles about X, Y and Z; about the first named axis first.
                for (int k = 0; k < 3; ++k) {
                    const char a = kind[size_t(6 + k)];
                    if (a != 'X' && a != 'Y' && a != 'Z') continue;
                    ON_Xform rot;
                    rot.Rotation(n(size_t(a - 'X'), 0) * kPi / 180, axis(a), ON_3dPoint::Origin);
                    op = rot * op;
                }
            } else if (kind == "orient") {
                ON_Quaternion q(n(0, 1), n(1, 0), n(2, 0), n(3, 0));  // real part first
                if (q.Unitize()) q.GetRotation(op);
            } else if (kind == "transform") {
                if (v && v->kind == Value::Kind::Numbers && v->numbers.size() == 16)
                    for (int row = 0; row < 4; ++row)
                        for (int col = 0; col < 4; ++col) op[row][col] = v->numbers[size_t(col * 4 + row)];  // USD writes it for row vectors
            } else {
                continue;
            }
            if (invert) op.Invert();
            m = m * op;
        }
        return m;
    }

    // ------------------------------------------------------------------------------------------------- materials
    std::string binding(const Prim& p) const
    {
        if (const Property* q = p.prop("material:binding"); q && !q->targets.empty()) return q->targets[0];
        for (const Property& q : p.props)
            if (q.name.rfind("material:binding:", 0) == 0 && q.name.find("collection") == std::string::npos && !q.targets.empty()) return q.targets[0];
        return std::string();
    }
    const Look& look(const std::string& path)
    {
        if (const auto it = looks.find(path); it != looks.end()) return it->second;
        Look l;
        l.name = path.substr(path.rfind('/') + 1);
        if (const Prim* m = st.at(path)) {
            // The surface the material shows: what its outputs:surface is connected to, through node graphs.
            const Prim* shader = nullptr;
            const Property* out = m->prop("outputs:surface");
            for (size_t k = 0; !out && k < m->props.size(); ++k)
                if (m->props[k].name.rfind("outputs:", 0) == 0 && endsWith(m->props[k].name, "surface") && !m->props[k].targets.empty()) out = &m->props[k];
            for (int hop = 0; out && !out->targets.empty() && hop < 6; ++hop) {
                const std::string& t = out->targets[0];
                const size_t dot = t.rfind('.');
                const bool hasProp = dot != std::string::npos && dot > t.rfind('/');
                const Prim* at = st.at(hasProp ? t.substr(0, dot) : t);
                if (!at) break;
                if (at->type == "Shader") {
                    shader = at;
                    break;
                }
                out = hasProp ? at->prop(t.substr(dot + 1)) : nullptr;
            }
            for (size_t k = 0; !shader && k < m->kids.size(); ++k)
                if (m->kids[k].type == "Shader") shader = &m->kids[k];
            if (shader) {
                // Card UVMAT, batch 3: the image an input is connected to: the texture shader at the other end (through
                // node graphs' outputs), its inputs:file. `channel`: the output it is read from ("outputs:g").
                auto imageOf = [&](const Property& q, std::string* channel, const Prim** texture) -> std::string {
                    const Property* out = &q;
                    for (int hop = 0; out && !out->targets.empty() && hop < 6; ++hop) {
                        const std::string& t = out->targets[0];
                        const size_t dot = t.rfind('.');
                        const bool hasProp = dot != std::string::npos && dot > t.rfind('/');
                        const Prim* at = st.at(hasProp ? t.substr(0, dot) : t);
                        if (!at) break;
                        if (at->type == "Shader") {
                            const Value* f = val(*at, "inputs:file");
                            if (!f || f->kind != Value::Kind::Asset || f->text.empty()) return {};
                            if (channel) *channel = hasProp ? t.substr(dot + 1) : std::string();
                            if (texture) *texture = at;
                            return f->text;
                        }
                        out = hasProp ? at->prop(t.substr(dot + 1)) : nullptr;
                    }
                    return {};
                };
                auto imageInput = [&](std::initializer_list<const char*> names, std::string* channel = nullptr) -> std::string {
                    for (const char* name : names) {
                        const Property* q = shader->prop(std::string("inputs:") + name);
                        if (!q || q->targets.empty()) continue;
                        if (const std::string f = imageOf(*q, channel, nullptr); !f.empty()) return f;
                    }
                    return {};
                };
                l.normalMap = imageInput({"normal"});
                l.aoMap = imageInput({"occlusion"});
                {
                    std::string channel;
                    l.roughnessMap = imageInput({"roughness", "specular_roughness"}, &channel);
                    l.roughnessPacked = !l.roughnessMap.empty() && channel == "outputs:g";
                }
                for (const char* name : {"diffuseColor", "base_color", "baseColor", "basecolor", "diffuse_color", "color"}) {
                    const Property* q = shader->prop(std::string("inputs:") + name);
                    if (!q) continue;
                    if (!q->targets.empty()) {
                        const Prim* texture = nullptr;
                        l.map = imageOf(*q, nullptr, &texture);
                        l.textured = true;
                        if (l.map.empty()) break;
                        if (const Value* s = val(*texture, "inputs:scale"); s && s->kind == Value::Kind::Numbers && s->numbers.size() >= 3)
                            l.tint = colourOf(s->numbers[0], s->numbers[1], s->numbers[2]);  // what tints the image
                        break;
                    }
                    const Value* v = val(*shader, q->name);
                    if (v && v->kind == Value::Kind::Numbers && v->numbers.size() >= 3) {
                        l.colour = colourOf(v->numbers[0], v->numbers[1], v->numbers[2]);
                        break;
                    }
                }
                auto scalar = [&](std::initializer_list<const char*> names) {
                    for (const char* name : names) {
                        const Property* q = shader->prop(std::string("inputs:") + name);
                        if (!q || !q->targets.empty()) continue;
                        const Value* v = val(*shader, q->name);
                        if (v && v->kind == Value::Kind::Number) return v->number;
                        if (v && v->kind == Value::Kind::Numbers && v->numbers.size() == 3) return (v->numbers[0] + v->numbers[1] + v->numbers[2]) / 3;
                    }
                    return -1.0;
                };
                l.metallic = scalar({"metallic", "metalness"});
                l.roughness = scalar({"roughness", "specular_roughness"});
                l.opacity = scalar({"opacity"});
                // The opacity taken from the colour image's alpha: holes.
                if (!l.map.empty()) {
                    std::string channel;
                    l.cutout = imageInput({"opacity"}, &channel) == l.map && channel == "outputs:a";
                }
            }
        }
        if (l.textured) ++r.textured;
        return looks.emplace(path, l).first->second;
    }

    // ---------------------------------------------------------------------------------------------- what is below
    bool live(const Prim& p)
    {
        if (p.spec != "def") return false;
        if (const Value* a = p.metaValue("active"); a && !a->isTrue()) return false;
        const std::string purpose = token(p, "purpose", "");
        return purpose != "guide" && purpose != "proxy";
    }
    // How many things below (and at) a prim give objects.
    int yield(const Prim& p)
    {
        if (const auto it = yields.find(&p); it != yields.end()) return it->second;
        int n = 0;
        if (live(p) && !isLookType(p.type)) {
            if (p.metaValue(usd::kPrototypeMeta)) {
                n = 1;
            } else {
                if (isGeometryType(p.type)) n = 1;
                if (p.type != "PointInstancer")
                    for (const Prim& k : p.kids) n += yield(k);
            }
        }
        return yields[&p] = n;
    }
    // Whether a prim holds several objects: it is a layer then.
    bool holdsSeveral(const Prim& p)
    {
        int with = isGeometryType(p.type) ? 1 : 0;
        for (const Prim& k : p.kids) with += yield(k) > 0 ? 1 : 0;
        return with >= 2;
    }

    // -------------------------------------------------------------------------------------------------- geometry
    Primvar primvar(const Prim& p, const std::string& name, int width, size_t points, size_t corners, size_t faces)
    {
        Primvar pv;
        const Property* q = p.prop(name);
        const Value* v = val(p, name);
        if (!q || !v || v->kind != Value::Kind::Numbers || v->width != width || v->numbers.empty()) return pv;
        pv.v = &v->numbers;
        pv.width = width;
        if (const Value* i = val(p, name + ":indices"); i && i->kind == Value::Kind::Numbers && !i->numbers.empty()) pv.idx = &i->numbers;
        std::string interp;
        if (const Value* m = q->metaValue("interpolation")) interp = m->word();
        const size_t n = pv.elements();
        if (interp == "vertex" || interp == "varying") pv.by = 0;
        else if (interp == "faceVarying") pv.by = 1;
        else if (interp == "uniform") pv.by = 2;
        else if (interp == "constant") pv.by = 3;
        else pv.by = n == points ? 0 : n == corners ? 1 : n == faces ? 2 : n == 1 ? 3 : -1;
        const size_t want = pv.by == 0 ? points : pv.by == 1 ? corners : pv.by == 2 ? faces : 1;
        if (pv.by < 0 || n < want) pv.v = nullptr;  // it does not fit the mesh: left out
        return pv;
    }

    // A face of more than four corners cut into triangles (in its own plane; a fan when that fails).
    static void cutFace(ON_Mesh& m, const std::vector<int>& corners)
    {
        const size_t n = corners.size();
        auto fan = [&]() {
            for (size_t k = 1; k + 1 < n; ++k) {
                ON_MeshFace f;
                f.vi[0] = corners[0], f.vi[1] = corners[k], f.vi[2] = corners[k + 1], f.vi[3] = f.vi[2];
                m.m_F.Append(f);
            }
        };
        std::vector<ON_3dPoint> P(n);
        for (size_t k = 0; k < n; ++k) P[k] = m.m_dV[corners[k]];
        ON_3dVector nrm(0, 0, 0);
        for (size_t k = 0; k < n; ++k) {
            const ON_3dPoint& a = P[k];
            const ON_3dPoint& b = P[(k + 1) % n];
            nrm.x += (a.y - b.y) * (a.z + b.z);
            nrm.y += (a.z - b.z) * (a.x + b.x);
            nrm.z += (a.x - b.x) * (a.y + b.y);
        }
        if (!nrm.Unitize()) return fan();
        const ON_Plane plane(P[0], nrm);
        if (!plane.IsValid()) return fan();
        std::vector<ON_2dPoint> outer(n), used;
        for (size_t k = 0; k < n; ++k) plane.ClosestPointTo(P[k], &outer[k].x, &outer[k].y);
        const auto tris = triangulatePolygon(outer, {}, used);
        if (tris.size() != n - 2) return fan();
        // The corners the triangles name, back to the face's own.
        std::vector<int> back(used.size(), -1);
        for (size_t j = 0; j < used.size(); ++j) {
            if (j < n && used[j] == outer[j]) {
                back[j] = int(j);
                continue;
            }
            for (size_t k = 0; k < n && back[j] < 0; ++k)
                if (used[j] == outer[k]) back[j] = int(k);
            if (back[j] < 0) return fan();
        }
        for (const auto& t : tris) {
            if (t[0] < 0 || t[1] < 0 || t[2] < 0 || size_t(t[0]) >= back.size() || size_t(t[1]) >= back.size() || size_t(t[2]) >= back.size()) return fan();
        }
        for (const auto& t : tris) {
            ON_MeshFace f;
            f.vi[0] = corners[size_t(back[size_t(t[0])])], f.vi[1] = corners[size_t(back[size_t(t[1])])], f.vi[2] = corners[size_t(back[size_t(t[2])])];
            f.vi[3] = f.vi[2];
            m.m_F.Append(f);
        }
    }

    std::unique_ptr<ON_Geometry> subdOf(const Prim& p, const std::vector<double>& P, const std::vector<double>& C, const std::vector<double>& I,
                                        const std::vector<char>& hole, bool left)
    {
        SubDNet net;
        net.pts.resize(P.size() / 3);
        for (size_t k = 0; k < net.pts.size(); ++k) net.pts[k] = ON_3dPoint(P[3 * k], P[3 * k + 1], P[3 * k + 2]);
        std::vector<int> uses(net.pts.size(), 0);
        size_t ci = 0;
        for (size_t f = 0; f < C.size(); ci += size_t(C[f]), ++f) {
            const size_t n = size_t(C[f]);
            if (n < 3 || hole[f]) continue;
            std::vector<int> loop(n);
            for (size_t j = 0; j < n; ++j) loop[j] = int(I[left ? ci + n - 1 - j : ci + j]);
            for (int v : loop) ++uses[size_t(v)];
            net.faces.push_back(std::move(loop));
        }
        int soft = 0;
        if (const auto* ix = numbers(p, "creaseIndices")) {
            const auto* len = numbers(p, "creaseLengths");
            const auto* sharp = numbers(p, "creaseSharpnesses");
            size_t off = 0, edge = 0;
            const size_t creases = len ? len->size() : ix->size() / 2;
            const bool byEdge = sharp && len && sharp->size() != len->size();  // a sharpness for each edge of each crease
            for (size_t k = 0; k < creases; ++k) {
                const size_t L = len ? size_t(std::max(0.0, (*len)[k])) : 2;
                for (size_t j = 0; j + 1 < L && off + j + 1 < ix->size(); ++j, ++edge) {
                    const double s = !sharp ? 10 : byEdge ? (edge < sharp->size() ? (*sharp)[edge] : 10) : (k < sharp->size() ? (*sharp)[k] : 10);
                    if (s <= 0) continue;
                    if (s < 10) ++soft;
                    const int a = int((*ix)[off + j]), b = int((*ix)[off + j + 1]);
                    if (a >= 0 && b >= 0 && size_t(a) < net.pts.size() && size_t(b) < net.pts.size() && a != b) net.creases.insert(SubDNet::key(a, b));
                }
                off += L;
            }
        }
        if (const auto* ix = numbers(p, "cornerIndices")) {
            const auto* sharp = numbers(p, "cornerSharpnesses");
            for (size_t k = 0; k < ix->size(); ++k)
                if ((!sharp || (k < sharp->size() && (*sharp)[k] > 0)) && (*ix)[k] >= 0 && size_t((*ix)[k]) < net.pts.size()) net.corners.insert(int((*ix)[k]));
        }
        // USD's own rule unless the file says another: a point of an open edge that one face alone uses stays a corner.
        if (token(p, "interpolateBoundary", "edgeAndCorner") == "edgeAndCorner")
            for (size_t k = 0; k < uses.size(); ++k)
                if (uses[k] == 1) net.corners.insert(int(k));
        std::string why;
        auto s = subdOfNet(net, nullptr, &why);
        if (!s) return nullptr;
        r.softCreases += soft;
        return s;
    }

    bool meshOf(const Prim& p, std::vector<std::unique_ptr<ON_Geometry>>& out, std::string& why)
    {
        const auto* P = numbers(p, "points");
        const auto* C = numbers(p, "faceVertexCounts");
        const auto* I = numbers(p, "faceVertexIndices");
        if (!P || P->size() < 9) return why = "it has no points", false;
        if (!C || !I || C->empty()) return why = "it has no faces", false;
        const size_t np = P->size() / 3;
        size_t total = 0;
        for (double c : *C) {
            if (c < 0) return why = "a face has less than no corners", false;
            total += size_t(c);
        }
        if (total != I->size()) return why = "its face list does not fit its corners", false;
        for (double i : *I)
            if (i < 0 || size_t(i) >= np) return why = "a face names a point that is not there", false;
        const bool left = token(p, "orientation", "rightHanded") == "leftHanded";
        std::vector<char> hole(C->size(), 0);
        if (const auto* h = numbers(p, "holeIndices"))
            for (double f : *h)
                if (f >= 0 && size_t(f) < hole.size()) hole[size_t(f)] = 1;
        for (const Prim& k : p.kids)
            if (k.type == "GeomSubset" && !binding(k).empty()) {
                ++r.faceMaterials;
                break;
            }
        if (token(p, "subdivisionScheme", "") == "catmullClark") {
            if (C->size() <= kSubdFaces && subdFaces + C->size() <= kSubdTotal) {
                if (auto s = subdOf(p, *P, *C, *I, hole, left)) {
                    subdFaces += C->size();
                    ++r.subds;
                    out.push_back(std::move(s));
                    return true;
                }
            }
            ++r.subdAsMesh;
        }
        Primvar nrm = primvar(p, "primvars:normals", 3, np, total, C->size());
        if (!nrm.v) nrm = primvar(p, "normals", 3, np, total, C->size());
        Primvar uv = primvar(p, "primvars:st", 2, np, total, C->size());
        for (size_t k = 0; !uv.v && k < p.props.size(); ++k)
            if (p.props[k].type.rfind("texCoord2", 0) == 0 && p.props[k].name.rfind("primvars:", 0) == 0) uv = primvar(p, p.props[k].name, 2, np, total, C->size());
        auto m = std::make_unique<ON_Mesh>();
        std::unordered_map<VKey, int, VHash> seen;
        seen.reserve(np * 2);
        std::vector<ON_3fVector> N;
        std::vector<ON_2fPoint> T;
        m->m_dV.Reserve(np);
        auto element = [](const Primvar& pv, size_t pi, size_t ci, size_t fi) { return pv.by == 0 ? pi : pv.by == 1 ? ci : pv.by == 2 ? fi : size_t(0); };
        auto vertex = [&](size_t pi, size_t ci, size_t fi) {
            VKey k;
            k.p = int(pi);
            const double* nn = nullptr;
            const double* tt = nullptr;
            if (nrm.v) {
                nn = nrm.at(element(nrm, pi, ci, fi));
                if (nn) {
                    auto q = [](double x) { return std::clamp<long long>(std::llround(x * 1000) + 2000, 0, 4095); };
                    k.n = 1 + q(nn[0]) * 16777216LL + q(nn[1]) * 4096LL + q(nn[2]);
                }
            }
            if (uv.v) {
                const size_t e = element(uv, pi, ci, fi);
                tt = uv.at(e);
                if (tt) {
                    if (uv.idx) {
                        k.t = 1 + uv.id(e);
                    } else {
                        long long a = 0, b = 0;
                        std::memcpy(&a, &tt[0], 8);
                        std::memcpy(&b, &tt[1], 8);
                        k.t = (a * 31 + b) | 1;
                    }
                }
            }
            const auto [it, fresh] = seen.try_emplace(k, m->m_dV.Count());
            if (fresh) {
                m->m_dV.Append(ON_3dPoint((*P)[3 * pi], (*P)[3 * pi + 1], (*P)[3 * pi + 2]));
                if (nrm.v) N.push_back(nn ? ON_3fVector(float(nn[0]), float(nn[1]), float(nn[2])) : ON_3fVector(0, 0, 0));
                if (uv.v) T.push_back(tt ? ON_2fPoint(float(tt[0]), float(tt[1])) : ON_2fPoint(0, 0));
            }
            return it->second;
        };
        std::vector<int> corners;
        size_t ci = 0;
        for (size_t f = 0; f < C->size(); ci += size_t((*C)[f]), ++f) {
            const size_t n = size_t((*C)[f]);
            if (n < 3 || hole[f]) continue;
            corners.resize(n);
            for (size_t j = 0; j < n; ++j) {
                const size_t c = left ? ci + n - 1 - j : ci + j;
                corners[j] = vertex(size_t((*I)[c]), c, f);
            }
            if (n <= 4) {
                ON_MeshFace face;
                face.vi[0] = corners[0], face.vi[1] = corners[1], face.vi[2] = corners[2], face.vi[3] = n == 4 ? corners[3] : corners[2];
                m->m_F.Append(face);
            } else {
                ++r.ngons;
                cutFace(*m, corners);
            }
        }
        if (m->m_F.Count() == 0) return why = "none of its faces could be made", false;
        m->UpdateSinglePrecisionVertices();
        if (nrm.v) {
            m->m_N.Reserve(N.size());
            for (ON_3fVector n : N) {
                if (!n.Unitize()) n = ON_3fVector(0, 0, 1);
                m->m_N.Append(n);
            }
        }
        if (uv.v) {
            m->m_T.Reserve(T.size());
            for (const ON_2fPoint& t : T) m->m_T.Append(t);
        }
        mendMeshFaces(*m);
        if (m->m_F.Count() == 0) return why = "none of its faces has an area", false;
        if (!nrm.v || m->m_N.Count() != m->m_V.Count()) m->ComputeVertexNormals();
        out.push_back(std::move(m));
        return true;
    }

    bool shapeOf(const Prim& p, std::vector<std::unique_ptr<ON_Geometry>>& out, std::string& why)
    {
        std::unique_ptr<ON_Brep> b;
        const std::string& t = p.type;
        if (t == "Cube") {
            const double h = number(p, "size", 2) / 2;
            if (!(h > 0)) return why = "its size is not above 0", false;
            const ON_3dPoint c[8] = {ON_3dPoint(-h, -h, -h), ON_3dPoint(h, -h, -h), ON_3dPoint(h, h, -h), ON_3dPoint(-h, h, -h),
                                     ON_3dPoint(-h, -h, h),  ON_3dPoint(h, -h, h),  ON_3dPoint(h, h, h),  ON_3dPoint(-h, h, h)};
            b.reset(ON_BrepBox(c));
        } else if (t == "Sphere") {
            const double rad = number(p, "radius", 1);
            if (!(rad > 0)) return why = "its radius is not above 0", false;
            b.reset(ON_BrepSphere(ON_Sphere(ON_3dPoint::Origin, rad)));
        } else if (t == "Cylinder" || t == "Cylinder_1") {
            const double h = number(p, "height", 2);
            const double rb = t == "Cylinder" ? number(p, "radius", 1) : number(p, "radiusBottom", 1);
            const double rt = t == "Cylinder" ? rb : number(p, "radiusTop", 1);
            if (!(h > 0) || !(rb > 0) || !(rt > 0)) return why = "its height or radius is not above 0", false;
            if (rb == rt) {
                const ON_Circle base(ON_Plane(ON_3dPoint(0, 0, -h / 2), ON_3dVector::ZAxis), rb);
                b.reset(ON_BrepCylinder(ON_Cylinder(base, h), true, true));
            } else {
                b = turned(new ON_LineCurve(ON_3dPoint(rb, 0, -h / 2), ON_3dPoint(rt, 0, h / 2)), true, true);
            }
        } else if (t == "Cone") {
            const double h = number(p, "height", 2), rad = number(p, "radius", 1);
            if (!(h > 0) || !(rad > 0)) return why = "its height or radius is not above 0", false;
            b.reset(ON_BrepCone(ON_Cone(ON_Plane(ON_3dPoint(0, 0, h / 2), ON_3dVector(0, 0, -1)), h, rad), true));
        } else if (t == "Capsule" || t == "Capsule_1") {
            const double h = number(p, "height", 1);
            const double rad = t == "Capsule" ? number(p, "radius", 0.5) : number(p, "radiusBottom", 0.5);
            if (t == "Capsule_1" && number(p, "radiusTop", 0.5) != rad) return why = "its two radii differ (not read)", false;
            if (!(h >= 0) || !(rad > 0)) return why = "its height or radius is not above 0", false;
            if (h == 0) {
                b.reset(ON_BrepSphere(ON_Sphere(ON_3dPoint::Origin, rad)));
            } else {
                const double q = rad * std::sqrt(0.5);
                auto* profile = new ON_PolyCurve();
                profile->Append(new ON_ArcCurve(ON_Arc(ON_3dPoint(0, 0, -h / 2 - rad), ON_3dPoint(q, 0, -h / 2 - q), ON_3dPoint(rad, 0, -h / 2))));
                profile->Append(new ON_LineCurve(ON_3dPoint(rad, 0, -h / 2), ON_3dPoint(rad, 0, h / 2)));
                profile->Append(new ON_ArcCurve(ON_Arc(ON_3dPoint(rad, 0, h / 2), ON_3dPoint(q, 0, h / 2 + q), ON_3dPoint(0, 0, h / 2 + rad))));
                b = turned(profile, false, false);
            }
        } else if (t == "Plane") {
            const double w = number(p, "width", 2), l = number(p, "length", 2);
            if (!(w > 0) || !(l > 0)) return why = "its width or length is not above 0", false;
            auto* ps = new ON_PlaneSurface(ON_Plane::World_xy);
            ps->SetExtents(0, ON_Interval(-w / 2, w / 2), true);
            ps->SetExtents(1, ON_Interval(-l / 2, l / 2), true);
            ON_Surface* s = ps;
            b.reset(ON_Brep::New());
            if (!b->Create(s)) {
                delete ps;
                b.reset();
            }
        }
        if (!b) return why = "it could not be made", false;
        const ON_Xform turn = axisTurn(token(p, "axis", "Z"));
        if (!turn.IsIdentity()) b->Transform(turn);
        out.push_back(std::move(b));
        return true;
    }

    // Four points of a cubic Bezier piece after another: one curve of degree 3 through all the pieces.
    static std::unique_ptr<ON_NurbsCurve> bezierChain(const std::vector<ON_3dPoint>& cv)
    {
        const int n = int(cv.size());
        if (n < 4 || (n - 1) % 3 != 0) return nullptr;
        auto c = std::make_unique<ON_NurbsCurve>(3, false, 4, n);
        const int pieces = (n - 1) / 3;
        int k = 0;
        for (int i = 0; i <= pieces; ++i)
            for (int j = 0; j < 3; ++j) c->SetKnot(k++, double(i));
        for (int i = 0; i < n; ++i) c->SetCV(i, cv[size_t(i)]);
        return c;
    }

    bool basisCurvesOf(const Prim& p, std::vector<std::unique_ptr<ON_Geometry>>& out, std::string& why)
    {
        const auto* P = numbers(p, "points");
        const auto* counts = numbers(p, "curveVertexCounts");
        if (!P || P->size() < 6) return why = "it has no points", false;
        std::vector<double> one{double(P->size() / 3)};
        if (!counts || counts->empty()) counts = &one;
        if (counts->size() > kCurvesOfOnePrim) return why = "more than " + std::to_string(kCurvesOfOnePrim) + " curves in one prim (hair): not brought in", false;
        const std::string type = token(p, "type", "cubic"), basis = token(p, "basis", "bezier"), wrap = token(p, "wrap", "nonperiodic");
        const bool periodic = wrap == "periodic", pinned = wrap == "pinned";
        size_t off = 0;
        for (double cn : *counts) {
            const size_t n = cn > 0 ? size_t(cn) : 0;
            if (off + n > P->size() / 3) return why = "its curves name more points than it has", !out.empty();
            std::vector<ON_3dPoint> pts(n);
            for (size_t k = 0; k < n; ++k) pts[k] = ON_3dPoint((*P)[3 * (off + k)], (*P)[3 * (off + k) + 1], (*P)[3 * (off + k) + 2]);
            off += n;
            if (n < 2) continue;
            std::unique_ptr<ON_Curve> c;
            if (type == "linear" || n < 4) {
                ON_Polyline pl;
                for (const auto& q : pts) pl.Append(q);
                if (periodic && n > 2) pl.Append(pts[0]);
                c = std::make_unique<ON_PolylineCurve>(pl);
            } else if (basis == "bezier") {
                if (periodic) pts.push_back(pts[0]);
                while (pts.size() > 4 && (pts.size() - 1) % 3 != 0) pts.pop_back();
                c = bezierChain(pts);
            } else if (basis == "bspline") {
                auto nc = std::make_unique<ON_NurbsCurve>();
                bool ok = false;
                if (periodic) {
                    ok = nc->CreatePeriodicUniformNurbs(3, 4, int(n), pts.data());
                } else if (pinned) {
                    ok = nc->CreateClampedUniformNurbs(3, 4, int(n), pts.data());
                } else {
                    ok = nc->Create(3, false, 4, int(n));
                    for (int k = 0; ok && k < int(n) + 2; ++k) nc->SetKnot(k, double(k));
                    for (int k = 0; ok && k < int(n); ++k) nc->SetCV(k, pts[size_t(k)]);
                }
                if (ok) c = std::move(nc);
            } else if (basis == "catmullRom") {
                // Through its points: each span as a Bezier piece with the slopes Catmull-Rom gives.
                std::vector<ON_3dPoint> q = pts;
                if (periodic) {
                    q.insert(q.begin(), pts.back());
                    q.push_back(pts[0]);
                    q.push_back(pts[1]);
                } else if (pinned) {
                    q.insert(q.begin(), pts.front());
                    q.push_back(pts.back());
                }
                std::vector<ON_3dPoint> cv;
                for (size_t k = 1; k + 2 < q.size(); ++k) {
                    if (cv.empty()) cv.push_back(q[k]);
                    cv.push_back(q[k] + (q[k + 1] - q[k - 1]) / 6.0);
                    cv.push_back(q[k + 1] - (q[k + 2] - q[k]) / 6.0);
                    cv.push_back(q[k + 1]);
                }
                c = bezierChain(cv);
            }
            if (c && c->IsValid()) out.push_back(std::move(c));
        }
        if (out.empty()) return why = "none of its curves could be made (type " + type + ", basis " + basis + ")", false;
        return true;
    }

    bool nurbsCurvesOf(const Prim& p, std::vector<std::unique_ptr<ON_Geometry>>& out, std::string& why)
    {
        const auto* P = numbers(p, "points");
        const auto* counts = numbers(p, "curveVertexCounts");
        const auto* order = numbers(p, "order");
        const auto* knots = numbers(p, "knots");
        const auto* weights = numbers(p, "pointWeights");
        if (!P || !counts || !order || counts->empty() || order->size() < counts->size()) return why = "it has no points, counts or orders", false;
        if (counts->size() > kCurvesOfOnePrim) return why = "more than " + std::to_string(kCurvesOfOnePrim) + " curves in one prim: not brought in", false;
        const bool rational = weights && weights->size() == P->size() / 3;
        size_t offP = 0, offK = 0;
        for (size_t c = 0; c < counts->size(); ++c) {
            const int n = int((*counts)[c]), k = int((*order)[c]);
            if (n < 2 || k < 2 || k > n || offP + size_t(n) > P->size() / 3) {
                offP += size_t(std::max(n, 0));
                offK += size_t(std::max(n + k, 0));
                continue;
            }
            auto nc = std::make_unique<ON_NurbsCurve>(3, rational, k, n);
            for (int i = 0; i < n; ++i) {
                const size_t at = offP + size_t(i);
                const ON_3dPoint q((*P)[3 * at], (*P)[3 * at + 1], (*P)[3 * at + 2]);
                if (rational) {
                    const double w = (*weights)[at];
                    nc->SetCV(i, ON_4dPoint(q.x * w, q.y * w, q.z * w, w));
                } else {
                    nc->SetCV(i, q);
                }
            }
            bool knotted = false;
            if (knots && offK + size_t(n + k) <= knots->size()) {
                for (int i = 0; i < n + k - 2; ++i) nc->SetKnot(i, (*knots)[offK + 1 + size_t(i)]);  // USD keeps one more at each end
                knotted = nc->IsValid();
            }
            if (!knotted) nc->MakeClampedUniformKnotVector();
            if (nc->IsValid()) out.push_back(std::move(nc));
            offP += size_t(n);
            offK += size_t(n + k);
        }
        if (out.empty()) return why = "none of its curves could be made", false;
        return true;
    }

    bool patchOf(const Prim& p, std::vector<std::unique_ptr<ON_Geometry>>& out, std::string& why)
    {
        const int nu = int(number(p, "uVertexCount", 0)), nv = int(number(p, "vVertexCount", 0));
        const int ku = int(number(p, "uOrder", 0)), kv = int(number(p, "vOrder", 0));
        const auto* P = numbers(p, "points");
        const auto* U = numbers(p, "uKnots");
        const auto* V = numbers(p, "vKnots");
        const auto* weights = numbers(p, "pointWeights");
        if (!P || nu < 2 || nv < 2 || ku < 2 || kv < 2 || ku > nu || kv > nv || P->size() / 3 < size_t(nu) * size_t(nv)) return why = "its counts, orders and points do not fit", false;
        const bool rational = weights && weights->size() >= size_t(nu) * size_t(nv);
        ON_NurbsSurface* s = ON_NurbsSurface::New(3, rational, ku, kv, nu, nv);
        for (int j = 0; j < nv; ++j)
            for (int i = 0; i < nu; ++i) {
                const size_t at = size_t(i) + size_t(j) * size_t(nu);  // u runs fastest
                const ON_3dPoint q((*P)[3 * at], (*P)[3 * at + 1], (*P)[3 * at + 2]);
                if (rational) {
                    const double w = (*weights)[at];
                    s->SetCV(i, j, ON_4dPoint(q.x * w, q.y * w, q.z * w, w));
                } else {
                    s->SetCV(i, j, q);
                }
            }
        bool ok = U && V && U->size() == size_t(nu + ku) && V->size() == size_t(nv + kv);
        if (ok) {
            for (int i = 0; i < nu + ku - 2; ++i) s->SetKnot(0, i, (*U)[size_t(i) + 1]);
            for (int i = 0; i < nv + kv - 2; ++i) s->SetKnot(1, i, (*V)[size_t(i) + 1]);
            ok = s->IsValid();
        }
        if (!ok) {
            s->MakeClampedUniformKnotVector(0);
            s->MakeClampedUniformKnotVector(1);
        }
        if (!s->IsValid()) {
            delete s;
            return why = "its surface is not a valid one", false;
        }
        ON_Surface* srf = s;
        auto b = std::unique_ptr<ON_Brep>(ON_Brep::New());
        if (!b->Create(srf)) {
            delete s;
            return why = "its surface could not be made an object", false;
        }
        if (token(p, "orientation", "rightHanded") == "leftHanded") b->Flip();
        if (const auto* trims = numbers(p, "trimCurve:counts"); trims && !trims->empty()) ++r.trimmed;
        out.push_back(std::move(b));
        return true;
    }

    bool pointsOf(const Prim& p, std::vector<std::unique_ptr<ON_Geometry>>& out, std::string& why)
    {
        const auto* P = numbers(p, "points");
        if (!P || P->size() < 3) return why = "it has no points", false;
        auto pc = std::make_unique<ON_PointCloud>();
        pc->m_P.Reserve(P->size() / 3);
        for (size_t k = 0; k + 2 < P->size(); k += 3) pc->m_P.Append(ON_3dPoint((*P)[k], (*P)[k + 1], (*P)[k + 2]));
        out.push_back(std::move(pc));
        return true;
    }

    bool make(const Prim& p, std::vector<std::unique_ptr<ON_Geometry>>& out, std::string& why)
    {
        if (p.type == "Mesh") return meshOf(p, out, why);
        if (p.type == "BasisCurves") return basisCurvesOf(p, out, why);
        if (p.type == "NurbsCurves") return nurbsCurvesOf(p, out, why);
        if (p.type == "NurbsPatch") return patchOf(p, out, why);
        if (p.type == "Points") return pointsOf(p, out, why);
        return shapeOf(p, out, why);
    }

    // --------------------------------------------------------------------------------------------------- pieces
    void describe(UsdPiece& pc, const Prim& p, const State& s, const State& up)
    {
        pc.path = s.path;
        pc.type = p.type;
        pc.groups = up.groups;
        pc.hidden = s.hidden;
        if (pc.hidden && inProto == 0) ++r.invisible;
        // A transform that holds this one shape and nothing else is the object as its program saw it: its name.
        const bool shapeOfParent = up.parent && up.parent->type == "Xform" && yield(*up.parent) == 1 && !up.parent->metaValue(usd::kPrototypeMeta);
        pc.name = token(p, "userProperties:name", shapeOfParent ? up.parent->name : p.name);
        if (const Value* l = val(p, "userProperties:layer"); l && !l->word().empty()) {  // our own writer's: the layer's whole path
            pc.groups.clear();
            const std::string& t = l->word();
            for (size_t from = 0; from <= t.size();) {
                const size_t to = std::min(t.find("::", from), t.size());
                if (to > from) pc.groups.push_back(t.substr(from, to - from));
                from = to + 2;
            }
        }
        if (!s.material.empty()) {
            const Look& l = look(s.material);
            pc.material = l.name;
            pc.colour = l.colour;
            pc.metallic = l.metallic, pc.roughness = l.roughness, pc.opacity = l.opacity;
            pc.map = l.map, pc.normalMap = l.normalMap, pc.roughnessMap = l.roughnessMap, pc.aoMap = l.aoMap;
            pc.roughnessPacked = l.roughnessPacked, pc.imageTint = l.tint, pc.cutout = l.cutout;
        }
        if (pc.colour == ON_Color::UnsetColor) pc.colour = s.display;
        static const std::set<std::string> own = {"name", "layer", "sophicfire_id", "uuid", "block", "cloner"};
        auto strings = [&](const Prim& from) {
            for (const Property& q : from.props) {
                const bool user = q.name.rfind("userProperties:", 0) == 0;
                if (!user && !q.custom) continue;
                const std::string key = user ? q.name.substr(15) : q.name;
                if (key.empty() || own.count(key) || key.rfind("dnurbs.", 0) == 0 || key.rfind("usd_", 0) == 0) continue;
                if (std::any_of(pc.strings.begin(), pc.strings.end(), [&](const auto& e) { return e.first == key; })) continue;
                const std::string text = valueText(val(from, q.name));
                if (!text.empty()) pc.strings.emplace_back(key, text);
            }
        };
        strings(p);
        if (shapeOfParent) strings(*up.parent);
    }

    void emit(const Prim& p, const State& s, const State& up, std::vector<std::unique_ptr<ON_Geometry>>& made, std::vector<UsdPiece>& sink)
    {
        const int group = made.size() > 1 ? ++groups : 0;
        for (auto& g : made) {
            if (!g) continue;
            if (!put(*g, s.world)) {
                ++r.failed[p.type + ": it could not be put in its place"];
                continue;
            }
            UsdPiece pc;
            describe(pc, p, s, up);
            pc.group = group;
            if (inProto == 0) {
                const char* kind = ON_SubD::Cast(g.get()) ? "SubD" : ON_Mesh::Cast(g.get()) ? "mesh" : ON_Curve::Cast(g.get()) ? "curve" : ON_PointCloud::Cast(g.get()) ? "point cloud" : "";
                if (const auto* b = ON_Brep::Cast(g.get())) kind = b->IsSolid() ? "solid" : "surface";
                ++r.made[kind];
            }
            pc.geometry = std::move(g);
            sink.push_back(std::move(pc));
        }
    }

    int protoOf(int k, const Prim& instance)
    {
        if (const auto it = protoIndex.find(k); it != protoIndex.end()) return it->second;
        protoIndex[k] = -1;  // while it is made: a prototype that shows itself gives nothing there
        if (k < 0 || size_t(k) >= st.protos.size()) return -1;
        const usd::Prototype& src = st.protos[size_t(k)];
        UsdProto made;
        made.name = token(instance, "userProperties:block", src.name.rfind("Flattened_Prototype", 0) == 0 ? instance.name : src.name);
        State top;
        top.path = src.path;
        ++inProto;
        for (const Prim& kid : src.kids) walk(kid, top, made.pieces, 1);
        --inProto;
        if (made.pieces.empty()) return -1;
        r.protos.push_back(std::move(made));
        return protoIndex[k] = int(r.protos.size()) - 1;
    }

    void instancer(const Prim& p, const State& s, const State& up, std::vector<UsdPiece>& sink)
    {
        const Property* rel = p.prop("prototypes");
        const auto* which = numbers(p, "protoIndices");
        const auto* pos = numbers(p, "positions");
        if (!rel || rel->targets.empty() || !pos || pos->size() < 3) {
            ++r.failed["PointInstancer: it has no prototypes or no positions"];
            return;
        }
        const auto* orient = numbers(p, "orientations");
        if (!orient) orient = numbers(p, "orientationsf");
        const auto* scales = numbers(p, "scales");
        std::vector<int> protos(rel->targets.size(), -2);
        const size_t n = pos->size() / 3;
        const int group = n > 1 ? ++groups : 0;
        int made = 0;
        for (size_t i = 0; i < n; ++i) {
            if (made >= kInstancesOfOnePrim) {
                r.instancesLeftOut += int(n - i);
                break;
            }
            const size_t w = which && i < which->size() && (*which)[i] >= 0 ? size_t((*which)[i]) : 0;
            if (w >= protos.size()) continue;
            if (protos[w] == -2) {
                const std::string& path = rel->targets[w];
                if (const auto it = instancerProto.find(path); it != instancerProto.end()) {
                    protos[w] = it->second;
                } else {
                    protos[w] = -1;
                    if (const Prim* root = st.at(path)) {
                        UsdProto proto;
                        proto.name = root->name;
                        State top;
                        top.path = path.substr(0, path.rfind('/'));
                        ++inProto;
                        walk(*root, top, proto.pieces, 1);
                        --inProto;
                        if (!proto.pieces.empty()) {
                            r.protos.push_back(std::move(proto));
                            protos[w] = int(r.protos.size()) - 1;
                        }
                    } else if (std::find(r.missing.begin(), r.missing.end(), path) == r.missing.end()) {
                        r.missing.push_back(path);
                    }
                    instancerProto[path] = protos[w];
                }
            }
            if (protos[w] < 0) continue;
            ON_Xform m = ON_Xform::TranslationTransformation(ON_3dVector((*pos)[3 * i], (*pos)[3 * i + 1], (*pos)[3 * i + 2]));
            if (orient && 4 * (i + 1) <= orient->size()) {
                ON_Quaternion q((*orient)[4 * i], (*orient)[4 * i + 1], (*orient)[4 * i + 2], (*orient)[4 * i + 3]);
                ON_Xform rot;
                if (q.Unitize() && q.GetRotation(rot)) m = m * rot;
            }
            if (scales && 3 * (i + 1) <= scales->size()) m = m * ON_Xform::DiagonalTransformation((*scales)[3 * i], (*scales)[3 * i + 1], (*scales)[3 * i + 2]);
            UsdPiece pc;
            describe(pc, p, s, up);
            pc.type = "instance";
            pc.proto = protos[w];
            pc.xf = s.world * m;
            pc.group = group;
            sink.push_back(std::move(pc));
            ++made;
            if (inProto == 0) ++r.instances;
        }
    }

    void walk(const Prim& p, const State& up, std::vector<UsdPiece>& sink, int depth)
    {
        if (p.spec != "def" || depth > 400 || isLookType(p.type)) return;
        if (const Value* a = p.metaValue("active"); a && !a->isTrue()) {
            ++r.inactive;
            return;
        }
        const std::string purpose = token(p, "purpose", "");
        if (purpose == "guide" || purpose == "proxy") {
            ++r.guides;
            return;
        }
        State s = up;
        s.path = up.path + "/" + p.name;
        s.parent = &p;
        bool reset = false;
        const ON_Xform own = localXform(p, reset);
        s.world = reset ? own : up.world * own;
        if (token(p, "visibility", "") == "invisible") s.hidden = true;
        if (const std::string b = binding(p); !b.empty()) s.material = b;
        if (const Value* dc = val(p, "primvars:displayColor"); dc && dc->kind == Value::Kind::Numbers && dc->width == 3 && dc->numbers.size() >= 3) {
            bool same = true;
            for (size_t k = 3; same && k < dc->numbers.size(); ++k) same = dc->numbers[k] == dc->numbers[k % 3];
            if (same) s.display = colourOf(dc->numbers[0], dc->numbers[1], dc->numbers[2]);
        }
        if (const Value* proto = p.metaValue(usd::kPrototypeMeta)) {
            const int k = protoOf(int(proto->number), p);
            if (k < 0) return;
            UsdPiece pc;
            describe(pc, p, s, up);
            pc.type = "instance";
            pc.proto = k;
            pc.xf = s.world;
            sink.push_back(std::move(pc));
            if (inProto == 0) ++r.instances;
            return;
        }
        if (p.type == "PointInstancer") {
            instancer(p, s, up, sink);
            return;
        }
        if (isGeometryType(p.type)) {
            std::vector<std::unique_ptr<ON_Geometry>> made;
            std::string why;
            if (make(p, made, why) && !made.empty()) emit(p, s, up, made, sink);
            else ++r.failed[p.type + ": " + (why.empty() ? std::string("it could not be made") : why)];
        } else if (!isHolderType(p.type)) {
            ++r.skipped[p.type];
        }
        if (holdsSeveral(p)) s.groups.push_back(p.name);
        for (const Prim& k : p.kids)
            if (k.type != "GeomSubset") walk(k, s, sink, depth + 1);
    }
};

std::string firstLine(std::string s, size_t most)
{
    if (const size_t nl = s.find('\n'); nl != std::string::npos) s.resize(nl);
    while (!s.empty() && (s.back() == '\r' || s.back() == ' ')) s.pop_back();
    if (s.size() > most) s.resize(most);
    return s;
}

}  // namespace

bool isUsdFile(const std::string& path)
{
    const std::string p = lower(path);
    return endsWith(p, ".usd") || endsWith(p, ".usda") || endsWith(p, ".usdc") || endsWith(p, ".usdz");
}

UsdReadResult readUsdText(const std::string& text, const std::string& file, const UsdFiles& files)
{
    UsdReadResult r;
    usd::Stage stage;
    std::string error;
    if (!usd::composeStage(text, file, files, stage, error)) {
        r.why = error;
        r.needsTool = stage.needsTool;
        return r;
    }
    if (const Value* v = stage.metaValue("metersPerUnit"); v && v->kind == Value::Kind::Number && v->number > 0) r.metersPerUnit = v->number, r.unitSaid = true;
    if (const Value* v = stage.metaValue("upAxis"); v && (v->word() == "Y" || v->word() == "Z")) r.upAxis = v->word(), r.upSaid = true;
    // The USD tool's own note on a flattened file says nothing of who wrote it.
    if (const Value* v = stage.metaValue("doc"); v && !v->word().empty() && v->word().rfind("Generated from Composed Stage", 0) != 0) r.writtenBy = firstLine(v->word(), 60);
    if (const Value* v = stage.metaValue("customLayerData"); v && r.writtenBy.empty())
        if (const Value* c = v->entry("creator"); c && !c->word().empty()) r.writtenBy = firstLine(c->word(), 60);
    r.prims = stage.prims;
    r.layers = stage.layers;
    r.variantsChosen = stage.variantsChosen;
    r.variantsUnset = stage.variantsUnset;
    r.missing = stage.missing;
    r.notes = stage.notes;
    r.needsTool = stage.needsTool;  // a file it refers to could not be read here
    Reader reader(stage, r);
    reader.run();
    r.ok = true;
    return r;
}

namespace {
std::vector<std::string>& readFolders()
{
    static std::vector<std::string> folders;
    return folders;
}
// With / between the folders on every system: compared as text below.
std::string canonical(const std::string& path)
{
    std::error_code ec;
    const std::filesystem::path c = std::filesystem::weakly_canonical(std::filesystem::path(path), ec);
    return ec ? std::filesystem::path(path).lexically_normal().generic_string() : c.generic_string();
}
// Whether a file is in one of the folders reading is kept to (links followed first).
bool inReadFolders(const std::string& path)
{
    const std::string c = canonical(path);
    for (const std::string& f : readFolders()) {
        if (c == f || f == "/") return true;
        if (c.size() > f.size() && c.compare(0, f.size(), f) == 0 && (f.back() == '/' || c[f.size()] == '/')) return true;
    }
    return false;
}
}  // namespace

void setUsdReadFolders(const std::vector<std::string>& folders)
{
    readFolders().clear();
    for (const std::string& f : folders)
        if (!f.empty()) readFolders().push_back(canonical(f));
    // The whole machine given as a folder: no limit at all.
    for (const std::string& f : readFolders())
        if (f == "/") return readFolders().clear();
}
const std::vector<std::string>& usdReadFolders() { return readFolders(); }
bool readAllowedByFolders(const std::string& path) { return readFolders().empty() || inReadFolders(path); }

std::string usdConverter()
{
    if (const char* e = std::getenv("DNURBS_USDCAT"); e && *e) {
        if (std::string(e) == "none") return std::string();
        std::error_code ec;
        return std::filesystem::exists(std::filesystem::path(e), ec) ? std::string(e) : std::string();
    }
#ifdef _WIN32
    return std::string();
#else
    if (access("/usr/bin/usdcat", X_OK) == 0) return "/usr/bin/usdcat";
    if (const char* path = std::getenv("PATH")) {
        const std::string all = path;
        for (size_t from = 0; from <= all.size();) {
            const size_t to = std::min(all.find(':', from), all.size());
            if (to > from) {
                const std::string at = all.substr(from, to - from) + "/usdcat";
                if (access(at.c_str(), X_OK) == 0) return at;
            }
            from = to + 1;
        }
    }
    return std::string();
#endif
}

namespace {

bool readFile(const std::string& path, std::string& bytes)
{
    std::ifstream in(std::filesystem::path(path), std::ios::binary);
    if (!in) return false;
    bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

// The files of a .usdz package (a zip whose files are stored as they are). False when one is compressed.
bool unpack(const std::string& z, std::vector<std::pair<std::string, std::string>>& files)
{
    auto u16 = [&](size_t at) { return size_t(std::uint8_t(z[at])) | size_t(std::uint8_t(z[at + 1])) << 8; };
    auto u32 = [&](size_t at) { return u16(at) | u16(at + 2) << 16; };
    size_t at = 0;
    while (at + 30 <= z.size() && z.compare(at, 4, "PK\x03\x04", 4) == 0) {
        const size_t flags = u16(at + 6), method = u16(at + 8), size = u32(at + 18), nameLen = u16(at + 26), extraLen = u16(at + 28);
        const size_t data = at + 30 + nameLen + extraLen;
        if (method != 0 || (flags & 8) || data + size > z.size()) return false;
        files.emplace_back(z.substr(at + 30, nameLen), z.substr(data, size));
        at = data + size;
    }
    return !files.empty();
}

// The file as USD text through the USD tool, with a time limit: flattened (the tool follows every reference and gives
// one text), or this one layer alone as it is (the tool opens no other file).
bool throughTool(const std::string& tool, const std::string& path, bool whole, std::string& text, std::string& why)
{
#ifdef _WIN32
    (void)tool, (void)path, (void)text, (void)whole;
    why = "the USD tool is not run on Windows yet";
    return false;
#else
    static int serial = 0;
    std::error_code ec;
    const std::filesystem::path dir = std::filesystem::temp_directory_path(ec) / ("sophicfire_usd_" + std::to_string(getpid()) + "_" + std::to_string(++serial));
    std::filesystem::create_directories(dir, ec);
    const std::string outFile = (dir / "flat.usda").string(), errFile = (dir / "err.txt").string();
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 2, errFile.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    std::vector<std::string> args = {tool};
    if (whole) args.push_back("--flatten");
    args.insert(args.end(), {"-o", outFile, path});
    std::vector<char*> argv;
    for (std::string& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);
    pid_t pid = 0;
    const int rc = posix_spawn(&pid, tool.c_str(), &fa, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&fa);
    bool ok = false;
    if (rc != 0) {
        why = "it could not be started";
    } else {
        const auto t0 = std::chrono::steady_clock::now();
        const double limit = 180;
        int status = 0;
        for (;;) {
            const pid_t done = waitpid(pid, &status, WNOHANG);
            if (done == pid) break;
            if (done < 0 && errno != EINTR) {
                status = -1;
                break;
            }
            if (std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() > limit) {
                kill(pid, SIGKILL);
                while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
                }
                why = "it took more than " + num(limit) + " seconds";
                status = -2;
                break;
            }
            usleep(20000);
        }
        if (status == 0 || (status > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0)) {
            ok = readFile(outFile, text) && !text.empty();
            if (!ok) why = "it wrote nothing";
        } else if (why.empty()) {
            std::string said;
            readFile(errFile, said);
            // The tool's own words: its last line that says something.
            std::string last;
            for (size_t from = 0; from < said.size();) {
                const size_t to = std::min(said.find('\n', from), said.size());
                if (to > from) last = said.substr(from, to - from);
                from = to + 1;
            }
            why = last.empty() ? std::string("it ended with an error") : firstLine(last, 200);
        }
    }
    std::filesystem::remove_all(dir, ec);
    return ok;
#endif
}

// A binary layer held in memory (a file of a package) as USD text.
bool bytesThroughTool(const std::string& tool, const std::string& bytes, std::string& text, std::string& why)
{
#ifdef _WIN32
    (void)tool, (void)bytes, (void)text;
    why = "the USD tool is not run on Windows yet";
    return false;
#else
    static int serial = 0;
    std::error_code ec;
    const std::filesystem::path dir = std::filesystem::temp_directory_path(ec) / ("sophicfire_usdl_" + std::to_string(getpid()) + "_" + std::to_string(++serial));
    std::filesystem::create_directories(dir, ec);
    const std::string in = (dir / "layer.usdc").string();
    {
        std::ofstream out(std::filesystem::path(in), std::ios::binary);
        out.write(bytes.data(), std::streamsize(bytes.size()));
    }
    const bool ok = throughTool(tool, in, false, text, why);
    std::filesystem::remove_all(dir, ec);
    return ok;
#endif
}

int layerUnder(Document& doc, int parent, const std::string& name, std::map<std::pair<int, std::string>, int>& known, int* made)
{
    const auto key = std::make_pair(parent, lower(name));
    if (const auto it = known.find(key); it != known.end()) return it->second;
    int at = -1;
    const auto& layers = doc.layers();
    for (size_t i = 0; i < layers.size() && at < 0; ++i)
        if (layers[i].parent == parent && lower(layers[i].name) == key.second) at = int(i);
    if (at < 0) {
        Layer l;
        l.name = name;
        l.parent = parent;
        at = doc.addLayer(l);
        if (at >= 0 && made) ++*made;
    }
    known[key] = at;
    return at;
}

const char* unitWord(ON::LengthUnitSystem u)
{
    switch (u) {
    case ON::LengthUnitSystem::Millimeters: return "millimeters";
    case ON::LengthUnitSystem::Centimeters: return "centimeters";
    case ON::LengthUnitSystem::Meters: return "meters";
    case ON::LengthUnitSystem::Kilometers: return "kilometers";
    case ON::LengthUnitSystem::Inches: return "inches";
    case ON::LengthUnitSystem::Feet: return "feet";
    default: return "the model's units";
    }
}

std::string fileUnitWord(double metersPerUnit)
{
    auto near = [&](double v) { return std::fabs(metersPerUnit - v) <= 1e-9 * v; };
    if (near(1)) return "meters";
    if (near(0.01)) return "centimeters";
    if (near(0.001)) return "millimeters";
    if (near(0.0254)) return "inches";
    if (near(0.3048)) return "feet";
    if (near(1000)) return "kilometers";
    return "units of " + num(metersPerUnit) + " m";
}

std::string listOf(const std::map<std::string, int>& m, const char* sep = "; ")
{
    std::string s;
    for (const auto& [what, n] : m) s += (s.empty() ? "" : sep) + std::to_string(n) + " x " + what;
    return s;
}

}  // namespace

bool importUsd(Document& doc, const std::string& path, const ON_Xform& place, std::vector<ObjectId>& ids, std::string& report)
{
    if (!isUsdFile(path)) {
        report = "Not a USD (.usd, .usda, .usdc, .usdz) file: " + path;
        return false;
    }
    const std::string file = std::filesystem::path(path).filename().string();
    std::error_code ec;
    if (!std::filesystem::exists(std::filesystem::path(path), ec)) {
        report = "There is no file " + path + ".";
        return false;
    }
    if (std::filesystem::file_size(std::filesystem::path(path), ec) == 0) {
        report = file + " is empty (0 bytes). Nothing was imported.";
        return false;
    }
    const auto t0 = std::chrono::steady_clock::now();
    std::string bytes;
    if (!readFile(path, bytes)) {
        report = "Nothing was imported from " + file + ": it could not be opened.";
        return false;
    }
    UsdReadResult r;
    std::string via;
    // Reading kept to some folders (a headless Sophicfire started with --files): every layer is checked, and the USD
    // tool is given one layer at a time, never the whole file to follow by itself.
    const bool kept = !readFolders().empty();
    std::vector<std::string> outside;
    int packagesLeft = 0;
    if (kept && !inReadFolders(path)) {
        report = "Nothing was imported from " + file + ": it is outside the folders this Sophicfire reads files from.";
        return false;
    }
    // Text and binary are read here (core/UsdText.cpp, core/UsdCrate.cpp). The USD tool, where the computer has it, is
    // asked only for what these cannot read: a binary file of an old version, a package inside another file.
    std::vector<std::pair<std::string, std::string>> pack;
    std::string root = path;
    if (bytes.compare(0, 4, "PK\x03\x04", 4) == 0) {
        if (!unpack(bytes, pack)) {
            report = "Nothing was imported from " + file + ": it is not a .usdz package as USD asks for (its files must be stored, not compressed).";
            return false;
        }
        root = "usdz:/" + pack.front().first;
        bytes = pack.front().second;
    }
    if (!usd::isText(bytes) && !usd::isBinary(bytes)) {
        report = "Nothing was imported from " + file + ": " +
                 (pack.empty() ? std::string("it is not a USD file (it starts neither as USD text, #usda, nor as binary USD, nor as a .usdz package).") : std::string("the first file in the package is not a USD file."));
        return false;
    }
    const std::string tool = usdConverter();
    std::string toolWhy;
    bool toolUsed = false, convert = false;
    // A binary layer's bytes as text where the tool can make it so; else they are left as they are.
    auto asText = [&](std::string& data) {
        if (!convert || !usd::isBinary(data)) return;
        std::string text, why;
        if (bytesThroughTool(tool, data, text, why)) data = std::move(text), toolUsed = true;
        else if (toolWhy.empty()) toolWhy = why;
    };
    UsdFiles files;
    if (kept || !pack.empty()) {
        files = [&](const std::string& p, std::string& out) {
            if (p.rfind("usdz:/", 0) == 0) {
                for (const auto& [name, data] : pack)
                    if ("usdz:/" + name == p) return out = data, asText(out), true;
                return false;
            }
            if (!kept) return false;
            if (!inReadFolders(p)) {
                if (std::find(outside.begin(), outside.end(), p) == outside.end()) outside.push_back(p);
                return false;
            }
            if (!isUsdFile(p) || !readFile(p, out)) return false;
            if (out.compare(0, 4, "PK\x03\x04", 4) == 0) {  // a package inside another file: not opened here
                ++packagesLeft;
                return false;
            }
            asText(out);
            return true;
        };
    }
    if (usd::isBinary(bytes)) via = "binary";
    r = readUsdText(bytes, root, files);
    if (r.needsTool && !tool.empty()) {
        if (kept) {
            convert = true;
            outside.clear();
            packagesLeft = 0;
            asText(bytes);
            UsdReadResult again = readUsdText(bytes, root, files);
            if (toolUsed && again.ok) r = std::move(again), via = "binary, read through " + tool + " layer by layer";
        } else {
            std::string flat;
            if (throughTool(tool, path, true, flat, toolWhy)) {
                UsdReadResult again = readUsdText(flat, std::string());
                if (again.ok) r = std::move(again), via = "binary, read through " + tool;
            }
        }
    }
    bytes.clear();
    bytes.shrink_to_fit();
    if (!r.ok && r.needsTool) {
        report = "Nothing was imported from " + file + ": " + r.why +
                 (tool.empty() ? "; the USD tool usdcat, which might read it, was not found on this computer" : "; " + tool + " could not read it either" + (toolWhy.empty() ? std::string() : " (" + toolWhy + ")")) +
                 ". Export the file as .usda (USD text) from the program that wrote it.";
        return false;
    }
    if (!r.ok) {
        report = "Nothing was imported from " + file + ": " + (r.why.empty() ? std::string("it could not be read") : r.why) + ".";
        return false;
    }
    // Files the folders' limit kept out are said as that, not as missing.
    std::vector<std::string> keptOut;
    for (const std::string& p : outside) {
        const std::string name = std::filesystem::path(p).filename().string();
        keptOut.push_back(name);
        r.missing.erase(std::remove_if(r.missing.begin(), r.missing.end(), [&](const std::string& m) { return m == name || m == p || std::filesystem::path(m).filename().string() == name; }), r.missing.end());
    }
    auto notBroughtIn = [&]() {
        std::string s;
        if (!keptOut.empty()) {
            s += " Not read, outside the folders this Sophicfire reads files from: ";
            for (size_t k = 0; k < keptOut.size() && k < 6; ++k) s += (k ? ", " : "") + keptOut[k];
            if (keptOut.size() > 6) s += " and " + std::to_string(keptOut.size() - 6) + " more";
            s += ".";
        }
        if (packagesLeft > 0) s += " " + count(packagesLeft, "package (.usdz) that another file refers to was", "packages (.usdz) that other files refer to were") + " not opened.";
        if (!r.skipped.empty()) s += " Not brought in: " + listOf(r.skipped) + ".";
        if (!r.failed.empty()) s += " Could not be made: " + listOf(r.failed) + ".";
        if (!r.missing.empty()) {
            s += " Referred to but not there: ";
            for (size_t k = 0; k < r.missing.size() && k < 6; ++k) s += (k ? ", " : "") + r.missing[k];
            if (r.missing.size() > 6) s += " and " + std::to_string(r.missing.size() - 6) + " more";
            s += ".";
        }
        return s;
    };
    if (r.pieces.empty()) {
        report = "Nothing was imported from " + file + " (" + count(r.prims, "prim", "prims") + "): it holds no geometry that could be brought in." + notBroughtIn();
        return false;
    }

    const bool unitless = doc.units() == ON::LengthUnitSystem::None || doc.units() == ON::LengthUnitSystem::Unset;
    const double scale = unitless ? 1.0 : r.metersPerUnit * unitScale(ON::LengthUnitSystem::Meters, doc.units());
    ON_Xform C = ON_Xform::DiagonalTransformation(scale);
    if (r.upAxis == "Y") {  // (x, y, z) to (x, -z, y)
        ON_Xform up;
        up.Rotation(kPi / 2, ON_3dVector::XAxis, ON_3dPoint::Origin);
        C = up * C;
    }
    ON_Xform Cinv = C;
    Cinv.Invert();
    const ON_Xform top = place * C;

    // Blocks, the ones a block holds first.
    std::vector<ON_UUID> blockIds(r.protos.size(), ON_nil_uuid);
    std::vector<int> blockState(r.protos.size(), 0);  // 1 being made, 2 made, 3 empty
    int blocksMade = 0;
    std::function<bool(int)> makeBlock = [&](int k) -> bool {
        if (k < 0 || size_t(k) >= r.protos.size()) return false;
        if (blockState[size_t(k)] != 0) return blockState[size_t(k)] == 2;
        blockState[size_t(k)] = 1;
        BlockDefinition def;
        def.id = ON_CreateId();
        for (UsdPiece& pc : r.protos[size_t(k)].pieces) {
            BlockMember m;
            if (pc.proto >= 0) {
                if (!makeBlock(pc.proto)) continue;
                ON_InstanceRef ref;
                ref.m_instance_definition_uuid = blockIds[size_t(pc.proto)];
                ref.m_xform = C * pc.xf * Cinv;
                ref.m_bbox = blockBox(doc, ref.m_instance_definition_uuid, ref.m_xform);
                m.object.geometry = std::make_shared<ON_InstanceRef>(ref);
            } else {
                if (!pc.geometry || !put(*pc.geometry, C)) continue;
                m.object.geometry = std::shared_ptr<const ON_Geometry>(pc.geometry.release());
            }
            m.object.layer = doc.currentLayer();
            m.object.name = pc.name;
            m.object.color = pc.colour;
            m.colorByParent = pc.colour == ON_Color::UnsetColor;
            m.object.hidden = pc.hidden;
            def.members.push_back(std::move(m));
        }
        if (def.members.empty()) {
            blockState[size_t(k)] = 3;
            return false;
        }
        def.name = uniqueBlockName(doc, r.protos[size_t(k)].name.empty() ? std::string("USD block") : r.protos[size_t(k)].name);
        doc.setBlock(def);
        blockIds[size_t(k)] = def.id;
        blockState[size_t(k)] = 2;
        ++blocksMade;
        return true;
    };

    std::map<std::pair<int, std::string>, int> layers;
    std::set<int> layersUsed;
    std::map<int, std::vector<ObjectId>> byGroup;
    std::map<std::string, int> kinds;
    int layersMade = 0, refused = 0, coloured = 0, hidden = 0, materials = 0;
    ON_BoundingBox box;
    // Card UVMAT, batch 3: a material's image as a file on disk. Named on disk: used where it is (only inside the folders
    // reading is kept to). Inside a package ("usdz:/inner", or "/a/file.usdz[inner]" as the USD tool writes it): kept as a
    // file beside the imported file.
    ImportedImages keptImages(path);
    std::set<std::string> imageFiles;
    std::vector<std::string> imageNotes;
    int withImages = 0;
    std::map<std::string, std::vector<std::pair<std::string, std::string>>> packages;  // a package's files, read once
    std::map<std::string, std::string> imageDone;  // as named -> file ("" when it could not be kept)
    auto imageFile = [&](const std::string& named) -> std::string {
        if (named.empty()) return {};
        if (const auto it = imageDone.find(named); it != imageDone.end()) return it->second;
        auto note = [&](const std::string& s) {
            if (std::find(imageNotes.begin(), imageNotes.end(), s) == imageNotes.end()) imageNotes.push_back(s);
        };
        std::string package, inner, result;
        if (named.rfind("usdz:/", 0) == 0) package = path, inner = named.substr(6);
        else if (const size_t lb = named.rfind('['); lb != std::string::npos && named.back() == ']' && lb > 0) package = named.substr(0, lb), inner = named.substr(lb + 1, named.size() - lb - 2);
        const std::string shown = std::filesystem::path(package.empty() ? named : inner).filename().string();
        if (!package.empty()) {
            while (inner.rfind("./", 0) == 0) inner = inner.substr(2);
            if (!readAllowedByFolders(package)) note(shown + ": its package is outside the folders this Sophicfire reads files from");
            else {
                if (!packages.count(package)) {
                    std::string z;
                    std::vector<std::pair<std::string, std::string>> inside;
                    if (readFile(package, z) && z.compare(0, 4, "PK\x03\x04", 4) == 0) unpack(z, inside);
                    packages[package] = std::move(inside);
                }
                const std::string* data = nullptr;
                for (const auto& [n, d] : packages[package])
                    if (n == inner) data = &d;
                if (!data) note(shown + ": not in the package");
                else if (result = keptImages.keep(inner, *data); result.empty())
                    note(shown + ": " + (imageKind(*data).empty() ? "not a .png, .jpg or .webp image" : "it could not be written beside the file"));
            }
        } else {
            std::error_code fe;
            if (!readAllowedByFolders(named)) note(shown + ": outside the folders this Sophicfire reads files from");
            else if (!std::filesystem::is_regular_file(std::filesystem::path(named), fe)) note(shown + ": the file is not found");
            else result = named;
        }
        if (!result.empty()) imageFiles.insert(result);
        return imageDone[named] = result;
    };
    for (UsdPiece& pc : r.pieces) {
        int layer = -1;
        for (const std::string& g : pc.groups) layer = layerUnder(doc, layer, g, layers, &layersMade);
        ObjectId id = 0;
        ON_BoundingBox pb;
        const char* kind = "";
        if (pc.proto >= 0) {
            if (!makeBlock(pc.proto)) {
                ++refused;
                continue;
            }
            const ON_Xform xf = top * pc.xf * Cinv;
            id = addInstance(doc, blockIds[size_t(pc.proto)], xf, layer);
            pb = blockBox(doc, blockIds[size_t(pc.proto)], xf);
            kind = "block instance";
        } else {
            if (!pc.geometry || !put(*pc.geometry, top)) {
                ++refused;
                continue;
            }
            id = doc.add(*pc.geometry, layer);
            pb = pc.geometry->BoundingBox();
            kind = ON_SubD::Cast(pc.geometry.get()) ? "SubD" : ON_Mesh::Cast(pc.geometry.get()) ? "mesh" : ON_Curve::Cast(pc.geometry.get()) ? "curve" : ON_PointCloud::Cast(pc.geometry.get()) ? "point cloud" : "";
            if (const auto* b = ON_Brep::Cast(pc.geometry.get())) kind = b->IsSolid() ? "solid" : "surface";
        }
        if (!id) {
            ++refused;
            continue;
        }
        ++kinds[kind];
        if (const Object* o = doc.find(id)) layersUsed.insert(o->layer);
        if (!pc.name.empty()) doc.setObjectName(id, pc.name);
        if (pc.colour != ON_Color::UnsetColor) doc.setObjectColor(id, pc.colour), ++coloured;
        std::vector<std::pair<std::string, std::string>> strings;
        strings.emplace_back("usd_path", pc.path);
        if (!pc.material.empty()) {
            strings.emplace_back("usd_material", pc.material);
            ++materials;
            // As the exporters read them back from an object's user text.
            if (pc.metallic > 0) strings.emplace_back("Metallic", num(pc.metallic));
            if (pc.roughness >= 0 && std::fabs(pc.roughness - 0.5) > 1e-6) strings.emplace_back("Roughness", num(pc.roughness));
            if (pc.opacity >= 0 && pc.opacity < 1) strings.emplace_back("Opacity", num(pc.opacity));
        }
        for (auto& kv : pc.strings)
            if (std::none_of(strings.begin(), strings.end(), [&](const auto& e) { return e.first == kv.first; })) strings.push_back(std::move(kv));
        doc.setObjectUserStrings(id, std::move(strings));
        // Card UVMAT, batch 3: the material's images, as the Materials panel writes them.
        if (!pc.map.empty() || !pc.normalMap.empty() || !pc.roughnessMap.empty() || !pc.aoMap.empty()) {
            ImportedMaterial im;
            im.name = pc.material;
            im.map = imageFile(pc.map), im.normalMap = imageFile(pc.normalMap), im.roughnessMap = imageFile(pc.roughnessMap), im.aoMap = imageFile(pc.aoMap);
            im.roughnessPacked = pc.roughnessPacked, im.cutout = pc.cutout;
            if (im.hasImages()) {
                // Under a colour image the colour is what multiplies it (the texture's scale; none: white).
                im.colour = !im.map.empty() ? (pc.imageTint != ON_Color::UnsetColor ? pc.imageTint : ON_Color(255, 255, 255)) : pc.colour;
                im.metallic = pc.metallic, im.roughness = pc.roughness, im.opacity = pc.opacity;
                // A roughness image stands for the value: the input is connected, so the file says no number (1 x the image).
                if (!im.roughnessMap.empty() && im.roughness < 0) im.roughness = 1;
                applyImportedMaterial(doc, id, im);
                ++withImages;
            }
        }
        if (pc.hidden) doc.setState(id, true, false), ++hidden;
        if (pc.group > 0) byGroup[pc.group].push_back(id);
        if (pb.IsValid()) box.Union(pb);
        ids.push_back(id);
    }
    if (ids.empty()) {
        report = "Nothing was imported from " + file + ": none of its " + std::to_string(r.pieces.size()) + " pieces is a valid object here." + notBroughtIn();
        return false;
    }
    for (const auto& [group, list] : byGroup) {
        if (list.size() < 2) continue;
        const Object* first = doc.find(list[0]);
        const GroupRef g{doc.newGroupId(), first ? first->name : std::string()};
        for (ObjectId id : list) doc.setGroups(id, {g});
    }
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    static const std::pair<const char*, const char*> words[] = {{"mesh", "meshes"},       {"SubD", "SubD objects"}, {"solid", "solids"},
                                                                {"surface", "surfaces"}, {"curve", "curves"},      {"point cloud", "point clouds"},
                                                                {"block instance", "block instances"}};
    std::string what;
    for (const auto& [one, many] : words)
        if (const auto it = kinds.find(one); it != kinds.end()) what += (what.empty() ? "" : ", ") + count(it->second, one, many);
    std::string head = "USD";
    if (!r.writtenBy.empty()) head += ", " + r.writtenBy;
    if (!via.empty()) head += "; " + via;
    if (r.layers > 1) head += "; " + std::to_string(r.layers) + " files";
    report = "Imported " + count((long long)ids.size(), "object", "objects") + " from " + file + " (" + head + "): " + what + ".";
    if (blocksMade) {
        long long inside = 0;
        for (size_t k = 0; k < r.protos.size(); ++k)
            if (blockState[k] == 2) inside += (long long)r.protos[k].pieces.size();
        report += " " + count(blocksMade, "block", "blocks") + " made (" + count(inside, "object", "objects") + " inside).";
    }
    if (box.IsValid()) {
        const ON_3dVector d = box.Diagonal();
        report += " Size " + num(d.x) + " x " + num(d.y) + " x " + num(d.z) + ", from (" + num(box.m_min.x) + ", " + num(box.m_min.y) + ", " + num(box.m_min.z) + ") to (" + num(box.m_max.x) +
                  ", " + num(box.m_max.y) + ", " + num(box.m_max.z) + ").";
    }
    report += r.unitSaid ? " The file is in " + fileUnitWord(r.metersPerUnit) : " The file does not say its unit: USD's own, centimeters, was taken";
    if (unitless) report += " (the model has no unit: nothing was scaled)";
    else if (std::fabs(scale - 1) > 1e-12) report += ", scaled by " + num(scale) + " into " + unitWord(doc.units());
    report += r.upAxis == "Y" ? std::string(r.upSaid ? "; Y is up in it" : "; it does not say which way is up (USD's own: Y)") + ", turned Z up." : std::string("; Z is up.");
    if (!layersUsed.empty() && (layersMade > 0 || layersUsed.size() > 1))
        report += " On " + count((long long)layersUsed.size(), "layer", "layers") + (layersMade ? " (" + std::to_string(layersMade) + " new, from the file's groups)" : std::string()) + ".";
    if (coloured) report += " " + count(coloured, "object has", "objects have") + " the colour of the file's material or display colour.";
    if (materials) report += " Material names are in user text usd_material; every object's place in the file in usd_path.";
    if (r.subds) report += " " + count(r.subds, "mesh the file says is a subdivision cage came in as a SubD", "meshes the file says are subdivision cages came in as SubD") + ".";
    if (r.subdAsMesh)
        report += " " + count(r.subdAsMesh, "subdivision cage", "subdivision cages") + " came in as a mesh (more than " + std::to_string(kSubdFaces) + " faces, more than " +
                  std::to_string(kSubdTotal) + " in all, or not a valid SubD): ToSubD turns one.";
    if (r.softCreases) report += " " + count(r.softCreases, "crease weaker than full", "creases weaker than full") + " came in as full creases.";
    if (r.ngons) report += " " + count(r.ngons, "face of more than four sides was", "faces of more than four sides were") + " cut into triangles.";
    if (hidden) report += " " + count(hidden, "object is", "objects are") + " invisible in the file and came in hidden.";
    if (r.animated) report += " " + count(r.animated, "value changes", "values change") + " over time in the file: read at the default (else the first) value.";
    if (r.variantsChosen) report += " " + count(r.variantsChosen, "variant", "variants") + " used as the file chooses.";
    if (r.variantsUnset) report += " " + count(r.variantsUnset, "variant set has", "variant sets have") + " no choice in the file: none of their variants was used.";
    if (r.faceMaterials) report += " " + count(r.faceMaterials, "mesh has", "meshes have") + " materials by face: the mesh's own was used.";
    if (r.textured && !withImages) report += " " + count(r.textured, "material takes its colour", "materials take their colour") + " from a texture: no colour was brought in for them.";
    if (withImages) {
        report += " " + count(int(imageFiles.size()), "image", "images") + " of the materials kept on " + count(withImages, "object", "objects");
        if (!keptImages.folder().empty()) report += " (" + keptImages.said("package") + ")";
        report += ": the render window shows them and an export writes them out again.";
    }
    for (size_t i = 0; i < imageNotes.size(); ++i) report += (i ? "; " : " Images not kept: ") + imageNotes[i] + (i + 1 == imageNotes.size() ? "." : "");
    if (r.trimmed) report += " " + count(r.trimmed, "surface's", "surfaces'") + " trim curves were not read: whole surfaces.";
    if (r.guides) report += " " + count(r.guides, "guide or proxy prim", "guide or proxy prims") + " left out.";
    if (r.inactive) report += " " + count(r.inactive, "prim", "prims") + " switched off in the file left out.";
    if (r.instancesLeftOut) report += " " + count(r.instancesLeftOut, "instance", "instances") + " left out (at most " + std::to_string(kInstancesOfOnePrim) + " of one point instancer).";
    if (refused) report += " " + count(refused, "piece is not a valid object here and was", "pieces are not valid objects here and were") + " left out.";
    report += notBroughtIn();
    for (const std::string& n : r.notes) report += " " + n + ".";
    if (took > 1) report += " Took " + num(took, 3) + " s.";
    return true;
}

}  // namespace dn
