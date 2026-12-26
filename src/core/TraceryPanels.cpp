// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/TraceryPanels.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "core/Document.h"
#include "core/Meshing.h"
#include "core/TraceryArches.h"
#include "core/TraceryBars.h"
#include "core/TraceryDesign.h"
#include "core/TraceryDoc.h"
#include "core/TraceryMotifs.h"
#include "core/TraceryMouldings.h"
#include "core/TraceryPattern.h"
#include "core/TracerySolid.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, x) x
#endif

namespace dn::tracery {

namespace {

// A curve's points for a picture or a ghost: a line's two ends, others close enough to read as smooth.
std::vector<ON_3dPoint> pointsAlong(const ON_Curve& c, int arcSteps)
{
    std::vector<ON_3dPoint> out;
    const int spans = c.SpanCount();
    std::vector<double> t(size_t(std::max(spans, 0)) + 1);
    if (spans < 1 || !c.GetSpanVector(t.data())) return out;
    ON_NurbsCurve n;
    for (int i = 0; i < spans; ++i) {
        const ON_3dPoint a = c.PointAt(t[size_t(i)]), b = c.PointAt(t[size_t(i) + 1]), m = c.PointAt((t[size_t(i)] + t[size_t(i) + 1]) / 2);
        const bool straight = ON_Line(a, b).DistanceTo(m) <= 1e-6 * std::max(a.DistanceTo(b), 1e-12);
        const int steps = straight ? 1 : arcSteps;
        for (int k = i ? 1 : 0; k <= steps; ++k) out.push_back(c.PointAt(t[size_t(i)] + (t[size_t(i) + 1] - t[size_t(i)]) * k / steps));
    }
    return out;
}

// A flat region's loops, each as one closed line.
void addLoops(const ON_Brep& b, panel::Row::Picture& p)
{
    for (int i = 0; i < b.m_L.Count(); ++i) {
        std::vector<ON_2dPoint> loop;
        const ON_BrepLoop& l = b.m_L[i];
        for (int k = 0; k < l.m_ti.Count(); ++k) {
            const ON_BrepTrim& tr = b.m_T[l.m_ti[k]];
            if (tr.m_ei < 0) continue;
            auto pts = pointsAlong(b.m_E[tr.m_ei], 10);
            if (tr.m_bRev3d) std::reverse(pts.begin(), pts.end());
            for (const auto& q : pts) loop.emplace_back(q.x, q.y);
        }
        if (loop.size() > 2) p.lines.push_back(std::move(loop));
    }
}

panel::Row::Picture barsPicture(const MotifSpec& s)
{
    panel::Row::Picture p;
    p.fill = true;
    const auto g = motifGraph(s, "Picture");
    if (!g) return p;
    const Evaluation e = evaluate(*g);
    std::string why;
    if (const auto b = makeBars(*g, e, 1e-3, why)) addLoops(*b, p);
    return p;
}

panel::Row::Picture graphPicture(const std::optional<Graph>& g, const char* only = nullptr)
{
    panel::Row::Picture p;
    if (!g) return p;
    for (const ProductResult& r : evaluate(*g).products) {
        if (only && r.name != only) continue;
        for (const ProductCurve& c : r.curves) {
            std::vector<ON_2dPoint> l;
            for (const auto& q : pointsAlong(toNurbs(*g, c), 10)) l.emplace_back(q.x, q.y);
            p.lines.push_back(std::move(l));
        }
    }
    return p;
}

MotifSpec pictureSpec()
{
    MotifSpec s;
    s.size = 100, s.bar = 9, s.depth = 0, s.layers = 1;
    return s;
}

}  // namespace

namespace panel {

Row slider(const char* option, const char* label, const char* tip, double lo, double hi, int decimals, const char* zero)
{
    Row r;
    r.kind = Row::Kind::Slider, r.option = option, r.label = label, r.tip = tip;
    r.lo = r.min = lo, r.hi = hi, r.max = 1e9, r.decimals = decimals, r.zero = zero;
    if (decimals == 0) r.max = std::max(hi, lo);
    return r;
}

Row length(const char* option, const char* label, const char* tip, double most, bool zeroOk, const char* zero)
{
    most = std::max(most, 1e-6);
    const int decimals = std::clamp(2 - int(std::floor(std::log10(most))) + 0, 0, 6);
    Row r = slider(option, label, tip, zeroOk ? 0 : most / 100, most, std::max(decimals, 1), zero);
    if (!zeroOk) r.min = most / 10000;
    r.max = 1e9;
    return r;
}

Row choice(const char* option, const char* label, const char* tip, std::vector<std::string> choices, std::vector<std::string> names)
{
    Row r;
    r.kind = Row::Kind::Choice, r.option = option, r.label = label, r.tip = tip, r.choices = std::move(choices), r.names = std::move(names);
    return r;
}

Row toggle(const char* option, const char* label, const char* tip)
{
    Row r;
    r.kind = Row::Kind::Toggle, r.option = option, r.label = label, r.tip = tip;
    return r;
}

Row gallery(const char* option, const char* label, const char* tip, std::vector<std::string> choices, std::shared_ptr<const std::vector<Row::Picture>> pictures, std::vector<std::string> names)
{
    Row r = choice(option, label, tip, std::move(choices), std::move(names));
    r.kind = Row::Kind::Gallery, r.pictures = std::move(pictures);
    return r;
}

std::shared_ptr<const PanelSpec> panel(const char* command, const char* title, const char* icon, std::vector<Row> rows, std::string hint)
{
    auto p = std::make_shared<PanelSpec>();
    p->command = command, p->title = title, p->icon = std::string(":/assets/icons/") + icon + ".svg";
    p->rows = std::move(rows), p->hint = std::move(hint);
    return p;
}

std::shared_ptr<const std::vector<Row::Picture>> framePictures()
{
    static const auto all = [] {
        auto v = std::make_shared<std::vector<Row::Picture>>();
        for (const std::string& f : frameNames()) {
            MotifSpec s = pictureSpec();
            s.frame = f, s.motif = "none";
            if (f == "rectangle") s.height = 130;
            v->push_back(barsPicture(s));
        }
        return v;
    }();
    return all;
}

std::shared_ptr<const std::vector<Row::Picture>> motifPictures()
{
    static const auto all = [] {
        auto v = std::make_shared<std::vector<Row::Picture>>();
        for (const std::string& m : motifNames()) {
            MotifSpec s = pictureSpec();
            s.motif = m;
            s.count = m == "mouchettes" ? 3 : m == "star" || m == "petals" ? 6 : m == "fill" ? 3 : 4;
            if (m == "fill") s.levels = 1, s.bar = 6;
            v->push_back(barsPicture(s));
        }
        return v;
    }();
    return all;
}

std::shared_ptr<const std::vector<Row::Picture>> motifExamplePictures()
{
    static const auto all = [] {
        auto v = std::make_shared<std::vector<Row::Picture>>();
        for (const std::string& n : motifExampleNames()) {
            MotifSpec s = motifExample(n).value_or(pictureSpec());
            s.depth = 0, s.layers = 1;
            v->push_back(barsPicture(s));
        }
        return v;
    }();
    return all;
}

std::shared_ptr<const std::vector<Row::Picture>> archPictures()
{
    static const auto all = [] {
        auto v = std::make_shared<std::vector<Row::Picture>>();
        for (const std::string& t : archTypes()) {
            ArchSpec s;
            s.type = t;
            v->push_back(graphPicture(archGraph(s, "Picture")));
        }
        return v;
    }();
    return all;
}

std::shared_ptr<const std::vector<Row::Picture>> mouldingPictures()
{
    static const auto all = [] {
        auto v = std::make_shared<std::vector<Row::Picture>>();
        for (const std::string& n : mouldingProfiles()) {
            MouldingSpec s;
            s.profile = n;
            v->push_back(graphPicture(mouldingGraph(s, "Picture"), "section"));
            v->back().fill = true;
        }
        return v;
    }();
    return all;
}

}  // namespace panel

namespace {

std::string titleWord(std::string s)
{
    if (!s.empty()) s[0] = char(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}
std::string lowerWord(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string numText(double v)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.4f", v);
    std::string s = buf;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}

}  // namespace

std::vector<panel::Row> designRows(double big, bool examples, bool pictures)
{
    using namespace panel;
    auto titles = [](std::vector<std::string> v) {
        for (auto& w : v) w = titleWord(w);
        return v;
    };
    const double z = big;
    std::vector<Row> rows = {
            gallery("Example", QT_TRANSLATE_NOOP("DNURBS", "Start from an example"), QT_TRANSLATE_NOOP("DNURBS", "Sets everything below; change it from there"), titles(motifExampleNames()), pictures ? motifExamplePictures() : nullptr,
                    {QT_TRANSLATE_NOOP("DNURBS", "Six circles"), QT_TRANSLATE_NOOP("DNURBS", "Whirling rose"), QT_TRANSLATE_NOOP("DNURBS", "Gothic window"), QT_TRANSLATE_NOOP("DNURBS", "Two mouchettes"), QT_TRANSLATE_NOOP("DNURBS", "Three whirls"), QT_TRANSLATE_NOOP("DNURBS", "Five-point star"), QT_TRANSLATE_NOOP("DNURBS", "Packed circles"), QT_TRANSLATE_NOOP("DNURBS", "Square quatrefoil")}),
            gallery("Frame", QT_TRANSLATE_NOOP("DNURBS", "Outer frame"), QT_TRANSLATE_NOOP("DNURBS", "The outline it fills"), titles(frameNames()), pictures ? framePictures() : nullptr, {QT_TRANSLATE_NOOP("DNURBS", "Round window"), QT_TRANSLATE_NOOP("DNURBS", "Pointed arch"), QT_TRANSLATE_NOOP("DNURBS", "Rectangle")}),
            gallery("Motif", QT_TRANSLATE_NOOP("DNURBS", "Pattern inside"), QT_TRANSLATE_NOOP("DNURBS", "What fills the frame"), titles(motifNames()), pictures ? motifPictures() : nullptr,
                    {QT_TRANSLATE_NOOP("DNURBS", "Foils"), QT_TRANSLATE_NOOP("DNURBS", "Turning petals"), QT_TRANSLATE_NOOP("DNURBS", "Mouchettes"), QT_TRANSLATE_NOOP("DNURBS", "Star"), QT_TRANSLATE_NOOP("DNURBS", "Polygon"), QT_TRANSLATE_NOOP("DNURBS", "Packed circles"), QT_TRANSLATE_NOOP("DNURBS", "Frame alone")}),
            slider("Count", QT_TRANSLATE_NOOP("DNURBS", "Number round"), QT_TRANSLATE_NOOP("DNURBS", "How many foils, petals or points"), 3, 24, 0),
            toggle("Cusps", QT_TRANSLATE_NOOP("DNURBS", "Cusps"), QT_TRANSLATE_NOOP("DNURBS", "Foils run together with points between them; off: separate round openings")),
            slider("Levels", QT_TRANSLATE_NOOP("DNURBS", "Filling rounds"), QT_TRANSLATE_NOOP("DNURBS", "How many times the gaps are filled with smaller circles"), 0, 4, 0),
            slider("Hub", QT_TRANSLATE_NOOP("DNURBS", "Hub"), QT_TRANSLATE_NOOP("DNURBS", "The round middle, as a part of the radius"), 0, 0.7, 2),
            length("Size", QT_TRANSLATE_NOOP("DNURBS", "Size"), QT_TRANSLATE_NOOP("DNURBS", "The circle's radius, the arch's span, the rectangle's width"), 4 * z, false),
            length("Height", QT_TRANSLATE_NOOP("DNURBS", "Height"), QT_TRANSLATE_NOOP("DNURBS", "The rectangle's height (left end: square)"), 6 * z, true, "Square"),
            choice("Arch", QT_TRANSLATE_NOOP("DNURBS", "Arch"), QT_TRANSLATE_NOOP("DNURBS", "How pointed the arch is"), titles(archNames()), {QT_TRANSLATE_NOOP("DNURBS", "Equilateral"), QT_TRANSLATE_NOOP("DNURBS", "Lancet (taller)"), QT_TRANSLATE_NOOP("DNURBS", "Drop (lower)")}),
            choice("Lights", QT_TRANSLATE_NOOP("DNURBS", "Lights"), QT_TRANSLATE_NOOP("DNURBS", "2: two lancets with a round opening over them; 0: one circle in the head"), {"0", "2"}),
            length("Jambs", QT_TRANSLATE_NOOP("DNURBS", "Jambs"), QT_TRANSLATE_NOOP("DNURBS", "The arch's straight sides below the curve"), 3 * z, true),
            length("BarWidth", QT_TRANSLATE_NOOP("DNURBS", "Bar width"), QT_TRANSLATE_NOOP("DNURBS", "How wide the bars are"), z / 4, false),
            slider("Layers", QT_TRANSLATE_NOOP("DNURBS", "Moulding layers"), QT_TRANSLATE_NOOP("DNURBS", "Bars stepped like a stone moulding"), 1, 6, 0),
            length("Depth", QT_TRANSLATE_NOOP("DNURBS", "Depth"), QT_TRANSLATE_NOOP("DNURBS", "0: flat. Above 0: a solid this deep"), z, true),
    };
    if (!examples) rows.erase(rows.begin());
    return rows;
}

panel::Row::Picture thumbnail(const Graph& graph)
{
    Graph g = graph;
    g.plane = ON_xy_plane;
    panel::Row::Picture p;
    if (specOf(g)) {  // a design: its bars, flat
        std::string why;
        setRoot(g, "depth", "0", &why);
        if (const auto b = makeBars(g, evaluate(g), 1e-3, why)) addLoops(*b, p);
        if (!p.lines.empty()) {
            p.fill = true;
            return p;
        }
    }
    const Evaluation e = evaluate(g);
    const bool drawn = std::any_of(e.products.begin(), e.products.end(), [](const ProductResult& r) { return r.status == Status::Ok && !isConstruction(r.name); });
    for (const ProductResult& r : e.products) {
        if (r.status != Status::Ok || (drawn && isConstruction(r.name))) continue;
        for (const ProductCurve& c : r.curves) {
            std::vector<ON_2dPoint> l;
            for (const auto& q : pointsAlong(toNurbs(g, c), 10)) l.emplace_back(q.x, q.y);
            if (l.size() > 1) p.lines.push_back(std::move(l));
        }
    }
    return p;
}

std::vector<OptionState> designOptions(const MotifSpec& s)
{
    std::vector<OptionState> o = {{"Frame", titleWord(s.frame)},
                                  {"Motif", titleWord(s.motif)},
                                  {"Count", std::to_string(s.count)},
                                  {"Size", numText(s.size)},
                                  {"BarWidth", numText(s.bar)},
                                  {"Layers", std::to_string(s.layers)},
                                  {"Cusps", s.cusps ? "Yes" : "No"},
                                  {"Depth", numText(s.depth)}};
    if (s.frame == "arch") {
        o.push_back({"Arch", titleWord(s.arch)});
        o.push_back({"Lights", std::to_string(s.lights)});
        o.push_back({"Jambs", numText(s.jambs)});
    }
    if (s.frame == "rectangle") o.push_back({"Height", s.height > 0 ? numText(s.height) : std::string("Square")});
    if (s.motif == "fill") o.push_back({"Levels", std::to_string(s.levels)});
    if (s.motif == "mouchettes") o.push_back({"Hub", numText(s.hub)});
    return o;
}

bool setDesignOption(MotifSpec& s, const std::string& option, const std::string& value, std::string& why)
{
    why.clear();
    MotifSpec next = s;
    const std::string v = lowerWord(value);
    auto word = [&](const std::vector<std::string>& names, std::string& field) {
        if (std::find(names.begin(), names.end(), v) == names.end()) return why = option + ": " + value + "?", false;
        field = v;
        return true;
    };
    auto number = [&](double& field, bool zeroOk) {
        char* end = nullptr;
        const double x = std::strtod(value.c_str(), &end);
        if (value.empty() || end == value.c_str() || !std::isfinite(x) || x < 0 || (!zeroOk && x == 0)) return why = option + (zeroOk ? " must be a number not below 0." : " must be a number above 0."), false;
        field = x;
        return true;
    };
    auto count = [&](int& field, int lo, int hi) {
        char* end = nullptr;
        const double x = std::strtod(value.c_str(), &end);
        if (value.empty() || end == value.c_str() || !std::isfinite(x) || std::lround(x) < lo || std::lround(x) > hi) return why = option + " must be " + std::to_string(lo) + " to " + std::to_string(hi) + ".", false;
        field = int(std::lround(x));
        return true;
    };
    bool ok = false;
    if (option == "Frame") ok = word(frameNames(), next.frame);
    else if (option == "Motif") ok = word(motifNames(), next.motif);
    else if (option == "Arch") ok = word(archNames(), next.arch);
    else if (option == "Count") ok = count(next.count, 2, 24);
    else if (option == "Size") ok = number(next.size, false);
    else if (option == "BarWidth") ok = number(next.bar, false);
    else if (option == "Layers") ok = count(next.layers, 1, 6);
    else if (option == "Depth") ok = number(next.depth, true);
    else if (option == "Lights") ok = count(next.lights, 0, 2);
    else if (option == "Jambs") ok = number(next.jambs, true);
    else if (option == "Levels") ok = count(next.levels, 0, 4);
    else if (option == "Hub") ok = number(next.hub, true);
    else if (option == "Height") {
        if (v == "square") next.height = 0, ok = true;
        else ok = number(next.height, true);
    } else if (option == "Cusps") {
        if (v == "yes" || v == "1") next.cusps = true, ok = true;
        else if (v == "no" || v == "0") next.cusps = false, ok = true;
        else why = "Cusps: Yes or No.";
    } else if (option == "Example") {
        const auto ex = motifExample(v);
        if (!ex) return why = "Example: " + value + "?", false;
        next = *ex;
        ok = true;
    } else
        why = "No option " + option + ".";
    if (!ok) return false;
    if (next.motif != "mouchettes" && next.count < 3) next.count = 3;  // a count the motif cannot take is put right, as the command does
    if (const auto problems = checkSpec(next); !problems.empty()) return why = problems.front(), false;
    s = next;
    return true;
}

void Ghost::add(const ON_Brep& b, const ON_Color& color)
{
    MeshSettings m;  // coarser than the object will be: it is made again at every change
    if (const ON_BoundingBox box = b.BoundingBox(); box.IsValid()) m.maxDeviation = std::max(m.maxDeviation, 4e-4 * box.Diagonal().Length());
    meshes.push_back({std::make_shared<DisplayMesh>(meshBrep(b, m)), color});
    for (int i = 0; i < b.m_E.Count(); ++i) add(static_cast<const ON_Curve&>(b.m_E[i]));
}

void Ghost::add(const ON_Mesh& m, const ON_Color& color)
{
    auto d = std::make_shared<DisplayMesh>();
    for (int i = 0; i < m.VertexCount(); ++i) d->vertices.push_back(m.Vertex(i));
    const bool normals = m.HasVertexNormals();
    d->normals.resize(d->vertices.size(), ON_3dVector::ZeroVector);
    for (int i = 0; i < m.FaceCount(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        d->faces.push_back({f.vi[0], f.vi[1], f.vi[2], f.vi[3]});
        if (!normals) {
            const ON_3dVector n = ON_CrossProduct(d->vertices[size_t(f.vi[2])] - d->vertices[size_t(f.vi[0])], d->vertices[size_t(f.vi[3])] - d->vertices[size_t(f.vi[1])]);
            for (int k = 0; k < (f.IsQuad() ? 4 : 3); ++k) d->normals[size_t(f.vi[k])] += n;
        }
    }
    for (int i = 0; i < m.VertexCount(); ++i) {
        if (normals) d->normals[size_t(i)] = ON_3dVector(m.m_N[i]);
        else d->normals[size_t(i)].Unitize();
    }
    meshes.push_back({std::move(d), color});
}

void Ghost::add(const ON_Curve& c)
{
    if (auto p = pointsAlong(c, 12); p.size() > 1) lines.push_back(std::move(p));
}

void Ghost::show(Preview& pv, const ON_Xform* move) const
{
    for (const Preview::Mesh& m : meshes) {
        if (!move) {
            pv.meshes.push_back(m);
            continue;
        }
        auto d = std::make_shared<DisplayMesh>(*m.mesh);
        for (auto& q : d->vertices) q.Transform(*move);
        for (auto& n : d->normals) n.Transform(*move), n.Unitize();
        pv.meshes.push_back({std::move(d), m.color, m.line});
    }
    for (PreviewPolyline l : lines) {
        if (move)
            for (auto& q : l) q.Transform(*move);
        pv.shapes.push_back(std::move(l));
    }
}

void Covered::hide(Document& doc, const std::vector<std::uint64_t>& ids)
{
    for (std::uint64_t id : ids)
        if (const Object* o = doc.find(id); o && !o->hidden) {
            const bool locked = o->locked;
            m_ids.emplace_back(id, locked);
            doc.setState(id, true, locked);
        }
}

void Covered::show(Document& doc)
{
    for (const auto& [id, locked] : m_ids)
        if (doc.find(id)) doc.setState(id, false, locked);
    m_ids.clear();
}

std::optional<std::pair<std::string, std::string>> traceryAgainCommand(const Document& doc, std::uint64_t id)
{
    const Object* o = doc.find(id);
    if (!o) return std::nullopt;
    auto note = [&](const char* key) {
        for (const auto& [k, v] : o->userStrings)
            if (k == key) return v;
        return std::string();
    };
    if (const std::string n = note(kSolidKey); !n.empty()) return std::pair<std::string, std::string>{"TracerySolid", "Solid=" + n};
    if (std::string n = note(kPatternKey); !n.empty()) return std::pair<std::string, std::string>{"TraceryField", "Edit=" + n.substr(0, n.find('|'))};
    std::string g = note(kBarsKey);
    if (g.empty()) g = productOf(doc, id).first;
    if (g.empty() || !barsOf(doc, g)) return std::nullopt;
    const auto graph = loadGraph(doc, g);
    if (!graph || !specOf(*graph)) return std::nullopt;
    return std::pair<std::string, std::string>{"Tracery", "Edit=" + g};
}

}  // namespace dn::tracery
