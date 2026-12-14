// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Selecting by user text and by control points (docs/commands/select_keys_more.md): the parts the commands in
// commands/SelectKeysCommands.cpp use, here so the tests can reach them.
#include "core/SelectKeys.h"

#include <algorithm>
#include <set>

#include "core/ControlPoints.h"
#include "core/PointInput.h"

namespace dn {

namespace {

ON_wString wide(const std::string& s) { return ON_wString(ON_String(s.c_str())); }

}  // namespace

// ---- user text

// Every key = value an object carries: its attributes' first, then its geometry's.
std::vector<std::pair<ON_wString, ON_wString>> userTextOf(const Object& o)
{
    std::vector<std::pair<ON_wString, ON_wString>> out;
    for (const auto& [k, v] : o.userStrings) out.emplace_back(wide(k), wide(v));
    if (o.geometry && o.geometry->UserStringCount() > 0) {
        ON_ClassArray<ON_UserString> list;
        o.geometry->GetUserStrings(list);
        for (int i = 0; i < list.Count(); ++i) out.emplace_back(list[i].m_key, list[i].m_string_value);
    }
    return out;
}

// `text` matched by `pattern`, case aside; * any letters, ? one. An empty pattern matches only empty text.
bool userTextMatches(const ON_wString& text, const std::string& pattern)
{
    const ON_wString p = wide(pattern);
    if (p.IsEmpty()) return text.IsEmpty();
    return text.WildCardMatchNoCase(static_cast<const wchar_t*>(p));
}


// ---- control points picked

// The shown control point an input names: the one the window found under the click (Prompt::pickControlPoint), else
// one at the point given (an object snap's, or typed) within a small distance.
std::pair<ObjectId, int> controlPointOf(const Document& d, const Input& in, const ON_Plane& cplane,
                                        const std::optional<ON_3dPoint>& last)
{
    auto shown = [&](ObjectId id, int i) {
        const Object* o = d.find(id);
        return o && d.pointsOn(id) && d.isVisible(*o) && i >= 0 && i < int(controlPoints(*o->geometry).size()) && !d.isPointHidden(id, i);
    };
    if (in.kind == Input::Kind::Point && in.object && in.part >= 0) {
        if (shown(ObjectId(in.object), in.part)) return {ObjectId(in.object), in.part};
        return {0, -1};
    }
    std::optional<ON_3dPoint> at;
    if (in.kind == Input::Kind::Point) at = in.point;
    else if (in.kind == Input::Kind::Text) at = parsePoint(in.text, cplane, last);
    if (!at || !at->IsValid()) return {0, -1};
    const double tol = std::max(10 * d.absoluteTolerance(), 1e-6);
    std::pair<ObjectId, int> best{0, -1};
    double bestD = tol;
    for (ObjectId id : d.objectsWithPointsOn()) {
        const auto pts = controlPoints(*d.find(id)->geometry);
        for (int i = 0; i < int(pts.size()); ++i)
            if (const double dist = pts[size_t(i)].DistanceTo(*at); dist <= bestD && shown(id, i)) bestD = dist, best = {id, i};
    }
    return best;
}

// The control points of `id` joined to `start` through the points in `among` (next to each other along U or V; a closed
// direction wraps round), `start` itself included. A point with no U or V (a solid's corner, a mesh's vertex) joins none.
std::vector<int> connectedControlPoints(const ON_Geometry& g, int start, const std::set<int>& among)
{
    std::vector<int> out;
    if (!among.count(start)) return out;
    std::set<int> seen{start};
    std::vector<int> todo{start};
    while (!todo.empty()) {
        const int i = todo.back();
        todo.pop_back();
        out.push_back(i);
        for (int dir = 0; dir < 2; ++dir)
            for (int step : {-1, 1}) {
                bool atEnd = false;
                const int n = nextControlPoint(g, i, dir, step, atEnd);
                if (n < 0 || atEnd || n == i || !among.count(n) || !seen.insert(n).second) continue;
                todo.push_back(n);
            }
    }
    std::sort(out.begin(), out.end());
    return out;
}

// A surface's control points whose (i, j) lie between those of `a` and `b`, both ends included; empty when `g` is not a
// single surface or a point is not on its grid.
std::vector<int> controlPointRegion(const ON_Geometry& g, int a, int b)
{
    int nu = 0, nv = 0;
    std::vector<int> index;
    if (!controlPointGrid(g, nu, nv, index)) return {};
    auto cell = [&](int p) -> std::optional<std::pair<int, int>> {
        for (int j = 0; j < nv; ++j)
            for (int i = 0; i < nu; ++i)
                if (index[size_t(i + j * nu)] == p) return std::make_pair(i, j);
        return std::nullopt;
    };
    const auto ca = cell(a), cb = cell(b);
    if (!ca || !cb) return {};
    std::set<int> out;
    for (int j = std::min(ca->second, cb->second); j <= std::max(ca->second, cb->second); ++j)
        for (int i = std::min(ca->first, cb->first); i <= std::max(ca->first, cb->first); ++i) out.insert(index[size_t(i + j * nu)]);
    return {out.begin(), out.end()};
}

}  // namespace dn
