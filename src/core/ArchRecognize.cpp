// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35C (docs/commands/arch_objects_semantics.md): a building read from plain geometry (core/ArchRecognize.h).
#include "core/ArchRecognize.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <utility>

#include "core/BoundingBox.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "core/ObjectInfo.h"
#include "core/Units.h"
#include "core/arch/Placement.h"  // card 50D: placed components are no walls

namespace dn::arch {

namespace {

BuildingProvider& provider()
{
    static BuildingProvider p;
    return p;
}

bool close(double a, double b, double tol) { return std::abs(a - b) <= tol; }

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

double unitsPerMm(const Document& doc)
{
    const ON::LengthUnitSystem u = doc.units();
    if (u == ON::LengthUnitSystem::None || u == ON::LengthUnitSystem::Unset) return 1;
    const double s = ON::UnitScale(ON::LengthUnitSystem::Millimeters, u);
    return s > 0 && std::isfinite(s) ? s : 1;
}

ON_BoundingBox unionBox(const std::vector<Wall>& walls)
{
    ON_BoundingBox b;
    for (const Wall& w : walls)
        if (w.solid.box.IsValid()) b.Union(w.solid.box);
    return b;
}

}  // namespace

std::string compass8(const ON_2dVector& v)
{
    if (!(std::hypot(v.x, v.y) > 1e-12)) return {};
    static const char* const names[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    double bearing = std::atan2(v.x, v.y) * 180 / ON_PI;  // clockwise from north
    if (bearing < 0) bearing += 360;
    return names[int(std::floor(bearing / 45 + 0.5)) % 8];
}

ON_2dVector compassVector(const std::string& sideIn)
{
    std::string s;
    for (char c : sideIn)
        if (c != '-' && c != ' ' && c != '_') s += char(std::tolower(static_cast<unsigned char>(c)));
    static const std::pair<const char*, const char*> words[] = {{"north", "n"}, {"south", "s"}, {"east", "e"}, {"west", "w"}};
    for (const auto& [w, k] : words)
        for (size_t at = s.find(w); at != std::string::npos; at = s.find(w)) s.replace(at, std::string(w).size(), k);
    double ang = -1;  // bearing
    if (s == "n") ang = 0;
    else if (s == "ne") ang = 45;
    else if (s == "e") ang = 90;
    else if (s == "se") ang = 135;
    else if (s == "s") ang = 180;
    else if (s == "sw") ang = 225;
    else if (s == "w") ang = 270;
    else if (s == "nw") ang = 315;
    if (ang < 0) return ON_2dVector::ZeroVector;
    // Exact on the axes.
    if (ang == 0) return ON_2dVector(0, 1);
    if (ang == 90) return ON_2dVector(1, 0);
    if (ang == 180) return ON_2dVector(0, -1);
    if (ang == 270) return ON_2dVector(-1, 0);
    const double r = ang * ON_PI / 180;
    return ON_2dVector(std::sin(r), std::cos(r));
}

// The rooms on the low and the high side of an opening (the judge's _room_sides): their box faces on the opening's two
// ends (within tol), overlapping it along the wall by at least half its width, and reaching up past its middle.
// Card 36A: an opening in a wall off the axes: the smallest room whose box holds a point just past either face of the
// wall (at the opening's middle height).
void roomSides(Opening& op, const std::vector<Room>& rooms, double tol)
{
    const int a = op.axis, bb = 1 - op.axis;
    op.low.clear();
    op.high.clear();
    if (op.angled) {
        const double half = (op.through[1] - op.through[0]) / 2 + tol;
        const double z = op.sill + op.height / 2;
        for (int side = 0; side < 2; ++side) {
            const ON_2dVector n = side ? op.normal : -op.normal;
            const ON_3dPoint p(op.centre.x + half * n.x, op.centre.y + half * n.y, z);
            const Room* best = nullptr;
            for (const Room& r : rooms) {
                const ON_BoundingBox& b = r.box;
                if (!b.IsValid() || p.z < b.m_min.z || p.z > b.m_max.z || !r.holds(ON_2dPoint(p.x, p.y), 0)) continue;
                if (!best || r.area < best->area) best = &r;
            }
            if (best) (side ? op.high : op.low).push_back(best->id);
        }
        return;
    }
    for (const Room& r : rooms) {
        const ON_3dPoint lo = r.box.m_min, hi = r.box.m_max;
        const double over = std::min(hi[bb], op.along[1]) - std::max(lo[bb], op.along[0]);
        if (over < 0.5 * op.width || lo.z > op.sill + tol || hi.z < op.sill + 0.5 * op.height) continue;
        if (std::abs(hi[a] - op.through[0]) <= tol) op.low.push_back(r.id);
        else if (std::abs(lo[a] - op.through[1]) <= tol) op.high.push_back(r.id);
    }
}


bool isRoomName(const std::string& name)
{
    const std::string n = lower(name);
    if (n.rfind("room", 0) != 0) return false;
    return n.size() == 4 || !(std::isalnum(static_cast<unsigned char>(n[4])) || n[4] == '_');
}

std::vector<double> clusters(std::vector<double> values, double tol)
{
    std::sort(values.begin(), values.end());
    std::vector<std::vector<double>> groups;
    for (double v : values) {
        if (!groups.empty() && v - groups.back().back() <= tol) groups.back().push_back(v);
        else groups.push_back({v});
    }
    std::vector<double> out;
    for (const auto& g : groups) {
        double s = 0;
        for (double v : g) s += v;
        out.push_back(s / double(g.size()));
    }
    return out;
}

Solid solidOf(const Document& doc, const Object& o, bool withFaces)
{
    Solid s;
    s.id = o.id;
    s.name = o.name;
    if (!o.geometry) return s;
    s.kind = objectKindName(*o.geometry);
    s.box = objectBox(doc, o);
    std::unique_ptr<ON_Brep> holder;
    if (const ON_Brep* b = polysurfaceOf(o, holder)) {
        s.closed = b->IsSolid();
        if (s.closed) s.volume = brepVolume(*b).value;
        if (s.closed && b->m_V.Count() >= 3 && b->m_V.Count() <= 2000) {
            // Card 36A: the plan's convex hull (Andrew's monotone chain) of its vertices.
            std::vector<ON_2dPoint> pts;
            for (int i = 0; i < b->m_V.Count(); ++i) pts.emplace_back(b->m_V[i].point.x, b->m_V[i].point.y);
            std::sort(pts.begin(), pts.end(), [](const ON_2dPoint& p, const ON_2dPoint& q) { return p.x < q.x || (p.x == q.x && p.y < q.y); });
            auto cross = [](const ON_2dPoint& o2, const ON_2dPoint& a2, const ON_2dPoint& b2) {
                return (a2.x - o2.x) * (b2.y - o2.y) - (a2.y - o2.y) * (b2.x - o2.x);
            };
            std::vector<ON_2dPoint> h(2 * pts.size());
            size_t k = 0;
            for (size_t i = 0; i < pts.size(); ++i) {
                while (k >= 2 && cross(h[k - 2], h[k - 1], pts[i]) <= 0) --k;
                h[k++] = pts[i];
            }
            for (size_t i = pts.size() - 1, t = k + 1; i > 0; --i) {
                while (k >= t && cross(h[k - 2], h[k - 1], pts[i - 1]) <= 0) --k;
                h[k++] = pts[i - 1];
            }
            h.resize(k > 0 ? k - 1 : 0);
            if (h.size() >= 3) s.hull = std::move(h);
        }
        if (withFaces && b->m_F.Count() <= kMaxRows) {
            s.facesRead = true;
            const double tol = doc.absoluteTolerance();
            for (int fi = 0; fi < b->m_F.Count(); ++fi) {
                const ON_BrepFace& f = b->m_F[fi];
                const ON_Surface* srf = f.SurfaceOf();
                Face face;
                if (srf && srf->IsPlanar(nullptr, tol)) {
                    face.plane = true;
                    const ON_2dPoint mid = faceMiddleUv(*b, fi);
                    face.normal = outwardNormalAt(*b, fi, mid.x, mid.y);
                    std::unique_ptr<ON_Brep> one(b->DuplicateFace(fi, false));
                    if (one) {
                        face.box = tightBoxIn({one.get()}, ON_Plane::World_xy);
                        if (!face.box.IsValid()) face.box = one->BoundingBox();
                        // Only the upright faces' areas are read (a facade's); the others are not needed.
                        if (std::abs(face.normal.z) <= 1e-3) face.area = brepArea(*one).value;
                    }
                }
                s.faces.push_back(face);
            }
        }
    } else if (const ON_Mesh* m = ON_Mesh::Cast(o.geometry.get())) {
        s.closed = m->IsClosed();
        if (s.closed) s.volume = std::abs(meshVolume(*m));
    }
    return s;
}

std::vector<Opening> openingsOf(const Solid& wall, double tol)
{
    std::vector<Opening> out;
    if (!wall.box.IsValid()) return out;
    const double zmin = wall.box.m_min.z, zmax = wall.box.m_max.z;
    std::vector<const Face*> planes;
    for (const Face& f : wall.faces)
        if (f.plane && f.box.IsValid() && !f.normal.IsZero()) planes.push_back(&f);
    for (const Face* h : planes) {
        const ON_3dVector& n = h->normal;
        const ON_BoundingBox& b = h->box;
        if (n.z > -0.999 || b.m_max.z - b.m_min.z > tol) continue;
        const double z = b.m_min.z;
        if (z <= zmin + tol || z >= zmax - tol) continue;
        const double sx = b.m_max.x - b.m_min.x, sy = b.m_max.y - b.m_min.y;
        if (std::min(sx, sy) < 1 || std::max(sx, sy) < 100) continue;
        const int a = sx < sy ? 0 : 1;  // the thin side is the way through
        const int bb = 1 - a;
        const double b0 = b.m_min[bb], b1 = b.m_max[bb];
        std::vector<std::pair<double, double>> jambs;  // (where along, its foot)
        for (const Face* j : planes) {
            const ON_3dVector& jn = j->normal;
            const ON_BoundingBox& jb = j->box;
            if (std::abs(jn.z) > 1e-3 || std::abs(std::abs(jn[bb]) - 1) > 1e-3) continue;
            const double at = jb.m_min[bb];
            if (!(close(at, b0, tol) || close(at, b1, tol)) || !close(jb.m_max.z, z, tol)) continue;
            if (jb.m_min[a] > b.m_min[a] + tol || jb.m_max[a] < b.m_max[a] - tol) continue;
            jambs.emplace_back(at, jb.m_min.z);
        }
        double foot0 = 1e300, foot1 = 1e300;
        for (const auto& [at, zb] : jambs) {
            if (close(at, b0, tol)) foot0 = std::min(foot0, zb);
            if (close(at, b1, tol)) foot1 = std::min(foot1, zb);
        }
        if (foot0 == 1e300 || foot1 == 1e300) continue;
        const double foot = std::max(foot0, foot1);
        double sill = foot;
        bool door = true;
        for (const Face* s : planes) {
            const ON_BoundingBox& sb = s->box;
            if (s->normal.z < 0.999 || sb.m_min.z >= z - tol) continue;
            bool same = true;
            for (int k = 0; k < 2; ++k)
                if (!close(sb.m_min[k], b.m_min[k], tol) || !close(sb.m_max[k], b.m_max[k], tol)) same = false;
            if (same && close(sb.m_min.z, foot, tol) && sb.m_min.z > zmin + tol) sill = sb.m_min.z, door = false;
        }
        Opening op;
        op.wall = wall.id;
        op.axis = a;
        op.through[0] = b.m_min[a];
        op.through[1] = b.m_max[a];
        op.along[0] = b0;
        op.along[1] = b1;
        op.width = b1 - b0;
        op.sill = sill;
        op.head = z;
        op.height = z - sill;
        op.door = door;
        op.area = op.width * op.height;
        op.centre = ON_3dPoint(0, 0, (sill + z) / 2);
        op.centre[a] = (b.m_min[a] + b.m_max[a]) / 2;
        op.centre[bb] = (b0 + b1) / 2;
        op.normal = a == 0 ? ON_2dVector(1, 0) : ON_2dVector(0, 1);
        out.push_back(op);
    }
    return out;
}

std::vector<Opening> angledOpeningsOf(const Document& doc, const Object& o, const Solid& wall, double tol)
{
    std::vector<Opening> out;
    if (!o.geometry || !wall.box.IsValid() || !wall.facesRead) return out;
    // The upright faces' direction, area-weighted, modulo a right angle (4 theta).
    double c = 0, s = 0;
    for (const Face& f : wall.faces) {
        if (!f.plane || std::abs(f.normal.z) > 1e-3 || f.area <= 0) continue;
        const double th = std::atan2(f.normal.y, f.normal.x);
        c += f.area * std::cos(4 * th);
        s += f.area * std::sin(4 * th);
    }
    if (!(std::hypot(c, s) > 0)) return out;
    const double th = std::atan2(s, c) / 4;  // -45 .. 45 degrees
    if (std::abs(th) < 0.5 * ON_PI / 180) return out;
    const ON_3dPoint about = wall.box.Center();
    ON_Xform onto, back;
    onto.Rotation(-th, ON_3dVector::ZAxis, about);
    back.Rotation(th, ON_3dVector::ZAxis, about);
    std::unique_ptr<ON_Geometry> g(o.geometry->Duplicate());
    if (!g || !g->Transform(onto)) return out;
    Object turned = o;
    turned.geometry = std::shared_ptr<const ON_Geometry>(g.release());
    const Solid local = solidOf(doc, turned, true);
    for (Opening op : openingsOf(local, tol)) {
        op.wall = o.id;
        op.centre.Transform(back);
        const ON_3dVector n = op.axis == 0 ? ON_3dVector(1, 0, 0) : ON_3dVector(0, 1, 0);
        const ON_3dVector nw = back * n;
        op.normal = ON_2dVector(nw.x, nw.y);
        op.normal.Unitize();
        op.angled = true;
        out.push_back(op);
    }
    return out;
}

bool Room::holds(const ON_2dPoint& p, double slack) const
{
    if (plan.size() >= 3) {
        // Inside, or within slack of an edge.
        bool in = false;
        for (size_t i = 0, j = plan.size() - 1; i < plan.size(); j = i++) {
            const ON_2dPoint &a = plan[i], &b = plan[j];
            if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
        }
        if (in) return true;
        for (size_t i = 0, j = plan.size() - 1; i < plan.size(); j = i++) {
            const ON_2dVector e = plan[i] - plan[j];
            const double len2 = e.x * e.x + e.y * e.y;
            const double t = len2 > 0 ? std::clamp(((p - plan[j]) * e) / len2, 0.0, 1.0) : 0;
            if ((plan[j] + t * e - p).Length() <= slack) return true;
        }
        return false;
    }
    return box.IsValid() && p.x >= box.m_min.x - slack && p.x <= box.m_max.x + slack && p.y >= box.m_min.y - slack && p.y <= box.m_max.y + slack;
}

Room roomOfSolid(const Solid& s)
{
    Room r;
    r.id = s.id;
    r.plan = s.hull;
    r.name = s.name;
    r.label = s.name;
    if (isRoomName(s.name)) {
        std::string rest = s.name.substr(4);
        const size_t start = rest.find_first_not_of(" _-:");
        r.label = start == std::string::npos ? std::string() : rest.substr(start);
    }
    r.box = s.box;
    if (!s.box.IsValid()) return r;
    const double sx = s.box.m_max.x - s.box.m_min.x, sy = s.box.m_max.y - s.box.m_min.y, sz = s.box.m_max.z - s.box.m_min.z;
    r.shortSide = std::min(sx, sy);
    r.longSide = std::max(sx, sy);
    r.height = sz;
    r.area = sx * sy;
    if (s.closed && s.volume && sz > 1e-6) r.area = *s.volume / sz;
    return r;
}

namespace {

// Each opening's sill over the floor of its level (the levels known).
void sillsOverFloors(BuildingModel& m)
{
    const double tol = 20 * m.mm;
    for (Opening& op : m.openings) {
        double floor = -1e300;
        for (const Level& l : m.levels)
            if (l.z <= op.sill + tol) floor = std::max(floor, l.z);
        if (floor == -1e300) {
            for (const Wall& w : m.walls)
                if (w.solid.id == op.wall && w.solid.box.IsValid()) floor = w.solid.box.m_min.z;
        }
        op.sillAboveFloor = floor == -1e300 ? op.sill : op.sill - floor;
    }
}

// Levels from the rooms' floors, each room's level, rooms reaching past the next floor, and each opening's sill over
// the floor of its level.
void readLevels(BuildingModel& m)
{
    std::vector<double> floors;
    for (const Room& r : m.rooms)
        if (r.box.IsValid()) floors.push_back(r.box.m_min.z);
    const double tol = 20 * m.mm;
    const std::vector<double> zs = clusters(floors, tol);
    m.levels.clear();
    for (size_t i = 0; i < zs.size(); ++i) {
        Level l;
        l.index = int(i);
        l.name = "Level " + std::to_string(i + 1);
        l.z = zs[i];
        m.levels.push_back(l);
    }
    for (Room& r : m.rooms) {
        if (!r.box.IsValid()) continue;
        int best = -1;
        for (size_t i = 0; i < zs.size(); ++i)
            if (best < 0 || std::abs(zs[i] - r.box.m_min.z) < std::abs(zs[size_t(best)] - r.box.m_min.z)) best = int(i);
        r.level = best;
        if (best >= 0) {
            m.levels[size_t(best)].rooms.push_back(r.id);
            if (size_t(best) + 1 < zs.size() && r.box.m_max.z > zs[size_t(best) + 1] + tol) r.spansLevels = true;
        }
    }
    for (size_t i = 0; i < m.levels.size(); ++i) {
        Level& l = m.levels[i];
        if (i + 1 < m.levels.size()) {
            l.height = m.levels[i + 1].z - l.z;
        } else {
            double h = 0;
            for (const Room& r : m.rooms)
                if (r.level == int(i)) h = std::max(h, r.height);
            l.height = h;
        }
    }
    sillsOverFloors(m);
}

}  // namespace

void completeModel(BuildingModel& m, bool levelsGiven)
{
    m.box = unionBox(m.walls);
    const ON_3dPoint mid = m.box.IsValid() ? m.box.Center() : ON_3dPoint::Origin;
    for (Opening& op : m.openings) {
        if (op.object == 0) roomSides(op, m.rooms, m.tol);
        if (op.angled && std::hypot(op.normal.x, op.normal.y) > 1e-9) {
            // Card 36A: a wall off the axes looks the way of its own normal, to the side with no room (else away from the
            // walls' middle), in 8 compass directions.
            ON_2dVector out = op.normal;
            if (op.high.empty() && !op.low.empty()) out = op.normal;
            else if (op.low.empty() && !op.high.empty()) out = -op.normal;
            else if ((op.centre.x - mid.x) * op.normal.x + (op.centre.y - mid.y) * op.normal.y < 0) out = -op.normal;
            op.facing = compass8(out);
            continue;
        }
        const double t = (op.through[0] + op.through[1]) / 2;
        op.facing = op.axis == 1 ? (t > mid.y ? "N" : "S") : (t > mid.x ? "E" : "W");
    }
    for (Wall& w : m.walls) {
        std::vector<double> depths;
        for (int i : w.openings) depths.push_back(m.openings[size_t(i)].through[1] - m.openings[size_t(i)].through[0]);
        if (!depths.empty()) {
            std::sort(depths.begin(), depths.end());
            w.thickness = depths[depths.size() / 2];
        } else if (w.solid.box.IsValid()) {
            w.thickness = std::min(w.solid.box.m_max.x - w.solid.box.m_min.x, w.solid.box.m_max.y - w.solid.box.m_min.y);
        }
    }
    if (levelsGiven) sillsOverFloors(m);
    else readLevels(m);
}

BuildingModel recognizeSolids(const std::vector<Solid>& walls, const std::vector<Solid>& rooms, double tol, double openingTol,
                              double mm, const std::string& units, const std::map<ObjectId, std::vector<Opening>>* angled)
{
    BuildingModel m;
    m.tol = tol;
    m.mm = mm;
    m.units = units;
    for (const Solid& s : rooms) m.rooms.push_back(roomOfSolid(s));
    for (const Solid& s : walls) {
        Wall w;
        w.solid = s;
        std::vector<Opening> ops = openingsOf(s, openingTol);
        if (ops.empty() && angled)
            if (auto it = angled->find(s.id); it != angled->end()) ops = it->second;
        for (Opening& op : ops) {
            w.openings.push_back(int(m.openings.size()));
            m.openings.push_back(op);
        }
        m.walls.push_back(std::move(w));
    }
    completeModel(m, false);
    return m;
}

void setBuildingProvider(BuildingProvider p) { provider() = std::move(p); }

BuildingModel recognize(const Document& doc, const RecognizeOptions& o)
{
    const double mm = unitsPerMm(doc);
    const double tol = o.tol.value_or(50 * mm);
    const double openingTol = o.openingTol.value_or(2 * mm);
    if (provider()) {
        BuildingModel m;
        m.mm = mm;
        m.units = unitsShort(doc.units());
        m.tol = tol;
        if (provider()(doc, o, m)) {
            m.source = "objects";
            return m;
        }
    }
    auto has = [](const std::vector<ObjectId>& ids, ObjectId id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); };
    std::vector<Solid> walls, rooms;
    std::vector<Solid> others;
    std::vector<std::string> notes;
    std::map<ObjectId, std::vector<Opening>> angled;  // card 36A: walls off the axes
    for (ObjectId id : o.walls)
        if (!doc.find(id)) notes.push_back("no object with id " + std::to_string(id) + " (walls)");
    for (ObjectId id : o.rooms)
        if (!doc.find(id)) notes.push_back("no object with id " + std::to_string(id) + " (rooms)");
    for (const Object& obj : doc.objects()) {
        if (!obj.geometry) continue;
        const bool given = has(o.walls, obj.id) || has(o.rooms, obj.id);
        if (!given && (obj.hidden || !ON_UuidIsNil(obj.space))) continue;
        if (!given && o.counts && !o.counts(obj)) continue;  // card OPT-AREA: another design option
        if (has(o.rooms, obj.id) || (!given && o.findRooms && o.rooms.empty() && isRoomName(obj.name))) {
            Solid s = solidOf(doc, obj, false);
            if (s.box.IsValid()) rooms.push_back(std::move(s));
            continue;
        }
        if (has(o.walls, obj.id)) {
            walls.push_back(solidOf(doc, obj, true));
            if (openingsOf(walls.back(), openingTol).empty())
                if (auto a = angledOpeningsOf(doc, obj, walls.back(), openingTol); !a.empty()) angled[obj.id] = std::move(a);
            continue;
        }
        if (!ON_Brep::Cast(obj.geometry.get()) && !ON_Extrusion::Cast(obj.geometry.get()) && !ON_Mesh::Cast(obj.geometry.get())) {
            continue;  // curves, points, annotations: not part of the building
        }
        const bool polysurface = ON_Brep::Cast(obj.geometry.get()) || ON_Extrusion::Cast(obj.geometry.get());
        // Card 50D: a placed door or window (its frame is a ring with a hole) is no wall; read_building's components
        // section reads it.
        if (polysurface && place::isPlaced(obj)) {
            if (o.readOthers) others.push_back(solidOf(doc, obj, false));
            continue;
        }
        if (o.findWalls && o.walls.empty() && polysurface) {
            Solid s = solidOf(doc, obj, true);
            const bool named = lower(obj.name).rfind("wall", 0) == 0;
            bool wall = named || !openingsOf(s, openingTol).empty();
            if (!wall)
                if (auto a = angledOpeningsOf(doc, obj, s, openingTol); !a.empty()) angled[obj.id] = std::move(a), wall = true;
            if (wall) {
                walls.push_back(std::move(s));
                continue;
            }
            if (o.readOthers) others.push_back(std::move(s));
            continue;
        }
        if (o.readOthers) others.push_back(solidOf(doc, obj, has(o.facesOf, obj.id)));
    }
    BuildingModel m = recognizeSolids(walls, rooms, tol, openingTol, mm, unitsShort(doc.units()), &angled);
    m.others = std::move(others);
    m.notes = std::move(notes);
    if (m.rooms.empty()) m.notes.push_back("no rooms: name each room's closed solid 'Room <name>' (or give rooms=[ids])");
    if (m.walls.empty()) m.notes.push_back("no walls: no polysurface with an opening through it (or give walls=[ids])");
    return m;
}

}  // namespace dn::arch
