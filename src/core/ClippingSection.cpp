// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/ClippingSection.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <list>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <unordered_map>

#include "core/ClippingPlane.h"
#include "core/Contour.h"
#include "core/Document.h"
#include "core/Hatch.h"
#include "core/Meshing.h"

namespace dn {

namespace {

const wchar_t* kStyleKey = L"dnurbs.section";

std::string trimmed(std::string s)
{
    while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
    size_t i = 0;
    while (i < s.size() && std::isspace((unsigned char)s[i])) ++i;
    return s.substr(i);
}

}  // namespace

std::string sectionStyleText(const SectionStyle& s)
{
    std::ostringstream out;
    out << "on=" << (s.on ? 1 : 0) << ";fill=" << (s.fill == SectionFill::Solid ? "solid" : s.fill == SectionFill::Hatch ? "hatch" : "none")
        << ";pattern=" << s.pattern << ";scale=" << s.patternScale << ";width=" << s.lineWidth << ";color=";
    if (s.color == ON_Color::UnsetColor) out << "object";
    else out << s.color.Red() << "," << s.color.Green() << "," << s.color.Blue();
    return out.str();
}

SectionStyle sectionStyleFromText(const std::string& text)
{
    SectionStyle s;
    std::istringstream in(text);
    std::string item;
    while (std::getline(in, item, ';')) {
        const size_t eq = item.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = trimmed(item.substr(0, eq)), v = trimmed(item.substr(eq + 1));
        if (k == "on") s.on = v == "1";
        else if (k == "fill") s.fill = v == "hatch" ? SectionFill::Hatch : v == "none" ? SectionFill::None : SectionFill::Solid;
        else if (k == "pattern") s.pattern = std::max(0, std::atoi(v.c_str()));
        else if (k == "scale") s.patternScale = std::max(1e-6, std::atof(v.c_str()));
        else if (k == "width") s.lineWidth = std::clamp(std::atof(v.c_str()), 1.0, 20.0);
        else if (k == "color") {
            int r = 0, g = 0, b = 0;
            if (v != "object" && std::sscanf(v.c_str(), "%d,%d,%d", &r, &g, &b) == 3) s.color = ON_Color(r, g, b);
            else s.color = ON_Color::UnsetColor;
        }
    }
    return s;
}

SectionStyle sectionStyle(const ON_Geometry& clippingPlane)
{
    ON_wString text;
    if (!clippingPlane.GetUserString(kStyleKey, text) || text.IsEmpty()) return {};
    const ON_String utf8(text);
    return sectionStyleFromText(static_cast<const char*>(utf8));
}

std::unique_ptr<ON_ClippingPlaneSurface> withSectionStyle(const ON_ClippingPlaneSurface& c, const SectionStyle& s)
{
    auto out = std::make_unique<ON_ClippingPlaneSurface>(c);
    if (!s.on) out->SetUserString(kStyleKey, nullptr);
    else {
        const ON_wString text(sectionStyleText(s).c_str());
        out->SetUserString(kStyleKey, static_cast<const wchar_t*>(text));
    }
    return out;
}

void sectionStyleToAttributes(const ON_Geometry& g, ON_3dmObjectAttributes& attrs)
{
    if (!isClippingPlane(g)) return;
    const SectionStyle s = sectionStyle(g);
    if (!s.on) return;
    ON_SectionStyle ss;
    ss.SetBoundaryVisible(true);
    ss.SetBoundaryWidthScale(s.lineWidth);
    ss.SetSectionFillRule(ON::SectionFillRule::SolidObjects);  // only closed objects are capped
    if (s.fill == SectionFill::Solid) {
        ss.SetBackgroundFillMode(ON_SectionStyle::SectionBackgroundFillMode::SolidColor);
        if (s.color != ON_Color::UnsetColor) ss.SetBackgroundFillColor(s.color, false);
    } else {
        ss.SetBackgroundFillMode(ON_SectionStyle::SectionBackgroundFillMode::None);
    }
    if (s.fill == SectionFill::Hatch) {
        ss.SetHatchIndex(s.pattern);
        ss.SetHatchScale(s.patternScale);
        if (s.color != ON_Color::UnsetColor) ss.SetHatchColor(s.color, false);
    }
    attrs.SetSectionAttributesSource(ON::SectionAttributesSource::FromObject);
    attrs.SetCustomSectionStyle(ss);
}

std::unique_ptr<ON_Geometry> sectionStyleFromAttributes(const ON_Geometry& g, const ON_3dmObjectAttributes& attrs)
{
    const auto* c = asClippingPlane(g);
    if (!c || sectionStyle(g).on) return nullptr;
    ON_SectionStyle ss;
    if (attrs.SectionAttributesSource() != ON::SectionAttributesSource::FromObject || !attrs.CustomSectionStyle(&ss)) return nullptr;
    SectionStyle s;
    s.on = true;
    s.lineWidth = std::clamp(ss.BoundaryWidthScale(), 1.0, 20.0);
    if (ss.HatchIndex() >= 0 && ss.HatchIndex() != ON_UNSET_INT_INDEX) {
        s.fill = SectionFill::Hatch;
        s.pattern = ss.HatchIndex();
        s.patternScale = ss.HatchScale() > 0 ? ss.HatchScale() : 1;
        s.color = ss.HatchColor(false);
    } else if (ss.BackgroundFillMode() == ON_SectionStyle::SectionBackgroundFillMode::None) {
        s.fill = SectionFill::None;
    } else {
        s.fill = SectionFill::Solid;
        s.color = ss.BackgroundFillColor(false);
    }
    return withSectionStyle(*c, s);
}

bool capsWhenCut(const ON_Geometry& g)
{
    if (const auto* b = ON_Brep::Cast(&g)) return b->IsSolid();
    if (const auto* e = ON_Extrusion::Cast(&g)) return e->IsSolid();
    if (const auto* m = ON_Mesh::Cast(&g)) return m->IsClosed();
    if (const auto* s = ON_SubD::Cast(&g)) return s->IsSolid();
    return false;
}

std::vector<std::vector<ON_3dPoint>> meshSectionLoops(const std::vector<ON_3dPoint>& vertices,
                                                      const std::vector<std::array<int, 4>>& faces, const ON_Plane& plane,
                                                      double join)
{
    std::vector<double> d(vertices.size());
    for (size_t i = 0; i < vertices.size(); ++i) d[i] = plane.plane_equation.ValueAt(vertices[i]);
    // Segments: each triangle the plane passes through gives one, from edge to edge.
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> segs;
    auto tri = [&](int a, int b, int c) {
        const int v[3] = {a, b, c};
        ON_3dPoint hit[2];
        int n = 0;
        for (int k = 0; k < 3 && n < 2; ++k) {
            const int p = v[k], q = v[(k + 1) % 3];
            const bool sp = d[size_t(p)] >= 0, sq = d[size_t(q)] >= 0;
            if (sp == sq) continue;
            const double t = d[size_t(p)] / (d[size_t(p)] - d[size_t(q)]);
            hit[n++] = vertices[size_t(p)] + t * (vertices[size_t(q)] - vertices[size_t(p)]);
        }
        if (n == 2 && hit[0].DistanceTo(hit[1]) > 1e-12) segs.emplace_back(hit[0], hit[1]);
    };
    for (const auto& f : faces) {
        tri(f[0], f[1], f[2]);
        if (f[2] != f[3]) tri(f[0], f[2], f[3]);
    }
    if (segs.empty()) return {};
    // Chain the segments: ends meeting at the same point (within `join`, by a grid of that size) are joined.
    const double cell = std::max(join, 1e-12);
    struct Key {
        long long x, y, z;
        bool operator==(const Key& o) const { return x == o.x && y == o.y && z == o.z; }
    };
    struct KeyHash {
        size_t operator()(const Key& k) const { return size_t(k.x * 73856093LL ^ k.y * 19349663LL ^ k.z * 83492791LL); }
    };
    auto keyOf = [&](const ON_3dPoint& p) { return Key{std::llround(p.x / cell), std::llround(p.y / cell), std::llround(p.z / cell)}; };
    std::unordered_map<Key, std::vector<size_t>, KeyHash> at;  // end key -> segment ends (2 * segment + end)
    for (size_t i = 0; i < segs.size(); ++i) {
        at[keyOf(segs[i].first)].push_back(2 * i);
        at[keyOf(segs[i].second)].push_back(2 * i + 1);
    }
    std::vector<bool> used(segs.size(), false);
    auto endPoint = [&](size_t e) { return e % 2 ? segs[e / 2].second : segs[e / 2].first; };
    // The next unused segment meeting end point p (its end there), or none.
    auto nextAt = [&](const ON_3dPoint& p) -> std::optional<size_t> {
        const Key k = keyOf(p);
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) {
                    auto it = at.find(Key{k.x + dx, k.y + dy, k.z + dz});
                    if (it == at.end()) continue;
                    for (size_t e : it->second)
                        if (!used[e / 2] && endPoint(e).DistanceTo(p) <= cell) return e;
                }
        return std::nullopt;
    };
    std::vector<std::vector<ON_3dPoint>> out;
    for (size_t s = 0; s < segs.size(); ++s) {
        if (used[s]) continue;
        used[s] = true;
        std::vector<ON_3dPoint> fwd{segs[s].first, segs[s].second};
        while (auto e = nextAt(fwd.back())) {
            used[*e / 2] = true;
            fwd.push_back(endPoint(*e ^ 1));
        }
        std::vector<ON_3dPoint> back;
        ON_3dPoint p = fwd.front();
        while (auto e = nextAt(p)) {
            used[*e / 2] = true;
            p = endPoint(*e ^ 1);
            back.push_back(p);
        }
        std::vector<ON_3dPoint> line(back.rbegin(), back.rend());
        line.insert(line.end(), fwd.begin(), fwd.end());
        if (line.size() > 2 && line.front().DistanceTo(line.back()) <= cell) line.back() = line.front();
        out.push_back(std::move(line));
    }
    // Pieces left open where the display mesh has a crack between faces: ends close together joined (greedily).
    const double gap = 1000 * cell;
    for (bool joined = true; joined;) {
        joined = false;
        for (size_t i = 0; i < out.size() && !joined; ++i) {
            auto& a = out[i];
            if (a.size() > 2 && a.front() == a.back()) continue;
            if (a.size() > 2 && a.front().DistanceTo(a.back()) <= gap) {
                a.push_back(a.front());
                joined = true;
                break;
            }
            for (size_t j = 0; j < out.size() && !joined; ++j) {
                if (i == j) continue;
                auto& b = out[j];
                if (b.size() > 2 && b.front() == b.back()) continue;
                if (a.back().DistanceTo(b.front()) <= gap) {
                    a.insert(a.end(), b.begin(), b.end());
                } else if (a.back().DistanceTo(b.back()) <= gap) {
                    a.insert(a.end(), b.rbegin(), b.rend());
                } else {
                    continue;
                }
                out.erase(out.begin() + std::ptrdiff_t(j));
                joined = true;
            }
        }
    }
    return out;
}

namespace {

struct CacheKey {
    const ON_Geometry* g;
    double e[4];
    double x[3];
    bool operator<(const CacheKey& o) const
    {
        if (g != o.g) return g < o.g;
        for (int i = 0; i < 4; ++i)
            if (e[i] != o.e[i]) return e[i] < o.e[i];
        for (int i = 0; i < 3; ++i)
            if (x[i] != o.x[i]) return x[i] < o.x[i];
        return false;
    }
};

struct CacheEntry {
    std::weak_ptr<const ON_Geometry> geometry;  // the cut is good while this is the same object
    std::shared_ptr<const SectionCut> cut;
    std::list<CacheKey>::iterator age;
};

std::mutex s_mutex;
std::map<CacheKey, CacheEntry> s_cache;
std::list<CacheKey> s_ages;  // most recently used first
long s_made = 0;
constexpr size_t kCacheSize = 4000;

std::shared_ptr<const SectionCut> makeCut(const ON_Geometry& g, const std::shared_ptr<const DisplayMesh>& mesh, const ON_Plane& plane)
{
    ON_BoundingBox box = g.BoundingBox();
    const double size = box.IsValid() ? std::max(box.Diagonal().Length(), 1e-9) : 1.0;
    auto cut = std::make_shared<SectionCut>();
    cut->loops = meshSectionLoops(mesh->vertices, mesh->faces, plane, 1e-7 * size);
    if (cut->loops.empty()) return nullptr;
    if (capsWhenCut(g)) {
        std::vector<std::unique_ptr<ON_PolylineCurve>> curves;
        std::vector<const ON_Curve*> raw;
        for (const auto& l : cut->loops) {
            if (l.size() < 4 || !(l.front() == l.back())) continue;
            ON_Polyline pl;
            for (const ON_3dPoint& p : l) pl.Append(plane.ClosestPointTo(p));
            curves.push_back(std::make_unique<ON_PolylineCurve>(pl));
            raw.push_back(curves.back().get());
        }
        for (auto& h : makeHatches(raw, plane, 0, 0, 1, 1e-6 * size)) cut->caps.push_back(std::shared_ptr<const ON_Geometry>(h.release()));
    }
    return cut;
}

}  // namespace

std::shared_ptr<const SectionCut> cachedSection(const std::shared_ptr<const ON_Geometry>& g, const ON_Plane& plane)
{
    if (!g) return nullptr;
    // Not cut at all: the box lies on one side.
    const ON_BoundingBox box = g->BoundingBox();
    if (!box.IsValid()) return nullptr;
    double lo = 1e300, hi = -1e300;
    ON_3dPoint corners[8];
    box.GetCorners(corners);
    for (const ON_3dPoint& c : corners) {
        const double v = plane.plane_equation.ValueAt(c);
        lo = std::min(lo, v), hi = std::max(hi, v);
    }
    if (lo > 0 || hi < 0) return nullptr;
    const CacheKey key{g.get(),
                       {plane.plane_equation.x, plane.plane_equation.y, plane.plane_equation.z, plane.plane_equation.d},
                       {plane.xaxis.x, plane.xaxis.y, plane.xaxis.z}};
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        auto it = s_cache.find(key);
        if (it != s_cache.end()) {
            if (it->second.geometry.lock() == g) {
                s_ages.splice(s_ages.begin(), s_ages, it->second.age);
                return it->second.cut;
            }
            s_ages.erase(it->second.age);
            s_cache.erase(it);
        }
    }
    const auto mesh = cachedMesh(g);
    std::shared_ptr<const SectionCut> cut = mesh ? makeCut(*g, mesh, plane) : nullptr;
    std::lock_guard<std::mutex> lock(s_mutex);
    ++s_made;
    s_ages.push_front(key);
    s_cache[key] = {g, cut, s_ages.begin()};
    while (s_cache.size() > kCacheSize) {
        s_cache.erase(s_ages.back());
        s_ages.pop_back();
    }
    return cut;
}

long sectionCutsMade()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    return s_made;
}

std::vector<ActiveSection> activeSections(const Document& doc, const ON_UUID& viewport, const std::vector<std::uint64_t>& moved,
                                          const ON_Xform& xf)
{
    std::vector<ActiveSection> out;
    int planes = 0;
    for (const Object& o : doc.objects()) {
        const auto* c = o.geometry ? asClippingPlane(*o.geometry) : nullptr;
        if (!c || !doc.isVisible(o) || !isOnIn(*c, viewport)) continue;
        if (++planes > kMaxClippingPlanes) break;  // as activeClippingPlanes: the first ones only
        const SectionStyle s = sectionStyle(*c);
        if (!s.on) continue;
        ON_Plane p = c->m_clipping_plane.m_plane;
        if (std::find(moved.begin(), moved.end(), o.id) != moved.end()) p.Transform(xf);
        p.UpdateEquation();
        out.push_back({o.id, p, s});
    }
    return out;
}

std::vector<std::unique_ptr<ON_Curve>> exactSectionCurves(const ON_Geometry& g, const ON_Plane& plane, double tol)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    if (const auto* m = ON_Mesh::Cast(&g)) {
        std::vector<ON_3dPoint> v;
        for (int i = 0; i < m->VertexCount(); ++i) v.push_back(m->Vertex(i));
        std::vector<std::array<int, 4>> f;
        for (int i = 0; i < m->FaceCount(); ++i) {
            const ON_MeshFace& mf = m->m_F[i];
            f.push_back({mf.vi[0], mf.vi[1], mf.vi[2], mf.vi[3]});
        }
        for (const auto& l : meshSectionLoops(v, f, plane, std::max(tol * 1e-3, 1e-12))) {
            ON_Polyline pl;
            for (const ON_3dPoint& p : l) pl.Append(p);
            out.push_back(std::make_unique<ON_PolylineCurve>(pl));
        }
        return out;
    }
    std::unique_ptr<ON_Brep> converted;
    const ON_Geometry* use = &g;
    if (const auto* e = ON_Extrusion::Cast(&g)) {
        converted.reset(e->BrepForm());
        use = converted.get();
    } else if (const auto* s = ON_SubD::Cast(&g)) {
        converted.reset(s->BrepForm());
        use = converted.get();
    }
    if (!use) return out;
    PlaneCut cut = cutWithPlane({use}, plane, tol);
    for (auto& c : cut.curves) out.push_back(std::move(c));
    return out;
}

}  // namespace dn
