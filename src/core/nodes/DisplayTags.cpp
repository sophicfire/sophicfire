// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Display tags and how the node preview draws them (DisplayTags.h; batch 24 card M).
#include "core/nodes/DisplayTags.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>

#include "core/Annotation.h"
#include "core/Command.h"
#include "core/Dimension.h"
#include "core/Hatch.h"
#include "core/Meshing.h"
#include "core/Picking.h"

namespace dn::nodes::display {

namespace {

const wchar_t* const kColour = L"dnurbs.display_colour";  // "#rrggbb" (also what batch 23's coloured points use)
const wchar_t* const kOpacity = L"dnurbs.display_opacity";
const wchar_t* const kColour2 = L"dnurbs.display_colour2";
const wchar_t* const kRole = L"dnurbs.display_role";

// UTF-8 of an openNURBS string (its Array() is null when it is empty).
std::string utf8(const ON_wString& w)
{
    const ON_String a(w);
    return a.IsEmpty() || !a.Array() ? std::string() : std::string(a.Array());
}

ON_wString hex(const ON_Color& c)
{
    ON_wString s;
    s.Format(L"#%02x%02x%02x", c.Red(), c.Green(), c.Blue());
    return s;
}

bool readHex(const ON_wString& s, ON_Color& c)
{
    if (s.Length() != 7 || s[0] != L'#') return false;
    unsigned v = 0;
    for (int i = 1; i < 7; ++i) {
        const wchar_t ch = s[i];
        unsigned d;
        if (ch >= L'0' && ch <= L'9') d = unsigned(ch - L'0');
        else if (ch >= L'a' && ch <= L'f') d = unsigned(ch - L'a' + 10);
        else if (ch >= L'A' && ch <= L'F') d = unsigned(ch - L'A' + 10);
        else return false;
        v = v * 16 + d;
    }
    c = ON_Color(int(v >> 16), int((v >> 8) & 255), int(v & 255));
    return true;
}

std::shared_ptr<const ON_Curve> polylineCurve(const std::vector<ON_3dPoint>& pts)
{
    if (pts.size() < 2) return nullptr;
    ON_Polyline pl;
    for (const ON_3dPoint& p : pts) pl.Append(p);
    return std::make_shared<ON_PolylineCurve>(pl);
}

void addTriangle(DisplayMesh& m, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    ON_3dVector n = ON_CrossProduct(b - a, c - a);
    if (!n.Unitize()) return;
    const int i = int(m.vertices.size());
    for (const ON_3dPoint& p : {a, b, c}) {
        m.vertices.push_back(p);
        m.normals.push_back(n);
    }
    m.faces.push_back({i, i + 1, i + 2, i + 2});
}

// A convex polygon's part where lo <= t <= hi (t: a value at each corner, linear across it).
std::vector<std::pair<ON_3dPoint, double>> clipBand(std::vector<std::pair<ON_3dPoint, double>> poly, double lo, double hi)
{
    auto cut = [](const std::vector<std::pair<ON_3dPoint, double>>& in, double edge, bool keepAbove) {
        std::vector<std::pair<ON_3dPoint, double>> out;
        const size_t n = in.size();
        for (size_t i = 0; i < n; ++i) {
            const auto& a = in[i];
            const auto& b = in[(i + 1) % n];
            const bool ina = keepAbove ? a.second >= edge : a.second <= edge;
            const bool inb = keepAbove ? b.second >= edge : b.second <= edge;
            if (ina) out.push_back(a);
            if (ina != inb) {
                const double s = (edge - a.second) / (b.second - a.second);
                out.push_back({a.first + s * (b.first - a.first), edge});
            }
        }
        return out;
    };
    poly = cut(poly, lo, true);
    if (poly.size() >= 3) poly = cut(poly, hi, false);
    return poly;
}

ON_Color mix(const ON_Color& a, const ON_Color& b, double t)
{
    t = std::clamp(t, 0.0, 1.0);
    auto ch = [t](int x, int y) { return int(std::lround(x + (y - x) * t)); };
    return ON_Color(ch(a.Red(), b.Red()), ch(a.Green(), b.Green()), ch(a.Blue(), b.Blue()));
}

void addCurves(Preview& pv, std::vector<std::shared_ptr<const ON_Curve>> curves, const ON_Color& c, float width)
{
    if (curves.empty()) return;
    PreviewMarks m;
    m.curves = std::move(curves);
    m.color = c;
    m.width = width;
    pv.marks.push_back(std::move(m));
}

void addMesh(Preview& pv, DisplayMesh m, const ON_Color& c)
{
    if (m.faces.empty()) return;
    pv.meshes.push_back({std::make_shared<const DisplayMesh>(std::move(m)), c});
}

// A mesh with a colour at each point: its faces in groups of about the same colour, each group one preview mesh.
void colouredMesh(const ON_Mesh& mesh, bool picked, const ON_Color& pickColour, Preview& pv)
{
    std::map<unsigned, DisplayMesh> groups;
    for (int f = 0; f < mesh.m_F.Count(); ++f) {
        const ON_MeshFace& face = mesh.m_F[f];
        const int n = face.IsQuad() ? 4 : 3;
        int r = 0, g = 0, b = 0;
        for (int k = 0; k < n; ++k) {
            const ON_Color c = mesh.m_C[face.vi[k]];
            r += c.Red(), g += c.Green(), b += c.Blue();
        }
        ON_Color avg(r / n, g / n, b / n);
        if (picked) avg = mix(avg, pickColour, 0.6);
        const unsigned key = (unsigned(avg.Red() >> 3) << 10) | (unsigned(avg.Green() >> 3) << 5) | unsigned(avg.Blue() >> 3);
        DisplayMesh& dm = groups[key];
        const ON_3dPoint p0(mesh.m_V[face.vi[0]]), p1(mesh.m_V[face.vi[1]]), p2(mesh.m_V[face.vi[2]]);
        addTriangle(dm, p0, p1, p2);
        if (n == 4) addTriangle(dm, p0, p2, ON_3dPoint(mesh.m_V[face.vi[3]]));
    }
    for (auto& [key, dm] : groups) {
        const ON_Color c(int(((key >> 10) & 31) * 255 / 31), int(((key >> 5) & 31) * 255 / 31), int((key & 31) * 255 / 31));
        addMesh(pv, std::move(dm), c);
    }
}

void dimension(const ON_Geometry& g, const ON_Color& c, Preview& pv, DisplayOverlay& ov)
{
    // Its own size and words (the nodes set them as overrides of DNURBS's style), as the model draws it once baked.
    const auto* a = ON_Annotation::Cast(&g);
    const ON_DimStyle& style = a && a->HasDimensionStyleOverrides() ? a->DimensionStyle(defaultDimStyle()) : defaultDimStyle();
    const DimDrawing dr = anyDimensionDrawing(g, style, true);
    std::vector<std::shared_ptr<const ON_Curve>> curves;
    for (const auto& l : dr.lines)
        if (auto cv = polylineCurve(l)) curves.push_back(std::move(cv));
    addCurves(pv, std::move(curves), c, 1.2f);
    DisplayMesh arrows;
    for (const auto& a : dr.arrows) addTriangle(arrows, a[0], a[1], a[2]);
    addMesh(pv, std::move(arrows), c);
    std::string text = dr.text;
    // Words set on the dimension ("<>" standing for the measurement), which the layout does not read.
    if (const auto* d = ON_Dimension::Cast(&g); d && d->UserText() && *d->UserText()) {
        std::string own = utf8(ON_wString(d->PlainUserText()));
        if (own.empty()) own = utf8(ON_wString(d->UserText()));
        const size_t at = own.find("<>");
        if (at != std::string::npos) own.replace(at, 2, text);
        text = own;
    }
    if (!text.empty()) ov.tags.push_back({dr.textCenter, text, c, 10, false});
}

void hatch(const std::shared_ptr<const ON_Geometry>& g, const ON_Hatch& h, const ON_Color& c, bool gradient,
           const ON_Color& c2, Preview& pv)
{
    const auto& patterns = standardHatchPatterns();
    const int index = h.PatternIndex();
    const ON_HatchPattern& pattern = patterns[size_t(index >= 0 && index < int(patterns.size()) ? index : 0)];
    std::vector<std::shared_ptr<const ON_Curve>> outline;
    for (const auto& loop : hatchLoops(h))
        if (auto cv = polylineCurve(loop)) outline.push_back(std::move(cv));
    addCurves(pv, std::move(outline), c, 1.2f);
    if (gradient) {
        auto region = cachedHatchMesh(g);
        if (!region) return;
        ON_3dPoint s, e;
        h.GetGradientEndPoints(s, e);
        const ON_3dVector axis = e - s;
        const double len2 = axis * axis;
        if (!(len2 > 0)) {
            DisplayMesh m = *region;
            addMesh(pv, std::move(m), c);
            return;
        }
        constexpr int kBands = 24;
        std::vector<DisplayMesh> bands(kBands);
        for (const auto& f : region->faces) {
            std::vector<std::pair<ON_3dPoint, double>> tri;
            for (int k = 0; k < 3; ++k) {
                const ON_3dPoint p = region->vertices[size_t(f[size_t(k)])];
                tri.push_back({p, ((p - s) * axis) / len2});
            }
            for (int b = 0; b < kBands; ++b) {
                const double lo = b == 0 ? -1e300 : double(b) / kBands, hi = b == kBands - 1 ? 1e300 : double(b + 1) / kBands;
                const auto part = clipBand(tri, lo, hi);
                for (size_t k = 1; k + 1 < part.size(); ++k) addTriangle(bands[size_t(b)], part[0].first, part[k].first, part[k + 1].first);
            }
        }
        for (int b = 0; b < kBands; ++b) addMesh(pv, std::move(bands[size_t(b)]), mix(c, c2, (b + 0.5) / kBands));
        return;
    }
    if (fillsSolid(pattern)) {
        if (auto region = cachedHatchMesh(g)) {
            DisplayMesh m = *region;
            addMesh(pv, std::move(m), c);
        }
        return;
    }
    std::vector<std::shared_ptr<const ON_Curve>> lines;
    if (auto ls = cachedHatchLines(g, pattern))
        for (const auto& l : *ls)
            if (auto cv = polylineCurve(l)) lines.push_back(std::move(cv));
    addCurves(pv, std::move(lines), c, 1.0f);
}

}  // namespace

const wchar_t* const kWidth = L"dnurbs.display_width";
const wchar_t* const kSize = L"dnurbs.display_size";
const wchar_t* const kStyle = L"dnurbs.display_style";
const wchar_t* const kRotation = L"dnurbs.display_rotation";

void setColour(ON_Geometry& g, const ON_Color& c)
{
    g.SetUserString(kColour, hex(c));
    if (c.Alpha() > 0) setNumber(g, kOpacity, 255 - c.Alpha());
}

bool colourOf(const ON_Geometry& g, ON_Color& c)
{
    ON_wString s;
    if (!g.GetUserString(kColour, s) || !readHex(s, c)) return false;
    const double o = numberOf(g, kOpacity, 255);
    c.SetAlpha(255 - int(std::clamp(o, 0.0, 255.0)));
    return true;
}

void setColour2(ON_Geometry& g, const ON_Color& c) { g.SetUserString(kColour2, hex(c)); }

bool colour2Of(const ON_Geometry& g, ON_Color& c)
{
    ON_wString s;
    return g.GetUserString(kColour2, s) && readHex(s, c);
}

void setNumber(ON_Geometry& g, const wchar_t* key, double v)
{
    ON_wString s;
    s.Format(L"%.9g", v);
    g.SetUserString(key, s);
}

double numberOf(const ON_Geometry& g, const wchar_t* key, double fallback)
{
    ON_wString s;
    if (!g.GetUserString(key, s) || s.IsEmpty()) return fallback;
    const ON_String a(s);
    char* end = nullptr;
    const double d = std::strtod(a.Array(), &end);
    return end && *end == 0 && std::isfinite(d) ? d : fallback;
}

void setRole(ON_Geometry& g, const char* role) { g.SetUserString(kRole, ON_wString(role)); }

std::string roleOf(const ON_Geometry& g)
{
    ON_wString s;
    if (!g.GetUserString(kRole, s)) return {};
    return utf8(s);
}

const char* symbolStyleName(int style)
{
    static const char* names[] = {"Dot", "Square", "Triangle", "Diamond", "Cross", "Plus", "Star", "Ring", "Blob"};
    return style >= 0 && style < 9 ? names[style] : "Dot";
}

std::unique_ptr<ON_Geometry> bakeCopy(const ON_Geometry& g, ON_Color& colour, bool& coloured)
{
    coloured = false;
    if (roleOf(g) == "legend") return nullptr;
    coloured = colourOf(g, colour);
    if (coloured) colour.SetAlpha(0);  // objects are drawn opaque
    std::unique_ptr<ON_Geometry> copy(static_cast<ON_Geometry*>(g.Duplicate()));
    if (!copy) return nullptr;
    ON_ClassArray<ON_UserString> strings;
    copy->GetUserStrings(strings);
    for (int i = 0; i < strings.Count(); ++i)
        if (strings[i].m_key.Left(15) == L"dnurbs.display_") copy->SetUserString(strings[i].m_key, nullptr);  // no value: taken off
    return copy;
}

bool displayPreview(const std::shared_ptr<const ON_Geometry>& gp, bool picked, const ON_Color& pickColour, Preview& pv,
                    DisplayOverlay& ov)
{
    const ON_Geometry& g = *gp;
    ON_Color c(24, 160, 150);
    const bool tagged = colourOf(g, c);
    const std::string role = roleOf(g);
    const ON_Color shown = picked ? pickColour : c;

    if (role == "legend") {
        if (const auto* dot = ON_TextDot::Cast(&g)) ov.legend.push_back({c, utf8(ON_wString(dot->PrimaryText()))});
        return true;
    }
    if (const auto* dot = ON_TextDot::Cast(&g)) {
        DisplayOverlay::Tag t;
        t.at = dot->CenterPoint();
        t.text = utf8(ON_wString(dot->PrimaryText()));
        t.colour = tagged ? shown : (picked ? pickColour : ON_Color(40, 40, 40));
        t.size = float(numberOf(g, kSize, 10));
        t.boxed = role != "tag";
        ov.tags.push_back(std::move(t));
        return true;
    }
    if (const auto* p = ON_Point::Cast(&g); p && role == "symbol") {
        DisplayOverlay::Symbol s;
        s.at = p->point;
        s.style = int(numberOf(g, kStyle, 0));
        s.size = float(numberOf(g, kSize, 6));
        s.rotation = float(numberOf(g, kRotation, 0));
        s.fill = shown;
        ON_Color e;
        s.hasEdge = colour2Of(g, e);
        s.edge = picked ? pickColour : e;
        s.width = float(numberOf(g, kWidth, 1));
        ov.symbols.push_back(s);
        return true;
    }
    if (ON_Annotation::Cast(&g)) {
        dimension(g, tagged || picked ? shown : ON_Color(40, 40, 40), pv, ov);
        return true;
    }
    if (const auto* h = ON_Hatch::Cast(&g)) {
        ON_Color c2 = c;
        const bool gradient = role == "gradient" && colour2Of(g, c2);
        hatch(gp, *h, tagged || picked ? shown : ON_Color(90, 90, 90), gradient && !picked, c2, pv);
        return true;
    }
    if (const auto* m = ON_Mesh::Cast(&g); m && !tagged && m->m_C.Count() == m->m_V.Count() && m->m_V.Count() > 0) {
        colouredMesh(*m, picked, pickColour, pv);
        addCurves(pv, meshCreases(gp), picked ? pickColour : ON_Color(70, 90, 90), 1.2f);  // card 77M: its edges too
        return true;
    }
    // Card 44A: a point cloud with a colour per point (Colour by Attribute) drawn as dots in their colours.
    if (const auto* pc = ON_PointCloud::Cast(&g); pc && !tagged && pc->m_C.Count() == pc->m_P.Count() && pc->m_P.Count() > 0) {
        std::map<unsigned, PreviewMarks> byColour;
        for (int i = 0; i < pc->m_P.Count(); ++i) {
            const ON_Color c0 = pc->m_C[i];
            // At most 32 levels a channel, so a ramp gives a few dozen lists of dots, not one a point.
            const ON_Color q(c0.Red() & 0xf8, c0.Green() & 0xf8, c0.Blue() & 0xf8);
            PreviewMarks& m = byColour[unsigned(q) & 0xffffffu];
            m.dots.push_back(pc->m_P[i]);
            m.color = picked ? pickColour : q;
        }
        for (auto& [k, m] : byColour) pv.marks.push_back(std::move(m));
        return true;
    }
    if (!tagged) return false;
    // Tagged geometry in its own colour: curves at their width, points as dots, faces shaded with their edges.
    const float width = float(numberOf(g, kWidth, picked ? 2.6 : 1.8));
    if (const auto* cv = ON_Curve::Cast(&g)) {
        addCurves(pv, {std::shared_ptr<const ON_Curve>(gp, cv)}, shown, width);
        return true;
    }
    if (const auto* p = ON_Point::Cast(&g)) {
        PreviewMarks m;
        m.dots.push_back(p->point);
        m.color = shown;
        pv.marks.push_back(std::move(m));
        return true;
    }
    if (const auto* pc = ON_PointCloud::Cast(&g)) {
        PreviewMarks m;
        for (int i = 0; i < pc->m_P.Count(); ++i) m.dots.push_back(pc->m_P[i]);
        m.color = shown;
        pv.marks.push_back(std::move(m));
        return true;
    }
    if (auto mesh = cachedMesh(gp)) pv.meshes.push_back({mesh, shown});
    std::unique_ptr<ON_Brep> owned;
    const ON_Brep* b = ON_Brep::Cast(&g);
    if (!b)
        if (const auto* sf = ON_Surface::Cast(&g)) {
            owned.reset(sf->BrepForm());
            b = owned.get();
        }
    const ON_Color darker(shown.Red() * 3 / 4, shown.Green() * 3 / 4, shown.Blue() * 3 / 4);
    addCurves(pv, meshCreases(gp), darker, 1.2f);  // card 77M: a mesh's, as a brep's
    if (b) {
        std::vector<std::shared_ptr<const ON_Curve>> edges;
        for (int i = 0; i < b->m_E.Count(); ++i)
            if (ON_Curve* e = b->m_E[i].DuplicateCurve()) edges.push_back(std::shared_ptr<const ON_Curve>(e));
        addCurves(pv, std::move(edges), darker, 1.2f);
    }
    return true;
}

}  // namespace dn::nodes::display
