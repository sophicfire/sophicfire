// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 23, plugins card (docs/commands/plugins.md): a plugin command's run: the python3 process, its private channel
// and the plugin API's calls.
#include "core/PluginRun.h"
#include "core/FullPath.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#define DN_WINPOSIX_NAMES
#include "core/WinPosix.h"
#ifndef _WIN32
#include <spawn.h>
#endif

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Plugins.h"
#include "core/PointInput.h"
#include "core/ToolsFiles.h"
#include "core/Tr.h"
#include "core/nodes/ScriptNode.h"

#ifndef _WIN32
extern char** environ;
#endif

namespace dn::plugins {

namespace fs = std::filesystem;
using json::Value;

namespace {

std::string& helperDir()
{
    static std::string s;
    return s;
}
std::string& versionText()
{
    static std::string s = DNURBS_APP_VERSION;  // card RELEASE: project() in CMakeLists.txt
    return s;
}
std::function<bool(const std::string&, const std::string&)>& confirmFn()
{
    static std::function<bool(const std::string&, const std::string&)> f;
    return f;
}

// Starts the script: imports the helper from its folder, then runs the plugin's script as __main__.
const char* kBootstrap =
    "import os, sys, runpy\n"
    "h, d, s = sys.argv[1:4]\n"
    "os.chdir(d)\n"
    "sys.path[:0] = [h, d]\n"
    "import dnurbs_plugin\n"
    "dnurbs_plugin._start()\n"
    "sys.argv = [s] + sys.argv[4:]\n"
    "runpy.run_path(s, run_name='__main__')\n";

// ---- small JSON helpers
Value num(double v) { return Value::number(v); }
Value str(std::string s) { return Value::string(std::move(s)); }
Value triple(const ON_3dPoint& p)
{
    Value a = Value::array();
    a.push(num(p.x));
    a.push(num(p.y));
    a.push(num(p.z));
    return a;
}
std::optional<ON_3dPoint> pointOf(const Value* v)
{
    if (!v || !v->isArray() || v->items.size() < 2 || v->items.size() > 3) return std::nullopt;
    for (const Value& x : v->items)
        if (!x.isNumber() || !std::isfinite(x.n)) return std::nullopt;
    return ON_3dPoint(v->items[0].n, v->items[1].n, v->items.size() > 2 ? v->items[2].n : 0.0);
}
bool pointsOf(const Value* v, std::vector<ON_3dPoint>& out)
{
    if (!v || !v->isArray()) return false;
    for (const Value& p : v->items) {
        const auto q = pointOf(&p);
        if (!q) return false;
        out.push_back(*q);
    }
    return true;
}
std::vector<double> numbersOf(const Value* v)
{
    std::vector<double> out;
    if (v && v->isArray())
        for (const Value& x : v->items)
            if (x.isNumber()) out.push_back(x.n);
    return out;
}

// ---- base64 (3dm bytes)
const char* kB64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
std::string toBase64(const unsigned char* d, size_t n)
{
    std::string out;
    out.reserve((n + 2) / 3 * 4);
    for (size_t i = 0; i < n; i += 3) {
        const unsigned v = (unsigned(d[i]) << 16) | (i + 1 < n ? unsigned(d[i + 1]) << 8 : 0u) | (i + 2 < n ? unsigned(d[i + 2]) : 0u);
        out += kB64[(v >> 18) & 63];
        out += kB64[(v >> 12) & 63];
        out += i + 1 < n ? kB64[(v >> 6) & 63] : '=';
        out += i + 2 < n ? kB64[v & 63] : '=';
    }
    return out;
}
std::optional<std::string> fromBase64(const std::string& s)
{
    std::string out;
    unsigned v = 0;
    int bits = 0;
    for (char c : s) {
        if (c == '=' || c == '\n' || c == '\r' || c == ' ') continue;
        const char* at = std::strchr(kB64, c);
        if (!at || !c) return std::nullopt;
        v = (v << 6) | unsigned(at - kB64);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += char((v >> bits) & 0xff);
        }
    }
    return out;
}

// A clamped knot vector for `count` points of degree `degree` (openNURBS's count: order + count - 2).
void clampedKnots(ON_NurbsCurve& c) { c.MakeClampedUniformKnotVector(); }

bool setKnots(int order, int count, const std::vector<double>& k, double* knots)
{
    const int need = order + count - 2;
    if (int(k.size()) == need + 2) {  // with the two end knots openNURBS leaves out
        std::copy(k.begin() + 1, k.end() - 1, knots);
        return true;
    }
    if (int(k.size()) != need) return false;
    std::copy(k.begin(), k.end(), knots);
    return true;
}

std::string geometryBytes(const ON_Geometry& g)
{
    ON_Write3dmBufferArchive a(0, 0, 70, ON::Version());
    if (!a.WriteObject(&g)) return {};
    return toBase64(static_cast<const unsigned char*>(a.Buffer()), a.SizeOfArchive());
}

}  // namespace

void setHelperFolder(const std::string& folder) { helperDir() = folder; }
std::string helperFolder() { return helperDir(); }
void setDnurbsVersion(const std::string& version) { versionText() = version; }
std::string dnurbsVersion() { return versionText(); }
void setConfirm(std::function<bool(const std::string&, const std::string&)> ask) { confirmFn() = std::move(ask); }

std::string kindWord(const ON_Geometry& g)
{
    if (ON_Point::Cast(&g)) return "point";
    if (ON_PointCloud::Cast(&g)) return "points";
    if (ON_Curve::Cast(&g)) return "curve";
    if (const ON_Brep* b = ON_Brep::Cast(&g)) return b->m_F.Count() == 1 ? "surface" : "polysurface";
    if (const ON_Extrusion* e = ON_Extrusion::Cast(&g)) return e->IsCapped() ? "polysurface" : "surface";
    if (ON_Surface::Cast(&g)) return "surface";
    if (ON_Mesh::Cast(&g)) return "mesh";
    if (ON_SubD::Cast(&g)) return "subd";
    if (ON_Annotation::Cast(&g) || ON_TextDot::Cast(&g) || ON_Hatch::Cast(&g)) return "annotation";
    return "other";
}

std::unique_ptr<ON_Geometry> geometryFromJson(const Value& v, std::string* why)
{
    auto fail = [&](const std::string& w) {
        if (why) *why = w;
        return std::unique_ptr<ON_Geometry>();
    };
    if (!v.isObject()) return fail(tr("A geometry is a JSON object with a \"type\"."));
    const std::string type = v.str("type");
    if (type == "point") {
        const auto p = pointOf(v.get("point"));
        if (!p) return fail(tr("A point needs \"point\": [x, y, z]."));
        return std::make_unique<ON_Point>(*p);
    }
    if (type == "points") {
        std::vector<ON_3dPoint> pts;
        if (!pointsOf(v.get("points"), pts) || pts.empty()) return fail(tr("Points need \"points\": a list of [x, y, z]."));
        auto pc = std::make_unique<ON_PointCloud>(int(pts.size()));
        for (const auto& p : pts) pc->AppendPoint(p);
        return pc;
    }
    if (type == "line") {
        const auto a = pointOf(v.get("from")), b = pointOf(v.get("to"));
        if (!a || !b || a->DistanceTo(*b) <= ON_ZERO_TOLERANCE) return fail(tr("A line needs \"from\" and \"to\", two different points."));
        return std::make_unique<ON_LineCurve>(*a, *b);
    }
    if (type == "polyline") {
        std::vector<ON_3dPoint> pts;
        if (!pointsOf(v.get("points"), pts) || pts.size() < 2) return fail(tr("A polyline needs \"points\": two or more [x, y, z]."));
        ON_Polyline pl;
        for (const auto& p : pts) pl.Append(p);
        if (v.flag("closed") && pl[0].DistanceTo(*pl.Last()) > ON_ZERO_TOLERANCE) pl.Append(pl[0]);
        return std::make_unique<ON_PolylineCurve>(pl);
    }
    if (type == "circle") {
        const auto c = pointOf(v.get("center"));
        const double r = v.num("radius", -1);
        ON_3dVector n = ON_3dVector::ZAxis;
        if (const auto nn = pointOf(v.get("normal"))) n = ON_3dVector(nn->x, nn->y, nn->z);
        if (!c || !(r > 0) || !n.Unitize()) return fail(tr("A circle needs \"center\", a \"radius\" above 0 and, if given, a \"normal\"."));
        return std::make_unique<ON_ArcCurve>(ON_Circle(ON_Plane(*c, n), r));
    }
    if (type == "curve") {
        std::vector<ON_3dPoint> pts;
        const int degree = int(v.num("degree", 3));
        if (!pointsOf(v.get("points"), pts) || pts.size() < 2) return fail(tr("A curve needs \"points\": its control points."));
        if (degree < 1 || degree > 11 || int(pts.size()) < degree + 1)
            return fail(tr("A curve of degree %1 needs at least %2 control points.", degree, degree + 1));
        const std::vector<double> w = numbersOf(v.get("weights")), k = numbersOf(v.get("knots"));
        const bool rational = !w.empty();
        if (rational && w.size() != pts.size()) return fail(tr("A curve's \"weights\" need one number per control point."));
        auto c = std::make_unique<ON_NurbsCurve>(3, rational, degree + 1, int(pts.size()));
        for (int i = 0; i < int(pts.size()); ++i) {
            if (rational) c->SetCV(i, ON_4dPoint(pts[i].x * w[i], pts[i].y * w[i], pts[i].z * w[i], w[i]));
            else c->SetCV(i, pts[i]);
        }
        if (k.empty()) clampedKnots(*c);
        else if (!setKnots(degree + 1, int(pts.size()), k, c->m_knot))
            return fail(tr("A curve's \"knots\" need %1 numbers.", degree + int(pts.size()) - 1));
        if (!c->IsValid()) return fail(tr("The curve is not valid (check its knots and weights)."));
        return c;
    }
    if (type == "surface") {
        const std::vector<double> deg = numbersOf(v.get("degree")), cnt = numbersOf(v.get("count"));
        std::vector<ON_3dPoint> pts;
        if (deg.size() != 2 || cnt.size() != 2 || !pointsOf(v.get("points"), pts))
            return fail(tr("A surface needs \"degree\": [u, v], \"count\": [u, v] and \"points\" (u rows of v points)."));
        const int du = int(deg[0]), dv = int(deg[1]), nu = int(cnt[0]), nv = int(cnt[1]);
        if (du < 1 || dv < 1 || nu < du + 1 || nv < dv + 1 || int(pts.size()) != nu * nv)
            return fail(tr("A surface's points must be count u × count v, each count above its degree."));
        const std::vector<double> w = numbersOf(v.get("weights"));
        const bool rational = !w.empty();
        if (rational && w.size() != pts.size()) return fail(tr("A surface's \"weights\" need one number per control point."));
        ON_NurbsSurface s(3, rational, du + 1, dv + 1, nu, nv);
        for (int i = 0; i < nu; ++i)
            for (int j = 0; j < nv; ++j) {
                const size_t at = size_t(i * nv + j);
                if (rational) s.SetCV(i, j, ON_4dPoint(pts[at].x * w[at], pts[at].y * w[at], pts[at].z * w[at], w[at]));
                else s.SetCV(i, j, pts[at]);
            }
        const std::vector<double> ku = numbersOf(v.get("knots_u")), kv = numbersOf(v.get("knots_v"));
        if (ku.empty()) s.MakeClampedUniformKnotVector(0);
        else if (!setKnots(du + 1, nu, ku, s.m_knot[0])) return fail(tr("A surface's \"knots_u\" have the wrong count."));
        if (kv.empty()) s.MakeClampedUniformKnotVector(1);
        else if (!setKnots(dv + 1, nv, kv, s.m_knot[1])) return fail(tr("A surface's \"knots_v\" have the wrong count."));
        if (!s.IsValid()) return fail(tr("The surface is not valid (check its knots and weights)."));
        auto b = std::make_unique<ON_Brep>();
        ON_NurbsSurface* ns = new ON_NurbsSurface(s);
        if (!b->Create(ns)) {
            delete ns;
            return fail(tr("The surface could not be made."));
        }
        return b;
    }
    if (type == "mesh") {
        std::vector<ON_3dPoint> vs;
        const Value* faces = v.get("faces");
        if (!pointsOf(v.get("vertices"), vs) || vs.size() < 3 || !faces || !faces->isArray() || faces->items.empty())
            return fail(tr("A mesh needs \"vertices\" (a list of [x, y, z]) and \"faces\" (lists of 3 or 4 vertex indices)."));
        auto m = std::make_unique<ON_Mesh>(int(faces->items.size()), int(vs.size()), false, false);
        for (const auto& p : vs) m->m_V.Append(ON_3fPoint(p));
        for (const Value& f : faces->items) {
            const std::vector<double> ix = numbersOf(&f);
            if (ix.size() != 3 && ix.size() != 4) return fail(tr("A mesh face has 3 or 4 vertex indices."));
            for (double i : ix)
                if (i < 0 || i >= double(vs.size()) || i != std::floor(i)) return fail(tr("A mesh face names a vertex that is not there."));
            if (ix.size() == 3) m->SetTriangle(m->m_F.Count(), int(ix[0]), int(ix[1]), int(ix[2]));
            else m->SetQuad(m->m_F.Count(), int(ix[0]), int(ix[1]), int(ix[2]), int(ix[3]));
        }
        m->ComputeVertexNormals();
        m->Compact();
        if (!m->IsValid()) return fail(tr("The mesh is not valid."));
        return m;
    }
    if (type == "3dm") {
        const auto bytes = fromBase64(v.str("data"));
        if (!bytes || bytes->empty()) return fail(tr("\"3dm\" geometry needs \"data\": openNURBS bytes in base64."));
        ON_Read3dmBufferArchive a(bytes->size(), bytes->data(), false, 70, ON::Version());
        ON_Object* obj = nullptr;
        if (!a.ReadObject(&obj) || !obj) return fail(tr("The 3dm bytes could not be read."));
        std::unique_ptr<ON_Object> own(obj);
        ON_Geometry* g = ON_Geometry::Cast(obj);
        if (!g) return fail(tr("The 3dm bytes are not geometry."));
        own.release();
        return std::unique_ptr<ON_Geometry>(g);
    }
    return fail(tr("Unknown geometry type \"%1\".", type));
}

Value geometryToJson(const ON_Geometry& g)
{
    Value o = Value::object();
    if (const ON_Point* p = ON_Point::Cast(&g)) {
        o.set("type", str("point"));
        o.set("point", triple(p->point));
        return o;
    }
    if (const ON_PointCloud* pc = ON_PointCloud::Cast(&g)) {
        o.set("type", str("points"));
        Value a = Value::array();
        for (int i = 0; i < pc->m_P.Count(); ++i) a.push(triple(pc->m_P[i]));
        o.set("points", a);
        return o;
    }
    if (const ON_LineCurve* l = ON_LineCurve::Cast(&g)) {
        o.set("type", str("line"));
        o.set("from", triple(l->m_line.from));
        o.set("to", triple(l->m_line.to));
        return o;
    }
    if (const ON_PolylineCurve* pl = ON_PolylineCurve::Cast(&g)) {
        o.set("type", str("polyline"));
        Value a = Value::array();
        for (int i = 0; i < pl->m_pline.Count(); ++i) a.push(triple(pl->m_pline[i]));
        o.set("points", a);
        o.set("closed", Value::boolean(pl->IsClosed()));
        return o;
    }
    if (const ON_ArcCurve* ac = ON_ArcCurve::Cast(&g); ac && ac->IsCircle()) {
        o.set("type", str("circle"));
        o.set("center", triple(ac->m_arc.Center()));
        o.set("radius", num(ac->m_arc.Radius()));
        o.set("normal", triple(ON_3dPoint(ac->m_arc.Normal())));
        return o;
    }
    auto curveJson = [&](const ON_NurbsCurve& c) {
        o.set("type", str("curve"));
        o.set("degree", num(c.Degree()));
        Value pts = Value::array(), w = Value::array(), k = Value::array();
        for (int i = 0; i < c.CVCount(); ++i) {
            ON_3dPoint p;
            c.GetCV(i, p);
            pts.push(triple(p));
            w.push(num(c.Weight(i)));
        }
        for (int i = 0; i < c.KnotCount(); ++i) k.push(num(c.Knot(i)));
        o.set("points", pts);
        if (c.IsRational()) o.set("weights", w);
        o.set("knots", k);
    };
    if (const ON_Curve* c = ON_Curve::Cast(&g)) {
        ON_NurbsCurve nc;
        if (c->GetNurbForm(nc)) {
            curveJson(nc);
            return o;
        }
    }
    if (const ON_Brep* b = ON_Brep::Cast(&g); b && b->m_F.Count() == 1 && b->FaceIsSurface(0)) {
        ON_NurbsSurface s;
        if (b->m_F[0].GetNurbForm(s)) {
            o.set("type", str("surface"));
            Value deg = Value::array(), cnt = Value::array(), pts = Value::array(), w = Value::array(), ku = Value::array(),
                  kv = Value::array();
            deg.push(num(s.Degree(0)));
            deg.push(num(s.Degree(1)));
            cnt.push(num(s.CVCount(0)));
            cnt.push(num(s.CVCount(1)));
            for (int i = 0; i < s.CVCount(0); ++i)
                for (int j = 0; j < s.CVCount(1); ++j) {
                    ON_3dPoint p;
                    s.GetCV(i, j, p);
                    pts.push(triple(p));
                    w.push(num(s.Weight(i, j)));
                }
            for (int i = 0; i < s.KnotCount(0); ++i) ku.push(num(s.Knot(0, i)));
            for (int i = 0; i < s.KnotCount(1); ++i) kv.push(num(s.Knot(1, i)));
            o.set("degree", deg);
            o.set("count", cnt);
            o.set("points", pts);
            if (s.IsRational()) o.set("weights", w);
            o.set("knots_u", ku);
            o.set("knots_v", kv);
            return o;
        }
    }
    if (const ON_Mesh* m = ON_Mesh::Cast(&g)) {
        o.set("type", str("mesh"));
        Value vs = Value::array(), fs = Value::array();
        for (int i = 0; i < m->m_V.Count(); ++i) vs.push(triple(ON_3dPoint(m->m_V[i])));
        for (int i = 0; i < m->m_F.Count(); ++i) {
            const ON_MeshFace& f = m->m_F[i];
            Value face = Value::array();
            for (int k = 0; k < (f.IsTriangle() ? 3 : 4); ++k) face.push(num(f.vi[k]));
            fs.push(face);
        }
        o.set("vertices", vs);
        o.set("faces", fs);
        return o;
    }
    o.set("type", str("3dm"));
    o.set("kind", str(kindWord(g)));
    o.set("data", str(geometryBytes(g)));
    return o;
}

namespace {

// ---------------------------------------------------------------- the run

class PluginRun : public Command {
public:
    explicit PluginRun(std::string name) : m_name(std::move(name)) {}
    ~PluginRun() override { stopProcess(); }

    const char* name() const override { return m_name.c_str(); }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        const PluginCommand* pc = nullptr;
        const Plugin* p = pluginOfCommand(m_name, &pc);
        Step st;
        st.state = Step::State::Cancelled;
        if (!p || !pc) {
            st.message = tr("%1: its plugin is no longer installed.", m_name);
            return st;
        }
        if (!p->enabled) {
            st.message = tr("%1: the plugin %2 is turned off (Plugin Manager).", m_name, p->manifest.name);
            return st;
        }
        m_plugin = p->manifest.name;
        m_tier = p->manifest.tier;
        m_label = pc->label.empty() ? m_name : pc->label;
        const std::string python = nodes::pythonExecutable();
        if (python.empty()) {
            st.message = tr("%1: python3 was not found; set it in the Script Editor's settings.", m_name);
            return st;
        }
        if (helperDir().empty() || !fs::exists(fs::path(helperDir()) / "dnurbs_plugin.py")) {
            st.message = tr("%1: the plugin helper module dnurbs_plugin.py is missing.", m_name);
            return st;
        }
        std::string why;
        if (!spawn(python, p->folder, (fs::path(p->folder) / pc->script).string(), p->manifest, args, why)) {
            st.message = tr("%1: %2", m_name, why);
            return st;
        }
        (void)ctx;
        return running();
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            stopProcess();
            Step st;
            st.state = Step::State::Cancelled;
            st.message = tr("%1: stopped; nothing it did is kept.", m_name);
            return st;
        }
        if (!m_ask) {  // the script is working: what is typed now answers its next question (a macro's words)
            if (in.kind == Input::Kind::Text || in.kind == Input::Kind::Enter || in.kind == Input::Kind::Point) m_queue.push_back(in);
            return running();
        }
        if (auto again = answer(ctx, in)) return *again;
        return serveNow(ctx);
    }

    // Answers the question asked with the user's input; a step when it asks again (the input did not fit).
    std::optional<Step> answer(CommandContext& ctx, const Input& in)
    {
        const Ask ask = *m_ask;
        Value r = Value::object();
        if (ask.kind == "point") {
            std::optional<ON_3dPoint> p;
            if (in.kind == Input::Kind::Point) p = in.point;
            else if (in.kind == Input::Kind::Text) {
                p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
                if (!p) return askAgain(tr("Type a point as x,y,z (or x,y), or pick one."));
            } else if (in.kind == Input::Kind::Enter) {
                if (ask.def.isArray()) p = pointOf(&ask.def);
            } else {
                return askAgain({});
            }
            if (p) ctx.lastPoint = *p;
            r.set("point", p ? triple(*p) : Value());
        } else if (ask.kind == "number") {
            std::optional<double> n;
            if (in.kind == Input::Kind::Text) {
                n = parseNumber(in.text);
                if (!n) return askAgain(tr("Type a number."));
            } else if (in.kind == Input::Kind::Enter) {
                if (ask.def.isNumber()) n = ask.def.n;
            } else {
                return askAgain({});
            }
            if (n) {
                if (ask.integer && *n != std::floor(*n)) return askAgain(tr("Type a whole number."));
                if (ask.min && *n < *ask.min) return askAgain(tr("The number must be at least %1.", fmt(*ask.min)));
                if (ask.max && *n > *ask.max) return askAgain(tr("The number must be at most %1.", fmt(*ask.max)));
            }
            r.set("number", n ? num(*n) : Value());
        } else if (ask.kind == "text") {
            if (in.kind == Input::Kind::Text) r.set("text", str(in.text));
            else if (in.kind == Input::Kind::Enter) r.set("text", ask.def.isString() ? ask.def : Value());
            else return askAgain({});
        } else if (ask.kind == "objects") {
            if (in.kind != Input::Kind::Enter && in.kind != Input::Kind::Curve) return askAgain({});
            if (in.kind == Input::Kind::Curve && in.object) ctx.doc.select(ObjectId(in.object));
            const Value ids = selectedIds(ctx.doc, ask.kinds);
            if (ids.items.empty() && ask.required) return askAgain(tr("Select objects, then press Enter."));
            if (!ask.many && ids.items.size() > 1) return askAgain(tr("Select one object."));
            r.set("ids", ids);
        }
        reply(ask.id, r);
        m_ask.reset();
        m_askChanged = false;
        return std::nullopt;
    }

    bool poll(std::string& message) override
    {
        if (!m_running) return false;
        message = takeMessages();
        return !message.empty();
    }

    std::optional<Step> pollStep(CommandContext& ctx) override
    {
        if (!m_running) return std::nullopt;
        if (m_ask) return std::nullopt;  // the user's input answers it
        Step st = serveNow(ctx);
        if (st.state == Step::State::Continue && !m_askChanged && st.message.empty()) return std::nullopt;
        m_askChanged = false;
        return st;
    }

private:
    struct Ask {
        double id = -1;
        std::string kind;  // point, number, text, objects
        std::string prompt;
        Value def;
        std::optional<double> min, max;
        bool integer = false;
        unsigned kinds = SelectAnyKind;
        bool many = true, required = true;
    };

    static std::string fmt(double v)
    {
        std::ostringstream s;
        s << v;
        return s.str();
    }

    Step running() const
    {
        Step st;
        st.prompt.text = tr("%1 is running (Escape stops it)", m_label);
        return st;
    }

    Step askAgain(const std::string& why) const
    {
        Step st = askStep();
        st.message = why;
        return st;
    }

    Step askStep() const
    {
        Step st;
        if (!m_ask) return running();
        st.prompt.text = m_ask->prompt;
        if (m_ask->kind == "objects") {
            st.prompt.selectObjects = true;
            st.prompt.selectKinds = m_ask->kinds;
        }
        if (m_ask->kind == "point" && m_ask->def.isArray()) {
            const auto p = pointOf(&m_ask->def);
            if (p) st.prompt.text += " <" + fmt(p->x) + "," + fmt(p->y) + "," + fmt(p->z) + ">";
        } else if (m_ask->kind == "number" && m_ask->def.isNumber()) {
            st.prompt.text += " <" + fmt(m_ask->def.n) + ">";
        } else if (m_ask->kind == "text" && m_ask->def.isString()) {
            st.prompt.text += " <" + m_ask->def.s + ">";
        }
        return st;
    }

    // ---- the process

    bool spawn(const std::string& python, const std::string& folder, const std::string& script, const Manifest& m,
               const std::string& args, std::string& why)
    {
        int out[2], err[2], req[2], rep[2];
        if (pipe(out) || pipe(err) || pipe(req) || pipe(rep)) {
            why = std::strerror(errno);
            return false;
        }
        std::vector<std::string> argv = {python, "-I", "-B", "-c", kBootstrap, helperDir(), folder, script};
        for (const std::string& w : macroWords(args)) argv.push_back(w);
        std::vector<std::string> env;
        for (char** e = environ; e && *e; ++e)
            if (std::strncmp(*e, "DNURBS_PLUGIN_", 14) != 0) env.emplace_back(*e);
        env.push_back("DNURBS_PLUGIN_ID=" + m.id);
        env.push_back("DNURBS_PLUGIN_NAME=" + m.name);
        env.push_back("DNURBS_PLUGIN_COMMAND=" + m_name);
        env.push_back(std::string("DNURBS_PLUGIN_TIER=") + tierKey(m.tier));
        env.push_back("DNURBS_PLUGIN_ARGS=" + args);
        env.push_back("DNURBS_PLUGIN_FOLDER=" + folder);
        env.push_back("DNURBS_PLUGIN_DNURBS=" + versionText());
        m_out = out[0];
        m_err = err[0];
        m_req = req[0];
        m_rep = rep[1];
#ifdef _WIN32
        argv.insert(argv.begin() + 1, {"-X", "utf8"});  // what it prints is UTF-8, as on the Mac
        const int files[5] = {-1, out[1], err[1], req[1], rep[0]};
        std::string said;
        const int rc = winposix::spawnProcess(&m_pid, argv, files, env, said);
        for (int fd : {out[1], err[1], req[1], rep[0]}) close(fd);
        if (rc != 0) {
            closeAll();
            why = tr("could not run %1: %2", python, said);
            return false;
        }
#else
        // The child's ends moved above the standard files, so putting them in place cannot overwrite each other.
        auto high = [](int fd) {
            const int h = fcntl(fd, F_DUPFD_CLOEXEC, 20);
            close(fd);
            return h;
        };
        const int cOut = high(out[1]), cErr = high(err[1]), cReq = high(req[1]), cRep = high(rep[0]);
        for (int fd : {m_out, m_err, m_req, m_rep}) fcntl(fd, F_SETFD, FD_CLOEXEC);
        for (int fd : {m_out, m_err, m_req}) fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
#ifdef F_SETNOSIGPIPE
        fcntl(m_rep, F_SETNOSIGPIPE, 1);  // a script that ended does not take DNURBS down with SIGPIPE
#endif
        posix_spawn_file_actions_t fa;
        posix_spawn_file_actions_init(&fa);
        posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
        posix_spawn_file_actions_adddup2(&fa, cOut, 1);
        posix_spawn_file_actions_adddup2(&fa, cErr, 2);
        posix_spawn_file_actions_adddup2(&fa, cReq, 3);
        posix_spawn_file_actions_adddup2(&fa, cRep, 4);
        std::vector<char*> av;
        for (std::string& a : argv) av.push_back(a.data());
        av.push_back(nullptr);
        std::vector<char*> ev;
        for (std::string& e : env) ev.push_back(e.data());
        ev.push_back(nullptr);
        const int rc = posix_spawn(&m_pid, python.c_str(), &fa, nullptr, av.data(), ev.data());
        posix_spawn_file_actions_destroy(&fa);
        for (int fd : {cOut, cErr, cReq, cRep}) close(fd);
        if (rc != 0) {
            closeAll();
            why = tr("could not run %1: %2", python, std::string(std::strerror(rc)));
            return false;
        }
#endif
        m_running = true;
        return true;
    }

    void closeAll()
    {
        for (int* fd : {&m_out, &m_err, &m_req, &m_rep})
            if (*fd >= 0) {
                close(*fd);
                *fd = -1;
            }
    }

    void stopProcess()
    {
        if (m_pid > 0) {
            kill(m_pid, SIGKILL);
            int status = 0;
            while (waitpid(m_pid, &status, 0) < 0 && errno == EINTR) {
            }
            m_pid = 0;
        }
        closeAll();
        m_running = false;
        m_ask.reset();
    }

    // Reads what is there without waiting; false at end of file.
    static bool drain(int fd, std::string& into)
    {
        if (fd < 0) return false;
        char buf[65536];
        for (;;) {
            const ssize_t n = read(fd, buf, sizeof buf);
            if (n > 0) {
                into.append(buf, size_t(n));
                continue;
            }
            if (n == 0) return false;
            return errno == EAGAIN || errno == EINTR;
        }
    }

    void readOutput()
    {
        if (m_out >= 0 && !drain(m_out, m_outText)) {
            close(m_out);
            m_out = -1;
        }
        if (m_err >= 0 && !drain(m_err, m_errText)) {
            close(m_err);
            m_err = -1;
        }
        // Whole lines of what the script printed straight to its output (not through print, which the helper sends).
        for (size_t nl; (nl = m_outText.find('\n')) != std::string::npos;) {
            say(m_outText.substr(0, nl));
            m_outText.erase(0, nl + 1);
        }
    }

    void say(const std::string& line) { m_messages.push_back(line); }

    std::string takeMessages()
    {
        std::string s;
        for (const std::string& m : m_messages) s += (s.empty() ? "" : "\n") + m;
        m_messages.clear();
        return s;
    }

    void reply(double id, const Value& result)
    {
        if (id < 0 || m_rep < 0) return;
        Value o = Value::object();
        o.set("id", num(id));
        o.set("ok", Value::boolean(true));
        o.set("result", result);
        writeLine(json::write(o));
    }

    void replyError(double id, const std::string& error, bool refused = false)
    {
        if (id < 0 || m_rep < 0) return;
        Value o = Value::object();
        o.set("id", num(id));
        o.set("ok", Value::boolean(false));
        o.set("error", str(error));
        if (refused) o.set("refused", Value::boolean(true));
        writeLine(json::write(o));
    }

    void writeLine(std::string line)
    {
        line += '\n';
        size_t at = 0;
        while (at < line.size()) {
            const ssize_t n = write(m_rep, line.data() + at, line.size() - at);
            if (n > 0) at += size_t(n);
            else if (n < 0 && errno == EINTR) continue;
            else break;  // the script has gone; its end is seen when its files close
        }
    }

    // Serves the script's requests for a short while (so a chatty script is not held to one call per poll); the next
    // step: still running, asking the user, or over.
    Step serveNow(CommandContext& ctx)
    {
        const auto t0 = std::chrono::steady_clock::now();
        for (;;) {
            readOutput();
            if (m_req >= 0 && !drain(m_req, m_reqText)) {
                close(m_req);
                m_req = -1;
            }
            size_t nl = m_reqText.find('\n');
            while (nl != std::string::npos && !m_ask) {
                const std::string line = m_reqText.substr(0, nl);
                m_reqText.erase(0, nl + 1);
                handle(ctx, line);
                // Input typed ahead answers the question at once.
                while (m_ask && !m_queue.empty()) {
                    const Input q = m_queue.front();
                    m_queue.erase(m_queue.begin());
                    if (auto again = answer(ctx, q)) {
                        m_queue.clear();
                        return *again;
                    }
                }
                nl = m_reqText.find('\n');
            }
            if (m_ask) {
                Step st = askStep();
                st.message = takeMessages();
                return st;
            }
            if (m_req < 0 && m_out < 0 && m_err < 0) return finish();
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            if (ms > 25) break;
            pollfd fds[3];
            nfds_t n = 0;
            for (int fd : {m_req, m_out, m_err})
                if (fd >= 0) fds[n++] = {fd, POLLIN, 0};
            #ifdef _WIN32
            if (winposix::poll(fds, n, 4) <= 0) break;
#else
            if (::poll(fds, n, 4) <= 0) break;
#endif
        }
        Step st = running();
        st.message = takeMessages();
        return st;
    }

    Step finish()
    {
        readOutput();
        if (!m_outText.empty()) say(m_outText);
        m_outText.clear();
        int status = 0, code = -1;
        if (m_pid > 0) {
            // Its files are closed: it has ended or is ending (killed when it lingers).
            const auto t0 = std::chrono::steady_clock::now();
            for (;;) {
                const pid_t r = waitpid(m_pid, &status, WNOHANG);
                if (r == m_pid) {
                    code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
                    break;
                }
                if (r < 0 && errno != EINTR) break;
                if (std::chrono::steady_clock::now() - t0 > std::chrono::seconds(2)) {
                    kill(m_pid, SIGKILL);
                    while (waitpid(m_pid, &status, 0) < 0 && errno == EINTR) {
                    }
                    break;
                }
                usleep(2000);
            }
            m_pid = 0;
        }
        if (m_cancelled) code = code == 0 ? 2 : code;
        closeAll();
        m_running = false;
        Step st;
        std::string text = takeMessages();
        if (code == 0) {
            st.state = Step::State::Done;
        } else {
            st.state = Step::State::Cancelled;
            std::string e = m_errText;
            while (!e.empty() && (e.back() == '\n' || e.back() == ' ')) e.pop_back();
            // The traceback's last lines, with its lines in the plugin's file.
            std::vector<std::string> lines;
            std::stringstream ss(e);
            for (std::string l; std::getline(ss, l);) lines.push_back(l);
            std::string tail;
            for (size_t i = lines.size() > 6 ? lines.size() - 6 : 0; i < lines.size(); ++i) tail += "\n  " + lines[i];
            if (m_cancelled) text += (text.empty() ? "" : "\n") + tr("%1: cancelled by the plugin: %2; nothing it did is kept.", m_name, m_cancelWhy);
            else text += (text.empty() ? "" : "\n") + tr("%1: the script ended with an error; nothing it did is kept.", m_name) + tail;
        }
        st.message = text;
        return st;
    }

    // ---- the calls

    Value objectSummary(const Document& doc, const Object& o) const
    {
        Value v = Value::object();
        v.set("id", num(double(o.id)));
        v.set("kind", str(o.geometry ? kindWord(*o.geometry) : "other"));
        v.set("name", str(o.name));
        v.set("layer", str(o.layer >= 0 && o.layer < int(doc.layers().size()) ? doc.layers()[size_t(o.layer)].name : std::string()));
        v.set("selected", Value::boolean(doc.isSelected(o.id)));
        v.set("hidden", Value::boolean(o.hidden));
        v.set("locked", Value::boolean(o.locked));
        if (o.geometry) {
            const ON_BoundingBox bb = o.geometry->BoundingBox();
            if (bb.IsValid()) {
                Value b = Value::array();
                b.push(triple(bb.m_min));
                b.push(triple(bb.m_max));
                v.set("bbox", b);
            }
        }
        return v;
    }

    static unsigned kindsOf(const Value* v)
    {
        if (!v || !v->isArray() || v->items.empty()) return SelectAnyKind;
        unsigned k = 0;
        for (const Value& w : v->items) {
            const std::string s = w.s;
            if (s == "point" || s == "points") k |= SelectPoints;
            else if (s == "curve") k |= SelectCurves;
            else if (s == "surface") k |= SelectSurfaces;
            else if (s == "polysurface") k |= SelectPolysurfaces;
            else if (s == "mesh") k |= SelectMeshes;
            else if (s == "subd") k |= SelectSubD;
            else if (s == "annotation") k |= SelectAnnotations;
        }
        return k ? k : SelectAnyKind;
    }

    static Value selectedIds(const Document& doc, unsigned kinds)
    {
        Value a = Value::array();
        for (ObjectId id : doc.selected())
            if (const Object* o = doc.find(id); o && o->geometry && selectKindAllows(kinds, *o->geometry)) a.push(num(double(id)));
        return a;
    }

    int layerOf(const Document& doc, const Value& args) const
    {
        const std::string name = args.str("layer");
        if (name.empty()) return -1;
        for (size_t i = 0; i < doc.layers().size(); ++i)
            if (doc.layers()[i].name == name) return int(i);
        return -2;
    }

    bool setAttributes(Document& doc, ObjectId id, const Value& a, std::string& why)
    {
        if (const Value* n = a.get("name"); n && n->isString()) doc.setObjectName(id, n->s);
        if (const Value* c = a.get("color"); c && c->isArray()) {
            const std::vector<double> rgb = numbersOf(c);
            if (rgb.size() != 3) {
                why = tr("A colour is [red, green, blue], each 0 to 255.");
                return false;
            }
            doc.setObjectColor(id, ON_Color(int(rgb[0]), int(rgb[1]), int(rgb[2])));
        }
        if (a.get("layer")) {
            const int l = layerOf(doc, a);
            if (l == -2) {
                why = tr("There is no layer \"%1\".", a.str("layer"));
                return false;
            }
            if (l >= 0) doc.setObjectLayer(id, l);
        }
        return true;
    }

    void handle(CommandContext& ctx, const std::string& line)
    {
        if (line.empty()) return;
        std::string why;
        const auto parsed = json::parse(line, &why);
        if (!parsed || !parsed->isObject()) {
            say(tr("%1: a request that is not JSON was left out: %2", m_name, why));
            return;
        }
        const Value& req = *parsed;
        const double id = req.num("id", -1);
        const std::string call = req.str("call");
        static const Value empty = Value::object();
        const Value* ap = req.get("args");
        const Value& args = ap && ap->isObject() ? *ap : empty;
        if (!callAllowed(m_tier, call, &why)) {
            say(tr("%1: refused: %2", m_name, why));
            replyError(id, why, true);
            return;
        }
        Document& doc = ctx.doc;
        Value r = Value::object();
        if (call == "print") {
            say(args.str("text"));
            return;
        }
        if (call == "cancel") {
            m_cancelled = true;
            m_cancelWhy = args.str("message", tr("no reason given"));
            return;
        }
        if (call == "info") {
            r.set("dnurbs", str(versionText()));
            r.set("plugin", str(m_plugin));
            r.set("command", str(m_name));
            r.set("tier", str(tierKey(m_tier)));
            r.set("tolerance", num(doc.absoluteTolerance()));
            {
                const ON_String units(ON_UnitSystem(doc.units()).UnitSystemName());
                r.set("units", str(units.Array() ? std::string(units.Array()) : std::string()));
            }
            Value cp = Value::object();
            cp.set("origin", triple(ctx.cplane.origin));
            cp.set("x", triple(ON_3dPoint(ctx.cplane.xaxis)));
            cp.set("y", triple(ON_3dPoint(ctx.cplane.yaxis)));
            r.set("cplane", cp);
            reply(id, r);
            return;
        }
        if (call == "scene") {
            const bool selectedOnly = args.flag("selected_only");
            Value objs = Value::array();
            for (const Object& o : doc.objects())
                if (!selectedOnly || doc.isSelected(o.id)) objs.push(objectSummary(doc, o));
            Value layers = Value::array();
            for (const Layer& l : doc.layers()) layers.push(str(l.name));
            r.set("objects", objs);
            r.set("layers", layers);
            r.set("current_layer", str(doc.layers().empty() ? std::string() : doc.layers()[size_t(doc.currentLayer())].name));
            reply(id, r);
            return;
        }
        if (call == "selection") {
            r.set("ids", selectedIds(doc, kindsOf(args.get("kinds"))));
            reply(id, r);
            return;
        }
        if (call == "object") {
            const Object* o = doc.find(ObjectId(args.num("id", 0)));
            if (!o) return replyError(id, tr("There is no object %1.", fmt(args.num("id", 0))));
            r = objectSummary(doc, *o);
            if (args.flag("geometry", true) && o->geometry) r.set("geometry", geometryToJson(*o->geometry));
            reply(id, r);
            return;
        }
        if (call == "select") {
            if (!args.flag("add")) doc.clearSelection();
            std::vector<ObjectId> ids;
            for (double v : numbersOf(args.get("ids")))
                if (doc.find(ObjectId(v))) ids.push_back(ObjectId(v));
            doc.selectBatch(ids);
            r.set("count", num(double(ids.size())));
            reply(id, r);
            return;
        }
        if (call == "add") {
            const Value* list = args.get("objects");
            if (!list || !list->isArray()) return replyError(id, tr("\"add\" needs \"objects\": a list."));
            // Every object is checked first, so a bad one adds nothing.
            std::vector<std::unique_ptr<ON_Geometry>> made;
            for (size_t i = 0; i < list->items.size(); ++i) {
                const Value* g = list->items[i].get("geometry");
                auto geo = g ? geometryFromJson(*g, &why) : nullptr;
                if (!g) why = tr("no \"geometry\"");
                if (!geo) return replyError(id, tr("Object %1: %2", int(i) + 1, why));
                if (layerOf(doc, list->items[i]) == -2) return replyError(id, tr("There is no layer \"%1\".", list->items[i].str("layer")));
                made.push_back(std::move(geo));
            }
            Value ids = Value::array();
            for (size_t i = 0; i < made.size(); ++i) {
                const ObjectId oid = doc.add(*made[i], layerOf(doc, list->items[i]));
                if (!oid) return replyError(id, tr("Object %1 could not be added (it is not valid).", int(i) + 1));
                setAttributes(doc, oid, list->items[i], why);
                ids.push(num(double(oid)));
            }
            r.set("ids", ids);
            reply(id, r);
            return;
        }
        if (call == "replace") {
            const ObjectId oid = ObjectId(args.num("id", 0));
            const Object* o = doc.find(oid);
            if (!o) return replyError(id, tr("There is no object %1.", fmt(args.num("id", 0))));
            if (o->locked) return replyError(id, tr("Object %1 is locked.", fmt(double(oid))));
            const Value* g = args.get("geometry");
            auto geo = g ? geometryFromJson(*g, &why) : nullptr;
            if (!geo) return replyError(id, g ? why : tr("\"replace\" needs \"geometry\"."));
            if (!doc.replace(oid, *geo)) return replyError(id, tr("Object %1 could not be replaced.", fmt(double(oid))));
            reply(id, r);
            return;
        }
        if (call == "set_attributes") {
            const ObjectId oid = ObjectId(args.num("id", 0));
            if (!doc.find(oid)) return replyError(id, tr("There is no object %1.", fmt(args.num("id", 0))));
            if (!setAttributes(doc, oid, args, why)) return replyError(id, why);
            reply(id, r);
            return;
        }
        if (call == "delete") {
            int n = 0;
            for (double v : numbersOf(args.get("ids"))) {
                const Object* o = doc.find(ObjectId(v));
                if (!o || o->locked) continue;
                doc.remove(ObjectId(v));
                ++n;
            }
            r.set("count", num(n));
            reply(id, r);
            return;
        }
        if (call == "command") return runCommand(ctx, id, args);
        if (call == "ask_point" || call == "ask_number" || call == "ask_text" || call == "ask_objects") {
            Ask a;
            a.id = id;
            a.kind = call.substr(4);
            a.prompt = args.str("prompt");
            if (const Value* d = args.get("default")) a.def = *d;
            if (const Value* v = args.get("minimum"); v && v->isNumber()) a.min = v->n;
            if (const Value* v = args.get("maximum"); v && v->isNumber()) a.max = v->n;
            a.integer = args.flag("integer");
            a.kinds = kindsOf(args.get("kinds"));
            a.many = args.flag("many", true);
            a.required = args.flag("required", true);
            if (a.prompt.empty()) {
                if (a.kind == "point") a.prompt = tr("Point");
                else if (a.kind == "number") a.prompt = tr("Number");
                else if (a.kind == "text") a.prompt = tr("Text");
                else a.prompt = a.many ? tr("Select objects") : tr("Select an object");
            }
            if (a.kind == "objects" && args.flag("preselected", true)) {
                const Value ids = selectedIds(doc, a.kinds);
                if (!ids.items.empty() && (a.many || ids.items.size() == 1)) {
                    r.set("ids", ids);
                    return reply(id, r);
                }
            }
            m_ask = a;
            m_askChanged = true;
            return;
        }
        if (call == "read_file" || call == "write_file") {
            const std::string path = args.str("path");
            if (!dn::isFullPath(path)) return replyError(id, tr("Give the file's full path."));
            const bool reading = call == "read_file";
            const std::string q = reading ? tr("The plugin %1 wants to read the file\n%2\nAllow it?", m_plugin, path)
                                          : tr("The plugin %1 wants to write the file\n%2\nAllow it?", m_plugin, path);
            if (!confirmFn() || !confirmFn()(tr("Plugin file access"), q)) {
                say(tr("%1: you did not allow access to %2.", m_name, path));
                return replyError(id, tr("The user did not allow access to %1.", path), true);
            }
            if (reading) {
                std::ifstream f(path, std::ios::binary);
                if (!f) return replyError(id, tr("%1 could not be read.", path));
                std::stringstream s;
                s << f.rdbuf();
                r.set("text", str(s.str()));
            } else {
                std::ofstream f(path, std::ios::binary | std::ios::trunc);
                const std::string text = args.str("text");
                f << text;
                if (!f) return replyError(id, tr("%1 could not be written.", path));
                r.set("bytes", num(double(text.size())));
            }
            reply(id, r);
            return;
        }
        replyError(id, tr("Unknown call \"%1\".", call));
    }

    // Runs a DNURBS command as typed ("Circle 0,0,0 5"), its words given one by one; Enter pressed when they run out (at
    // most three times). Its changes are part of this run's undo step.
    void runCommand(CommandContext& ctx, double id, const Value& args)
    {
        const std::string line = args.str("line");
        const std::vector<std::string> words = macroWords(line);
        if (words.empty()) return replyError(id, tr("\"command\" needs \"line\": the command as typed."));
        const std::string& cmd = words.front();
        if (commandTouchesFiles(cmd)) {
            if (m_tier != Tier::Full) {
                const std::string w = tr("%1 opens or saves files: it needs the Full tier; this plugin has the %2 tier.", cmd, tierTitle(m_tier));
                say(tr("%1: refused: %2", m_name, w));
                return replyError(id, w, true);
            }
            if (!confirmFn() || !confirmFn()(tr("Plugin file access"), tr("The plugin %1 wants to run\n%2\nAllow it?", m_plugin, line))) {
                say(tr("%1: you did not allow %2.", m_name, cmd));
                return replyError(id, tr("The user did not allow %1.", cmd), true);
            }
        }
        std::string sub = cmd;
        while (!sub.empty() && (sub[0] == '-' || sub[0] == '_' || sub[0] == '!')) sub.erase(0, 1);
        if (pluginOfCommand(sub)) return replyError(id, tr("A plugin cannot run a plugin command (%1).", cmd));
        if (!createCommand(cmd)) return replyError(id, tr("Sophicfire has no command %1 that runs without a window.", cmd));
        Document& doc = ctx.doc;
        if (const Value* sel = args.get("select"); sel && sel->isArray()) {
            doc.clearSelection();
            std::vector<ObjectId> ids;
            for (double v : numbersOf(sel))
                if (doc.find(ObjectId(v))) ids.push_back(ObjectId(v));
            doc.selectBatch(ids);
        }
        std::set<ObjectId> before;
        std::map<ObjectId, const ON_Geometry*> geo;
        for (const Object& o : doc.objects()) {
            before.insert(o.id);
            geo[o.id] = o.geometry.get();
        }
        CommandRunner run(doc);
        run.setCPlane(ctx.cplane);
        std::vector<std::string> said;
        bool cancelled = false, finished = false;
        run.onMessage([&](const std::string& s) { said.push_back(s); });
        run.onFinished([&](const std::string&) { finished = true; });
        run.onCancelled([&](const std::string&) { cancelled = true; });
        doc.holdUndo(true);
        run.start(cmd);
        for (size_t i = 1; i < words.size() && run.active(); ++i) run.typed(words[i] == "Enter" ? std::string() : words[i]);
        for (int k = 0; k < 3 && run.active(); ++k) run.typed(std::string());
        std::string waiting;
        if (run.active()) {
            waiting = run.promptLine();
            run.input(Input::escape());
            cancelled = true;
        }
        doc.holdUndo(false);
        Value added = Value::array(), changed = Value::array(), removed = Value::array(), msgs = Value::array();
        std::set<ObjectId> now;
        for (const Object& o : doc.objects()) {
            now.insert(o.id);
            if (!before.count(o.id)) added.push(num(double(o.id)));
            else if (geo[o.id] != o.geometry.get()) changed.push(num(double(o.id)));
        }
        for (ObjectId b : before)
            if (!now.count(b)) removed.push(num(double(b)));
        for (const std::string& s : said) msgs.push(str(s));
        if (cancelled && !finished) {
            std::string w = waiting.empty() ? tr("%1 was cancelled.", cmd) : tr("%1 still asked \"%2\" when the words ran out.", cmd, waiting);
            for (const std::string& s : said) w += "\n" + s;
            return replyError(id, w);
        }
        Value r = Value::object();
        r.set("added", added);
        r.set("changed", changed);
        r.set("removed", removed);
        r.set("messages", msgs);
        reply(id, r);
    }

    std::string m_name, m_plugin, m_label;
    Tier m_tier = Tier::Read;
    pid_t m_pid = 0;
    int m_out = -1, m_err = -1, m_req = -1, m_rep = -1;
    std::string m_outText, m_errText, m_reqText;
    std::vector<std::string> m_messages;
    std::optional<Ask> m_ask;
    std::vector<Input> m_queue;  // input given before the script asked
    bool m_askChanged = false;
    bool m_running = false, m_cancelled = false;
    std::string m_cancelWhy;
};

}  // namespace

std::unique_ptr<Command> makePluginRun(const std::string& name) { return std::make_unique<PluginRun>(name); }

}  // namespace dn::plugins
