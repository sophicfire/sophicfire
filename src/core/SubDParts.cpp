// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// SubD parts for the node editor (SubDParts.h).
#include "core/SubDParts.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <sstream>

#include "core/Tr.h"

namespace dn {

namespace {
void fail(std::string* why, const std::string& w)
{
    if (why) *why = w;
}
double faceArea(const SubDNet& net, int f)
{
    // Half the length of the Newell vector (its unit normal times twice the area).
    ON_3dVector n(0, 0, 0);
    const auto& F = net.faces[size_t(f)];
    for (size_t i = 0; i < F.size(); ++i) {
        const ON_3dPoint& a = net.pts[size_t(F[i])];
        const ON_3dPoint& b = net.pts[size_t(F[(i + 1) % F.size()])];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n.Length() / 2;
}
}  // namespace

SubDParts subdParts(const SubDNet& net)
{
    SubDParts p;
    p.points = net.pts;
    for (const auto& [e, n] : net.edges()) {
        p.edges.push_back(e);
        p.creased.push_back(n != 2 || net.creases.count(e) != 0);
    }
    p.faces = net.faces;
    for (int f = 0; f < int(net.faces.size()); ++f) {
        p.centers.push_back(net.center(f));
        p.normals.push_back(net.normal(f));
        p.areas.push_back(faceArea(net, f));
    }
    return p;
}

std::vector<int> subdFacesByNormal(const SubDNet& net, const ON_3dVector& direction, double angleDegrees)
{
    std::vector<int> out;
    ON_3dVector d = direction;
    if (!d.Unitize()) return out;
    const double c = std::cos(std::clamp(angleDegrees, 0.0, 180.0) * ON_PI / 180) - 1e-12;
    for (int f = 0; f < int(net.faces.size()); ++f)
        if (net.normal(f) * d >= c) out.push_back(f);
    return out;
}

std::vector<int> subdFacesByArea(const SubDNet& net, double minArea, double maxArea)
{
    std::vector<int> out;
    for (int f = 0; f < int(net.faces.size()); ++f) {
        const double a = faceArea(net, f);
        if (a >= minArea - 1e-12 && a <= maxArea + 1e-12) out.push_back(f);
    }
    return out;
}

SubDBoxParts subdPartsInBox(const SubDNet& net, const ON_BoundingBox& box)
{
    SubDBoxParts out;
    std::vector<bool> in(net.pts.size());
    for (size_t i = 0; i < net.pts.size(); ++i) {
        in[i] = box.IsPointIn(net.pts[i]);
        if (in[i]) out.points.push_back(int(i));
    }
    int k = 0;
    for (const auto& [e, n] : net.edges()) {
        if (in[size_t(e.first)] && in[size_t(e.second)]) out.edges.push_back(k);
        ++k;
    }
    for (int f = 0; f < int(net.faces.size()); ++f)
        if (std::all_of(net.faces[size_t(f)].begin(), net.faces[size_t(f)].end(), [&](int i) { return in[size_t(i)]; }))
            out.faces.push_back(f);
    return out;
}

std::vector<int> validIndices(const std::vector<long long>& indices, int count)
{
    std::vector<int> out;
    std::set<int> seen;
    for (long long i : indices) {
        if (i < 0) i += count;
        if (i < 0 || i >= count) continue;
        if (seen.insert(int(i)).second) out.push_back(int(i));
    }
    return out;
}

bool moveSubDPoints(SubDNet& net, const std::vector<int>& points, const std::vector<ON_3dVector>& motions, std::string* why)
{
    if (motions.empty()) {
        fail(why, tr("No motion was given."));
        return false;
    }
    for (size_t i = 0; i < points.size(); ++i) {
        const int p = points[i];
        if (p < 0 || p >= int(net.pts.size())) continue;
        const ON_3dVector& m = motions.size() == 1 ? motions[0] : motions[std::min(i, motions.size() - 1)];
        net.pts[size_t(p)] += m;
    }
    return true;
}

bool setSubDCreases(SubDNet& net, const std::vector<int>& edges, bool on, std::string* why)
{
    const auto all = net.edges();
    for (int e : edges) {
        if (e < 0 || e >= int(all.size())) {
            fail(why, tr("There is no edge %1.", std::to_string(e)));
            return false;
        }
        const auto& [k, n] = all[size_t(e)];
        if (n != 2) continue;  // open edges are creases anyway
        if (on) net.creases.insert(k);
        else net.creases.erase(k);
    }
    return true;
}

std::vector<int> insetSubDFaces(SubDNet& net, const std::vector<int>& faces, double fraction, std::string* why)
{
    std::vector<int> ring;
    if (!(fraction > 0 && fraction < 1)) {
        fail(why, tr("The inset is a part of the way to the middle, more than 0 and less than 1."));
        return ring;
    }
    std::set<int> done;
    for (int f : faces) {
        if (f < 0 || f >= int(net.faces.size()) || !done.insert(f).second) continue;
        const std::vector<int> outer = net.faces[size_t(f)];
        const ON_3dPoint c = net.center(f);
        std::vector<int> inner;
        for (int p : outer) {
            net.pts.push_back(net.pts[size_t(p)] + fraction * (c - net.pts[size_t(p)]));
            inner.push_back(int(net.pts.size()) - 1);
        }
        net.faces[size_t(f)] = inner;
        const size_t n = outer.size();
        for (size_t k = 0; k < n; ++k) {
            const size_t k2 = (k + 1) % n;
            net.faces.push_back({outer[k], outer[k2], inner[k2], inner[k]});
            ring.push_back(int(net.faces.size()) - 1);
        }
    }
    return ring;
}

std::string indexListText(const std::vector<int>& list)
{
    std::string s;
    for (size_t i = 0; i < list.size(); ++i) s += (i ? "," : "") + std::to_string(list[i]);
    return s;
}

std::optional<std::vector<int>> readIndexList(const std::string& text)
{
    std::string t = text;
    for (char& c : t)
        if (c == ',' || c == ';' || c == '{' || c == '}' || c == '(' || c == ')' || c == '[' || c == ']') c = ' ';
    std::istringstream in(t);
    std::vector<int> out;
    std::string w;
    while (in >> w) {
        char* end = nullptr;
        const long v = std::strtol(w.c_str(), &end, 10);
        if (!end || *end) return std::nullopt;
        out.push_back(int(v));
    }
    return out;
}

}  // namespace dn
