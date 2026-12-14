// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66E: MakeReady's geometry (core/MakeReady.h).
#include "core/MakeReady.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>

#include "core/MeshBoolean.h"
#include "core/MeshCleanup.h"
#include "core/MeshHoles.h"
#include "core/MeshOffset.h"
#include "core/MeshWeld.h"
#include "core/ModelCheck.h"
#include "core/nodes/Json.h"

namespace dn::production {
namespace {

std::string fmt(double v, int d = 2)
{
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", d, v);
    std::string s = b;
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s;
}

double meshVolume(const ON_Mesh& m)
{
    SolidMesh s(m);
    return std::abs(s.volume());
}

ReadyDefaults builtInFor(const std::string& id)
{
    ReadyDefaults d;
    if (id == "Jewelry") {
        d.steps = {"print", "tree"};
    } else if (id == "Product") {
        d.steps = {"print"}, d.printer = "filament";
        d.bedX = 250, d.bedY = 210, d.bedGap = 8, d.lift = 0, d.supportSpacing = 4, d.supportTip = 0.8, d.supportColumn = 2.4, d.minWallPrint = 1.2;
        d.minWallCast = 2.0, d.sheetX = 600, d.sheetY = 400, d.kerf = 0.2, d.cutGap = 3, d.sheetThickness = 3;
    } else if (id == "Sculpture") {
        d.steps = {"split", "hollow", "gating"}, d.printer = "filament";
        d.bedX = 300, d.bedY = 300, d.bedGap = 10, d.lift = 0, d.supportSpacing = 8, d.supportTip = 1.5, d.supportColumn = 4, d.minWallPrint = 2;
        d.minWallCast = 5, d.maxPart = 600, d.shell = 7, d.drain = 25, d.pourCup = 90, d.runner = 28, d.gate = 18, d.vent = 10;
        d.sheetX = 1220, d.sheetY = 2440, d.kerf = 1, d.cutGap = 10, d.sheetThickness = 18;
    } else if (id == "Architecture") {
        d.steps = {"print", "cut"}, d.printer = "filament", d.modelScale = 200;
        d.bedX = 250, d.bedY = 210, d.bedGap = 6, d.lift = 0, d.supportSpacing = 4, d.supportTip = 0.6, d.supportColumn = 1.6, d.minWallPrint = 0.8;
        d.sheetX = 600, d.sheetY = 400, d.kerf = 0.15, d.cutGap = 2, d.sheetThickness = 1.5, d.cutMargin = 8, d.sheetMaterial = "board";
    }
    return d;
}

ReadyDefaults readFrom(const json::Value& v, ReadyDefaults d)
{
    if (const json::Value* st = v.get("steps"); st && st->isArray()) {
        d.steps.clear();
        for (const auto& x : st->items)
            if (x.isString()) d.steps.push_back(x.s);
    }
    d.modelScale = v.num("model_scale", d.modelScale);
    if (const json::Value* p = v.get("print")) {
        d.printer = p->str("printer", d.printer);
        d.bedX = p->num("bed_x", d.bedX), d.bedY = p->num("bed_y", d.bedY), d.bedGap = p->num("gap", d.bedGap), d.lift = p->num("lift", d.lift);
        d.overhang = p->num("overhang", d.overhang), d.supportSpacing = p->num("support_spacing", d.supportSpacing);
        d.supportTip = p->num("support_tip", d.supportTip), d.supportColumn = p->num("support_column", d.supportColumn);
        d.minWallPrint = p->num("min_wall", d.minWallPrint);
        d.orient = p->flag("orient", d.orient);
    }
    if (const json::Value* c = v.get("cast")) {
        d.minWallCast = c->num("min_wall", d.minWallCast);
        d.trunk = c->num("trunk", d.trunk), d.button = c->num("button", d.button), d.buttonHeight = c->num("button_height", d.buttonHeight);
        d.sprueLength = c->num("sprue_length", d.sprueLength), d.sprueAngle = c->num("sprue_angle", d.sprueAngle), d.treeGap = c->num("gap", d.treeGap);
        d.sprueMin = c->num("sprue_min", d.sprueMin), d.sprueMax = c->num("sprue_max", d.sprueMax);
        d.maxPart = c->num("max_part", d.maxPart), d.shell = c->num("shell", d.shell), d.drain = c->num("drain", d.drain);
        d.pourCup = c->num("pour_cup", d.pourCup), d.runner = c->num("runner", d.runner), d.gate = c->num("gate", d.gate), d.vent = c->num("vent", d.vent);
    }
    if (const json::Value* c = v.get("cut")) {
        d.sheetX = c->num("sheet_x", d.sheetX), d.sheetY = c->num("sheet_y", d.sheetY), d.kerf = c->num("kerf", d.kerf), d.cutGap = c->num("gap", d.cutGap);
        d.sheetThickness = c->num("thickness", d.sheetThickness), d.cutMargin = c->num("margin", d.cutMargin), d.sheetMaterial = c->str("material", d.sheetMaterial);
    }
    d.material = v.str("material", d.material), d.density = v.num("density", d.density);
    return d;
}

// Bits of one row of a sheet's grid.
struct Grid {
    int w = 0, h = 0, words = 0;
    std::vector<std::uint64_t> bits;
    Grid(int W, int H) : w(W), h(H), words((W + 63) / 64), bits(size_t(words) * size_t(H), 0) {}
    bool freeSpan(int row, int x0, int x1) const  // [x0, x1] inclusive
    {
        const std::uint64_t* r = &bits[size_t(row) * size_t(words)];
        for (int x = x0; x <= x1;) {
            const int wi = x >> 6, b = x & 63;
            const int end = std::min(x1, (wi << 6) + 63);
            const int n = end - x + 1;
            const std::uint64_t mask = (n == 64 ? ~0ull : ((1ull << n) - 1)) << b;
            if (r[wi] & mask) return false;
            x = end + 1;
        }
        return true;
    }
    void fill(int row, int x0, int x1)
    {
        std::uint64_t* r = &bits[size_t(row) * size_t(words)];
        for (int x = x0; x <= x1;) {
            const int wi = x >> 6, b = x & 63;
            const int end = std::min(x1, (wi << 6) + 63);
            const int n = end - x + 1;
            r[wi] |= (n == 64 ? ~0ull : ((1ull << n) - 1)) << b;
            x = end + 1;
        }
    }
};

struct Mask {
    int w = 0, h = 0;
    std::vector<std::vector<std::pair<int, int>>> rows;  // spans per row
    ON_2dPoint lowLeft;   // the rotated outline's box corner
    double angle = 0;
    double area = 0;
};

double segDist(const ON_2dPoint& p, const ON_2dPoint& a, const ON_2dPoint& b)
{
    const ON_2dVector ab = b - a;
    const double L = ab * ab;
    double t = L > 0 ? ((p - a) * ab) / L : 0;
    t = std::clamp(t, 0.0, 1.0);
    return p.DistanceTo(a + t * ab);
}

Mask maskOf(const std::vector<ON_2dPoint>& outline, double angleDeg, double cell, double grow)
{
    Mask m;
    m.angle = angleDeg;
    const double a = angleDeg * ON_PI / 180, ca = std::cos(a), sa = std::sin(a);
    std::vector<ON_2dPoint> r;
    for (const auto& p : outline) r.push_back(ON_2dPoint(ca * p.x - sa * p.y, sa * p.x + ca * p.y));
    double x0 = INFINITY, y0 = INFINITY, x1 = -INFINITY, y1 = -INFINITY;
    for (const auto& p : r) x0 = std::min(x0, p.x), y0 = std::min(y0, p.y), x1 = std::max(x1, p.x), y1 = std::max(y1, p.y);
    m.lowLeft = ON_2dPoint(x0, y0);
    const double ox = x0 - grow, oy = y0 - grow;
    m.w = std::max(1, int(std::ceil((x1 - x0 + 2 * grow) / cell)));
    m.h = std::max(1, int(std::ceil((y1 - y0 + 2 * grow) / cell)));
    m.rows.resize(size_t(m.h));
    const double reach = grow + 0.7072 * cell;
    for (int j = 0; j < m.h; ++j) {
        int start = -1;
        for (int i = 0; i <= m.w; ++i) {
            bool on = false;
            if (i < m.w) {
                const ON_2dPoint c(ox + (i + 0.5) * cell, oy + (j + 0.5) * cell);
                on = insidePolygon(r, c);
                for (size_t k = 0; !on && k < r.size(); ++k) on = segDist(c, r[k], r[(k + 1) % r.size()]) <= reach;
            }
            if (on && start < 0) start = i;
            if (!on && start >= 0) m.rows[size_t(j)].push_back({start, i - 1}), start = -1;
        }
    }
    return m;
}

}  // namespace

// ---------------------------------------------------------------- defaults

ReadyDefaults readyDefaults(const scales::Scale& s)
{
    static std::mutex lock;
    static std::map<std::string, std::pair<std::string, ReadyDefaults>> cache;  // id -> (text read, defaults)
    const std::string text = scales::scalesText();
    std::lock_guard<std::mutex> l(lock);
    if (auto it = cache.find(s.id); it != cache.end() && it->second.first == text) return it->second.second;
    ReadyDefaults d = builtInFor(s.id);
    if (const auto v = json::parse(text); v && v->isObject())
        if (const json::Value* list = v->get("scales"))
            for (const auto& e : list->items)
                if (e.str("id") == s.id)
                    if (const json::Value* mr = e.get("make_ready")) d = readFrom(*mr, d);
    cache[s.id] = {text, d};
    return d;
}

// ---------------------------------------------------------------- repair

std::string RepairReport::text() const
{
    std::string s;
    auto add = [&](int n, const char* one, const char* many) {
        if (n > 0) s += (s.empty() ? "" : ", ") + std::to_string(n) + " " + (n == 1 ? one : many);
    };
    add(degenerateRemoved, "face with no area removed", "faces with no area removed");
    add(welded, "point welded", "points welded");
    add(holesFilled, "hole filled", "holes filled");
    add(facesTurned, "face turned to match", "faces turned to match");
    if (turnedOut) s += std::string(s.empty() ? "" : ", ") + "turned to face out";
    if (s.empty()) s = "nothing to repair";
    s += closed ? "; closed" : "; still open";
    if (pieces > 1) s += ", " + std::to_string(pieces) + " shells";
    if (nonManifold) s += ", " + std::to_string(nonManifold) + " edges shared by more than two faces";
    if (selfCrossings) s += ", crosses itself in " + std::to_string(selfCrossings) + (selfCrossings >= 50 ? "+" : "") + " places (a slicer unions them)";
    return s;
}

RepairReport repairMesh(ON_Mesh& m, double tol)
{
    RepairReport r;
    if (m.FaceCount() == 0) return r;
    const MeshProblems first = meshProblems(m);
    // A closed mesh with a sliver or two at a pole is left alone (taking them out would open it).
    if (first.nakedEdges || first.flippedEdges || first.nonManifoldEdges) {
        // Welded first (an unwelded seam is not a hole), then slivers out, holes filled, faces turned one way.
        const int before = m.VertexCount();
        const int after = weldMesh(m, 180, tol);
        r.welded = std::max(0, before - after);
        if (first.degenerateFaces) r.degenerateRemoved = cullDegenerateMeshFaces(m, tol * 0.01).removed;
        r.holesFilled = fillMeshHoles(m, false).filled;
        r.facesTurned = unifyMeshNormals(m);
    }
    if (SolidMesh(m).volume() < 0) m.Flip(), r.turnedOut = true;
    const MeshProblems p = meshProblems(m);
    r.closed = p.nakedEdges == 0;
    r.pieces = std::max(1, p.pieces);
    r.nonManifold = p.nonManifoldEdges;
    r.selfCrossings = int(meshSelfIntersections(m, tol, 50).size());
    if (!m.HasFaceNormals()) m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    return r;
}

// ---------------------------------------------------------------- casting tree

CastingTree castingTree(const std::vector<TreePiece>& pieces, const TreeSettings& s)
{
    CastingTree t;
    struct Copy {
        const TreePiece* p;
        int n;
    };
    std::vector<Copy> copies;
    double d = 0;
    for (const auto& p : pieces) {
        if (p.mesh.FaceCount() == 0) continue;
        ON_BoundingBox b;
        p.mesh.GetBoundingBox(b);
        d = std::max(d, b.Diagonal().Length());
        for (int i = 0; i < std::max(1, p.copies); ++i) copies.push_back({&p, i});
    }
    if (copies.empty()) return t;
    const double tr = s.trunk / 2, a = s.angleDeg * ON_PI / 180;
    double sprueLength = s.sprueLength;
    double rho = tr + (sprueLength + 0.5 * d) * std::cos(a);
    t.perTier = std::max(1, int(std::floor(2 * ON_PI * rho / (0.85 * d + s.gap))));
    if (s.perTier > 0) {
        // As many as asked on a tier: the sprues made longer until they fit round the trunk.
        t.perTier = s.perTier;
        const double need = t.perTier * (0.85 * d + s.gap) / (2 * ON_PI);
        if (need > rho && std::cos(a) > 1e-6) sprueLength = std::max(sprueLength, (need - tr) / std::cos(a) - 0.5 * d), rho = need;
    }
    t.tiers = int((copies.size() + size_t(t.perTier) - 1) / size_t(t.perTier));
    const double tierH = 0.95 * d + s.gap;
    const ON_3dVector Z = ON_3dVector::ZAxis;
    const double z0 = s.base.z + s.buttonHeight + s.gap + 0.3 * d;
    double top = z0;
    for (size_t i = 0; i < copies.size(); ++i) {
        const int tier = int(i) / t.perTier, at = int(i) % t.perTier;
        const int inTier = std::min(t.perTier, int(copies.size()) - tier * t.perTier);
        const double phi = 2 * ON_PI * (at + (tier % 2 ? 0.5 : 0.0)) / inTier;
        const double z = z0 + tier * tierH;
        const ON_3dVector u(std::cos(phi) * std::cos(a), std::sin(phi) * std::cos(a), std::sin(a));
        const ON_3dPoint s0(s.base.x + 0.6 * tr * std::cos(phi), s.base.y + 0.6 * tr * std::sin(phi), z);
        const ON_3dPoint s1 = ON_3dPoint(s.base.x + tr * std::cos(phi), s.base.y + tr * std::sin(phi), z) + u * sprueLength;
        const TreePiece& p = *copies[i].p;
        ON_3dVector out = p.sprueOut;
        if (!out.Unitize()) out = -Z;
        ON_Xform turn;
        if ((out + u).Length() < 1e-9) {  // already pointing back along the sprue
            turn = ON_Xform::IdentityTransformation;
        } else if ((out - u).Length() < 1e-9) {
            turn.Rotation(ON_PI, Z, p.sprueAt);
        } else {
            turn.Rotation(out, -u, p.sprueAt);
        }
        // The piece's sprue point sunk a little into the sprue's end.
        const ON_3dPoint into = s1 - u * (0.25 * p.sprueDiameter);
        ON_Xform move = ON_Xform::TranslationTransformation(into - p.sprueAt) * turn;
        // Rolled about the sprue so the piece's thinnest side faces round the tree (a ring stands in a plane through the
        // trunk, as pieces are set on a wax tree): neighbours side by side, not across each other.
        {
            ON_BoundingBox pb;
            p.mesh.GetBoundingBox(pb);
            const ON_3dVector d = pb.Diagonal();
            ON_3dVector w(0, 0, 0);
            w[d.x <= d.y && d.x <= d.z ? 0 : d.y <= d.z ? 1 : 2] = 1;
            w.Transform(turn);
            const ON_3dVector wp = w - (w * u) * u;
            const ON_3dVector tangent(-std::sin(phi), std::cos(phi), 0);
            if (wp.Length() > 1e-6) {
                const double ang = std::atan2(ON_CrossProduct(wp, tangent) * u, wp * tangent);
                ON_Xform roll;
                roll.Rotation(ang, u, into);
                move = roll * move;
            }
        }
        ON_Mesh m(p.mesh);
        m.Transform(move);
        t.pieces.push_back(std::move(m));
        t.placed.push_back(move);
        t.names.push_back(p.name + (p.copies > 1 ? " " + std::to_string(copies[i].n + 1) : std::string()));
        t.sprues.push_back(tubeMesh(s0, s1, 0.6 * p.sprueDiameter, 0.5 * p.sprueDiameter, 12));
        t.sprueLines.push_back(ON_Line(s0, s1));
        t.sprueRadii.push_back(0.6 * p.sprueDiameter);
        top = std::max(top, s1.z + 0.5 * d);
    }
    const ON_3dPoint b0 = s.base, b1 = s.base + Z * s.buttonHeight;
    t.button = tubeMesh(b0, b1, s.button / 2, tr, 32);
    t.trunk = tubeMesh(b1 - Z * (0.2 * s.buttonHeight), ON_3dPoint(s.base.x, s.base.y, top), tr, 0.85 * tr, 24);
    t.trunkLine = ON_Line(b1 - Z * (0.2 * s.buttonHeight), ON_3dPoint(s.base.x, s.base.y, top));
    t.height = top - s.base.z;
    t.treeVolume = meshVolume(t.trunk) + meshVolume(t.button);
    for (const auto& sp : t.sprues) t.treeVolume += meshVolume(sp);
    return t;
}

// ---------------------------------------------------------------- print beds

PlateLayout plateLayout(const std::vector<PlateItem>& items, const PlateSettings& s)
{
    PlateLayout out;
    struct Inst {
        int item, copy;
        double w, h;
    };
    std::vector<Inst> all;
    const double W = s.bedX - 2 * s.margin, H = s.bedY - 2 * s.margin;
    for (size_t i = 0; i < items.size(); ++i)
        for (int c = 0; c < std::max(1, items[i].copies); ++c) all.push_back({int(i), c, items[i].w, items[i].h});
    std::stable_sort(all.begin(), all.end(), [](const Inst& a, const Inst& b) { return std::max(a.w, a.h) > std::max(b.w, b.h); });
    struct Row {
        double y, h, x;
    };
    std::vector<std::vector<Row>> plates;
    std::vector<double> used;
    for (const Inst& in : all) {
        // Lying with its long side along x (rows stay low), unless only the other way fits.
        bool turned = s.turn && in.h > in.w;
        double w = turned ? in.h : in.w, h = turned ? in.w : in.h;
        if (w > W || h > H) {
            std::swap(w, h), turned = !turned;
            if (!s.turn || w > W || h > H) {
                ++out.unplaced;
                continue;
            }
        }
        bool done = false;
        for (size_t pi = 0; pi < plates.size() && !done; ++pi) {
            auto& rows = plates[pi];
            for (auto& r : rows)
                if (r.x + w <= W + 1e-9 && h <= r.h + 1e-9) {
                    out.places.push_back({in.item, in.copy, int(pi), turned, s.margin + r.x, s.margin + r.y});
                    r.x += w + s.gap, used[pi] += in.w * in.h, done = true;
                    break;
                }
            if (done) break;
            const double y = rows.empty() ? 0 : rows.back().y + rows.back().h + s.gap;
            if (y + h <= H + 1e-9) {
                rows.push_back({y, h, w + s.gap});
                out.places.push_back({in.item, in.copy, int(pi), turned, s.margin, s.margin + y});
                used[pi] += in.w * in.h, done = true;
            }
        }
        if (!done) {
            plates.push_back({{0, h, w + s.gap}});
            used.push_back(in.w * in.h);
            out.places.push_back({in.item, in.copy, int(plates.size()) - 1, turned, s.margin, s.margin});
        }
    }
    out.plates = int(plates.size());
    for (double u : used) out.fill.push_back(u / (s.bedX * s.bedY));
    return out;
}

// ---------------------------------------------------------------- nesting

ON_Xform NestPlace::xform() const
{
    ON_Xform r;
    r.Rotation(angleDeg * ON_PI / 180, ON_3dVector::ZAxis, ON_3dPoint::Origin);
    return ON_Xform::TranslationTransformation(move.x, move.y, 0) * r;
}

SheetNest nestSheets(const std::vector<NestPart>& parts, const NestSettings& s)
{
    SheetNest out;
    const double cell = s.cell > 0 ? s.cell : std::max(s.sheetX, s.sheetY) / 200.0;
    const int W = int(std::floor((s.sheetX - 2 * s.margin) / cell)), H = int(std::floor((s.sheetY - 2 * s.margin) / cell));
    if (W < 1 || H < 1) return out;
    const double grow = 0.5 * (s.gap + s.kerf);
    struct Inst {
        int part, copy;
        double area;
    };
    std::vector<Inst> all;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (parts[i].outline.size() < 3) continue;
        const double a = std::abs(polygonArea(parts[i].outline));
        for (int c = 0; c < std::max(1, parts[i].copies); ++c) all.push_back({int(i), c, a});
    }
    std::stable_sort(all.begin(), all.end(), [](const Inst& a, const Inst& b) { return a.area > b.area; });
    std::vector<Grid> sheets;
    std::vector<double> used;
    std::map<int, std::vector<Mask>> masks;
    const int turns = s.turns >= 4 ? 4 : s.turns >= 2 ? 2 : 1;
    for (const Inst& in : all) {
        auto& ms = masks[in.part];
        if (ms.empty())
            for (int k = 0; k < turns; ++k) ms.push_back(maskOf(parts[size_t(in.part)].outline, k * (turns == 2 ? 180.0 : 90.0), cell, grow));
        bool placed = false;
        for (size_t si = 0; si <= sheets.size() && !placed; ++si) {
            if (si == sheets.size()) {
                if (int(sheets.size()) >= s.maxSheets) break;
                sheets.emplace_back(W, H), used.push_back(0);
            }
            Grid& g = sheets[si];
            int bestY = INT32_MAX, bestX = 0, bestK = -1;
            for (size_t k = 0; k < ms.size(); ++k) {
                const Mask& m = ms[k];
                if (m.w > W || m.h > H) continue;
                bool found = false;
                const int limit = bestK >= 0 ? bestY + ms[size_t(bestK)].h : H;  // a top edge no lower than the best so far is no better
                for (int y = 0; y + m.h <= H && !found && y + m.h <= limit; ++y)
                    for (int x = 0; x + m.w <= W; ++x) {
                        bool fits = true;
                        for (int j = 0; j < m.h && fits; ++j)
                            for (const auto& [a, b] : m.rows[size_t(j)])
                                if (!g.freeSpan(y + j, x + a, x + b)) {
                                    fits = false;
                                    break;
                                }
                        if (fits) {
                            // Lowest top edge first (keeps the nest low and tight), then leftmost.
                            if (bestK < 0 || y + m.h < bestY + ms[size_t(bestK)].h || (y + m.h == bestY + ms[size_t(bestK)].h && x < bestX))
                                bestY = y, bestX = x, bestK = int(k);
                            found = true;
                            break;
                        }
                    }
            }
            if (bestK < 0) {
                if (si + 1 == sheets.size() && used[si] == 0) {  // too large for an empty sheet
                    sheets.pop_back(), used.pop_back();
                    break;
                }
                continue;
            }
            const Mask& m = ms[size_t(bestK)];
            for (int j = 0; j < m.h; ++j)
                for (const auto& [a, b] : m.rows[size_t(j)]) g.fill(bestY + j, bestX + a, bestX + b);
            NestPlace p;
            p.part = in.part, p.copy = in.copy, p.sheet = int(si), p.angleDeg = m.angle;
            // The turned outline's box corner goes to its cell, grown by half the gap.
            const ON_2dPoint corner(s.margin + bestX * cell + grow, s.margin + bestY * cell + grow);
            p.move = corner - m.lowLeft;
            out.places.push_back(p);
            used[si] += in.area;
            placed = true;
        }
        if (!placed) ++out.unplaced;
    }
    out.sheets = int(sheets.size());
    for (double u : used) out.use.push_back(u / (s.sheetX * s.sheetY));
    return out;
}

// ---------------------------------------------------------------- hollowing

Hollow hollowMesh(const ON_Mesh& closed, double wall, double drain)
{
    Hollow h;
    if (closed.FaceCount() == 0 || wall <= 0) {
        h.why = "nothing to hollow";
        return h;
    }
    ON_Mesh m(closed);
    if (SolidMesh(m).volume() < 0) m.Flip();
    const double v0 = meshVolume(m);
    MeshOffsetResult r = offsetMesh(m, -wall, true, false);
    if (r.meshes.size() != 1) {
        h.why = "the inside could not be offset";
        return h;
    }
    h.mesh = std::move(r.meshes.front());
    const double v1 = std::abs(SolidMesh(h.mesh).volume());
    if (!(v1 > 0) || v1 >= v0) {
        h.why = "the offset went the wrong way";
        h.mesh = ON_Mesh();
        return h;
    }
    h.savedShare = 1 - v1 / v0;
    if (drain > 0) {
        // Up through the lowest wall.
        ON_BoundingBox b;
        m.GetBoundingBox(b);
        SolidMesh sm(m);
        const ON_3dPoint low(b.Center().x, b.Center().y, b.m_min.z);
        double floorZ = b.m_min.z;
        const auto x = sm.crossings(ON_3dPoint(low.x, low.y, b.m_min.z - 1), ON_3dVector::ZAxis);
        if (!x.empty()) floorZ = b.m_min.z - 1 + x.front().t;
        const ON_Mesh pin = tubeMesh(ON_3dPoint(low.x, low.y, floorZ - wall), ON_3dPoint(low.x, low.y, floorZ + 2.5 * wall), drain / 2, drain / 2, 24);
        MeshBooleanResult cut = meshBoolean(h.mesh, pin, MeshBoolOp::Difference);
        if (cut.error.empty() && cut.meshes.size() == 1 && cut.met) {
            h.mesh = std::move(cut.meshes.front());
            h.drained = true;
        } else {
            h.why = "the drain hole could not be cut" + (cut.error.empty() ? std::string() : " (" + cut.error + ")");
        }
    }
    return h;
}

// ---------------------------------------------------------------- gating

Gating gating(const SolidMesh& part, const std::vector<std::pair<ON_3dPoint, ON_3dVector>>& feeds, const GatingSettings& s)
{
    Gating g;
    if (part.empty()) return g;
    const ON_BoundingBox b = part.box();
    ON_3dVector side = s.side;
    side.z = 0;
    if (!side.Unitize()) side = ON_3dVector::XAxis;
    // The runner stands off the part's side.
    double reach = 0;
    for (const auto& p : part.points()) reach = std::max(reach, (p - b.Center()) * side);
    const ON_3dPoint c = b.Center();
    const ON_3dPoint runTop = ON_3dPoint(c.x, c.y, b.m_max.z + 1.2 * s.pourCup) + side * (reach + 1.5 * s.runner);
    const ON_3dPoint runLow = ON_3dPoint(runTop.x, runTop.y, b.m_min.z + 0.5 * s.gate);
    g.meshes.push_back(tubeMesh(runTop, runTop + ON_3dVector::ZAxis * (0.9 * s.pourCup), 0.5 * s.runner, 0.5 * s.pourCup, 32));
    g.names.push_back("pour cup");
    g.meshes.push_back(tubeMesh(runLow, runTop, 0.5 * s.runner, 0.5 * s.runner, 20));
    g.names.push_back("runner");
    for (const auto& [at, out] : feeds) {
        const ON_3dPoint onRunner(runTop.x, runTop.y, std::clamp(at.z, runLow.z, runTop.z));
        g.meshes.push_back(tubeMesh(onRunner, at - out * (0.3 * s.gate), 0.5 * s.gate, 0.5 * s.gate, 16));
        g.names.push_back("gate");
        ++g.gates;
    }
    // Vents from the high points (air and gas out), up to the cup's rim.
    std::vector<ON_3dPoint> highs;
    std::vector<size_t> order(part.points().size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t bb) { return part.points()[a].z > part.points()[bb].z; });
    const double apart = 0.35 * std::max(b.m_max.x - b.m_min.x, b.m_max.y - b.m_min.y);
    for (size_t i : order) {
        const ON_3dPoint& p = part.points()[i];
        if (p.z < b.m_min.z + 0.6 * (b.m_max.z - b.m_min.z)) break;
        // A local high: nothing higher nearby across.
        bool ok = true;
        for (const auto& h : highs) ok = ok && h.DistanceTo(p) > apart;
        if (!ok) continue;
        highs.push_back(p);
        if (highs.size() >= 3) break;
    }
    for (const auto& h : highs) {
        g.meshes.push_back(tubeMesh(h - ON_3dVector::ZAxis * (0.3 * s.vent), ON_3dPoint(h.x, h.y, runTop.z + 0.6 * s.pourCup), 0.5 * s.vent, 0.5 * s.vent, 12));
        g.names.push_back("vent");
        ++g.vents;
    }
    for (const auto& m : g.meshes) g.volume += meshVolume(m);
    return g;
}

// ---------------------------------------------------------------- supports

SupportMeshes supports(const std::vector<const SolidMesh*>& solids, double overhangDeg, double spacing, double tip, double column, double bedZ, double minHeight)
{
    SupportMeshes out;
    for (const Support& s : supportsUnder(solids, overhangDeg, spacing, bedZ, minHeight)) {
        const double len = s.top.z - s.bottom.z;
        const double tipLen = std::min(0.4 * len, 2.5 * column);
        const ON_3dPoint mid(s.top.x, s.top.y, s.top.z - tipLen);
        // A foot on the bed; a column; a thin tip into the part.
        if (len - tipLen > 1e-9) out.meshes.push_back(tubeMesh(s.bottom, mid, (s.onPart ? 0.5 : 0.75) * column, 0.5 * column, 8));
        out.meshes.push_back(tubeMesh(mid, s.top + ON_3dVector::ZAxis * (0.15 * tip), 0.5 * column, 0.5 * tip, 8));
        out.volume += ON_PI * 0.25 * column * column * (len - tipLen) + ON_PI / 12 * tipLen * (column * column + column * tip + tip * tip);
        ++out.count;
    }
    return out;
}

// ---------------------------------------------------------------- sprues on anything

std::vector<SprueSpot> sprueSpots(const SolidMesh& m, const ON_3dVector& preferIn, int count, double apart)
{
    std::vector<SprueSpot> out;
    ON_3dVector prefer = preferIn;
    if (!prefer.Unitize()) prefer = -ON_3dVector::ZAxis;
    const auto rays = wallRays(m, 3000);
    struct Cand {
        size_t i;
        double score;
    };
    std::vector<Cand> c;
    for (size_t i = 0; i < rays.size(); ++i)
        if (std::isfinite(rays[i].t)) c.push_back({i, rays[i].t * (0.35 + 0.65 * std::max(0.0, rays[i].n * prefer))});
    std::sort(c.begin(), c.end(), [](const Cand& a, const Cand& b) { return a.score > b.score; });
    for (const Cand& x : c) {
        if (int(out.size()) >= count) break;
        const ON_3dPoint p = rays[x.i].p;
        bool ok = true;
        for (const auto& s : out) ok = ok && s.at.DistanceTo(p) >= apart;
        if (ok) out.push_back({p, rays[x.i].n, rays[x.i].t});
    }
    return out;
}

}  // namespace dn::production
