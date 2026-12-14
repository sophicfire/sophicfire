// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67E: a vehicle's package read off reference pictures (VehicleRead.h).
#include "core/VehicleRead.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/ImageSilhouette.h"
#include "core/MoreIntersect.h"

namespace dn::vehicle {

namespace {

std::string fmt(double v, int d = 3)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.*f", d, v);
    std::string s = b;
    while (s.find('.') != std::string::npos && (s.back() == '0' || s.back() == '.')) {
        const bool dot = s.back() == '.';
        s.pop_back();
        if (dot) break;
    }
    return s;
}

// A circle through points (least squares on x^2 + y^2 + a x + b y + c = 0).
bool fitCircle(const std::vector<ON_2dPoint>& pts, ON_2dPoint& centre, double& r)
{
    if (pts.size() < 5) return false;
    double sxx = 0, sxy = 0, syy = 0, sx = 0, sy = 0, sxz = 0, syz = 0, sz = 0;
    const double n = double(pts.size());
    for (const auto& p : pts) {
        const double z = p.x * p.x + p.y * p.y;
        sxx += p.x * p.x, sxy += p.x * p.y, syy += p.y * p.y, sx += p.x, sy += p.y;
        sxz += p.x * z, syz += p.y * z, sz += z;
    }
    // [sxx sxy sx; sxy syy sy; sx sy n] [a b c] = -[sxz syz sz]
    const double m[3][3] = {{sxx, sxy, sx}, {sxy, syy, sy}, {sx, sy, n}};
    const double v[3] = {-sxz, -syz, -sz};
    auto det3 = [](const double a[3][3]) {
        return a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) + a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
    };
    const double d = det3(m);
    if (std::fabs(d) < 1e-12) return false;
    double sol[3];
    for (int k = 0; k < 3; ++k) {
        double t[3][3];
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) t[i][j] = j == k ? v[i] : m[i][j];
        sol[k] = det3(t) / d;
    }
    centre = ON_2dPoint(-sol[0] / 2, -sol[1] / 2);
    const double rr = centre.x * centre.x + centre.y * centre.y - sol[2];
    if (!(rr > 0)) return false;
    r = std::sqrt(rr);
    return true;
}

// The features categories are told apart by (all shares, so the scale does not matter).
std::map<std::string, double> featuresOf(const std::map<std::string, double>& v)
{
    auto g = [&](const char* k) {
        auto it = v.find(k);
        return it == v.end() ? 0.0 : it->second;
    };
    std::map<std::string, double> f;
    const double len = g("length"), wb = g("wheelbase"), roof = g("roof");
    if (len <= 0 || wb <= 0 || roof <= 0) return f;
    f["wb_len"] = wb / len;
    f["fo_wb"] = g("front_overhang") / wb;
    f["ro_wb"] = g("rear_overhang") / wb;
    f["roof_len"] = roof / len;
    f["wheel_roof"] = g("wheel_d") / roof;
    f["gc_roof"] = g("ground_clearance") / roof;
    if (v.count("roof_rear")) f["rr_len"] = (wb + g("rear_overhang") - g("roof_rear")) / len;  // the roof's rear end from the tail
    if (v.count("deck")) f["deck_roof"] = g("deck") / roof;
    if (v.count("nose")) f["nose_roof"] = g("nose") / roof;
    return f;
}

double distanceOf(const std::map<std::string, double>& a, const std::map<std::string, double>& b)
{
    static const std::map<std::string, double> spread = {{"wb_len", 0.05}, {"fo_wb", 0.06}, {"ro_wb", 0.07}, {"roof_len", 0.04}, {"wheel_roof", 0.08},
                                                         {"gc_roof", 0.04}, {"rr_len", 0.06}, {"deck_roof", 0.08}, {"nose_roof", 0.08}};
    double d = 0;
    int n = 0;
    for (const auto& [k, x] : a) {
        auto it = b.find(k);
        if (it == b.end()) continue;
        const double s = spread.count(k) ? spread.at(k) : 0.1;
        d += (x - it->second) * (x - it->second) / (s * s);
        ++n;
    }
    return n ? std::sqrt(d / n) : 1e9;
}

std::string camel(const std::string& k)
{
    std::string key;
    bool up = true;
    for (char ch : k) {
        if (ch == '_') {
            up = true;
            continue;
        }
        key += up ? char(std::toupper(static_cast<unsigned char>(ch))) : ch;
        up = false;
    }
    return key;
}

}  // namespace

SideReading readSideView(const RgbImage& img, const ReadOptions& o)
{
    SideReading r;
    if (img.empty()) {
        r.why = "the picture is empty";
        return r;
    }
    const ObjectMask m = objectMask(img);
    if (m.empty()) {
        r.why = "nothing on the picture differs from its background (a side view on a plain background is needed)";
        return r;
    }
    const int x0 = int(std::floor(m.box.left)), x1 = int(std::ceil(m.box.right));
    const int W = m.width;
    std::vector<int> bottom(size_t(W), -1), top(size_t(W), -1);
    int ground = 0, roofRow = m.height;
    for (int x = std::max(0, x0); x <= std::min(W - 1, x1); ++x)
        for (int y = 0; y < m.height; ++y)
            if (m.at(x, y)) {
                if (top[size_t(x)] < 0) top[size_t(x)] = y;
                bottom[size_t(x)] = y;
            }
    int left = W, right = -1;
    for (int x = 0; x < W; ++x)
        if (bottom[size_t(x)] >= 0) {
            left = std::min(left, x), right = std::max(right, x);
            ground = std::max(ground, bottom[size_t(x)]);
            roofRow = std::min(roofRow, top[size_t(x)]);
        }
    const double heightPx = ground - roofRow + 1, lengthPx = right - left + 1;
    if (heightPx < 10 || lengthPx < 20) {
        r.why = "the vehicle on the picture is too small to read (" + fmt(lengthPx, 0) + " x " + fmt(heightPx, 0) + " pixels)";
        return r;
    }
    r.groundRow = ground;
    // Relations: what touches the ground (the wheels), in clusters of columns.
    const int band = std::max(2, int(std::lround(0.012 * heightPx)));
    std::vector<std::pair<int, int>> contacts;
    for (int x = left; x <= right; ++x) {
        if (bottom[size_t(x)] < ground - band) continue;
        if (!contacts.empty() && x - contacts.back().second <= 2) contacts.back().second = x;
        else contacts.emplace_back(x, x);
    }
    if (contacts.size() < 2) {
        r.why = contacts.empty() ? "nothing touches the ground on the picture" : "only one place touches the ground: not a side view (or the wheels are hidden)";
        return r;
    }
    // The underside between the first two wheels: its height is the ground clearance.
    std::vector<int> under;
    for (size_t i = 0; i + 1 < contacts.size(); ++i) {
        const int a = contacts[i].second, b = contacts[i + 1].first;
        for (int x = a + (b - a) / 3; x <= b - (b - a) / 3; ++x) under.push_back(bottom[size_t(x)]);
    }
    std::sort(under.begin(), under.end());
    const int underside = under.empty() ? ground : under[under.size() / 2];
    // Masses: each wheel a circle through the lower outline below the underside.
    for (const auto& [ca, cb] : contacts) {
        std::vector<ON_2dPoint> pts;
        const int c = (ca + cb) / 2;
        for (int dir : {-1, 1})
            for (int x = dir < 0 ? c : c + 1; x >= left && x <= right; x += dir) {
                const int yb = bottom[size_t(x)];
                if (yb <= underside + 1) break;
                pts.emplace_back(x + 0.5, yb + 1.0);  // the pixel's lower edge: the outline itself
            }
        ON_2dPoint centre;
        double rad = 0;
        // A dark tyre (most pictures: rubber against paint): the dark pixels joined to where it touches the ground, their
        // width across is the wheel's diameter (the arch hides only its top). Else the circle through the lower outline.
        {
            auto luma = [&](int x, int y) {
                const std::uint32_t c = img.at(x, y);
                return 0.299 * ((c >> 16) & 255) + 0.587 * ((c >> 8) & 255) + 0.114 * (c & 255);
            };
            std::vector<unsigned char> seen(size_t(W) * size_t(m.height), 0);
            std::vector<std::pair<int, int>> stack;
            for (int x = ca; x <= cb; ++x)
                for (int y = ground; y >= ground - band; --y)
                    if (m.at(x, y) && luma(x, y) < 90) stack.emplace_back(x, y);
            int bx0 = W, bx1 = -1, by0 = m.height, by1 = -1, count = 0;
            const int reach = int(0.6 * heightPx);
            while (!stack.empty() && count < 200000) {
                auto [x, y] = stack.back();
                stack.pop_back();
                if (x < 0 || y < 0 || x >= W || y >= m.height || seen[size_t(y) * size_t(W) + size_t(x)]) continue;
                seen[size_t(y) * size_t(W) + size_t(x)] = 1;
                if (!m.at(x, y) || luma(x, y) >= 90 || std::abs(x - (ca + cb) / 2) > reach || ground - y > reach) continue;
                ++count;
                bx0 = std::min(bx0, x), bx1 = std::max(bx1, x), by0 = std::min(by0, y), by1 = std::max(by1, y);
                stack.emplace_back(x + 1, y), stack.emplace_back(x - 1, y), stack.emplace_back(x, y + 1), stack.emplace_back(x, y - 1);
            }
            const double wpx = bx1 - bx0 + 1, hpx = by1 - by0 + 1;
            if (count > 20 && wpx > 4 && hpx >= 0.45 * wpx && wpx < 0.8 * lengthPx) {
                r.wheels.emplace_back(0.5 * (bx0 + bx1 + 1), wpx);
                continue;
            }
        }
        if (fitCircle(pts, centre, rad) && rad > 0.5 * (cb - ca + 1) && rad < heightPx) r.wheels.emplace_back(centre.x, 2 * rad);
        else r.wheels.emplace_back(0.5 * (ca + cb + 1), 0);
    }
    double dSum = 0;
    int dN = 0;
    for (const auto& w : r.wheels)
        if (w.second > 0) dSum += w.second, ++dN;
    if (!dN) {
        r.why = "the wheels' outlines could not be read (no wheel shows below the body)";
        return r;
    }
    const double wheelPx = dSum / dN;
    if (dN < int(r.wheels.size())) r.notes.push_back(std::to_string(int(r.wheels.size()) - dN) + " wheel(s) read only where they touch the ground (the others' size used)");
    // Which way it faces: the roof sits nearer the rear axle.
    if (o.facing != 0) r.facingRight = o.facing > 0;
    else {
        double rs = 0;
        int rn = 0;
        for (int x = left; x <= right; ++x)
            if (top[size_t(x)] >= 0 && top[size_t(x)] <= roofRow + std::max(1.0, 0.02 * heightPx)) rs += x, ++rn;
        const double roofMid = rn ? rs / rn : 0.5 * (left + right);
        const double wheelMid = 0.5 * (r.wheels.front().first + r.wheels.back().first);
        r.facingRight = roofMid <= wheelMid;
        r.notes.push_back(std::string("facing ") + (r.facingRight ? "right" : "left") + " (guessed: the roof sits nearer the rear axle; facing= says it)");
    }
    // The scale.
    std::string cat = o.category.empty() ? std::string() : idOf(o.category);
    if (o.wheelD > 0) {
        r.metresPerPixel = o.wheelD / wheelPx;
        r.scaleFrom = "the wheel diameter given (" + fmt(o.wheelD) + " m)";
    } else if (o.length > 0) {
        r.metresPerPixel = o.length / lengthPx;
        r.scaleFrom = "the length given (" + fmt(o.length) + " m)";
    }
    // u: along the vehicle, forward positive (pixels).
    auto u = [&](double x) { return r.facingRight ? x : -x; };
    std::vector<double> axles;
    for (const auto& w : r.wheels) axles.push_back(u(w.first));
    std::sort(axles.begin(), axles.end());
    const double uR = axles.front(), uF = axles.back();
    const double uTail = r.facingRight ? left : -double(right + 1), uNose = r.facingRight ? double(right + 1) : -double(left);
    auto colAt = [&](double uu) { return std::clamp(int(std::lround(r.facingRight ? uu : -uu)), left, right); };
    auto heightAt = [&](double uu) { return double(ground - top[size_t(colAt(uu))]); };
    // In pixels first.
    std::map<std::string, double> px;
    px["wheelbase"] = uF - uR;
    px["wheel_d"] = wheelPx;
    px["length"] = lengthPx;
    px["front_overhang"] = uNose - uF;
    px["rear_overhang"] = uR - uTail;
    px["roof"] = heightPx;
    px["ground_clearance"] = std::max(0, ground - underside);
    // Where the roof is: the top within 2.5 % of the height of its highest.
    const double tolRoof = std::max(1.0, 0.025 * heightPx);
    double uRf = -1e9, uRr = 1e9;
    for (int x = left; x <= right; ++x)
        if (top[size_t(x)] >= 0 && top[size_t(x)] <= roofRow + tolRoof) uRf = std::max(uRf, u(x)), uRr = std::min(uRr, u(x));
    if (uRf > -1e8) {
        px["roof_front"] = uF - uRf;
        px["roof_rear"] = uF - uRr;
    }
    r.wheels.clear();
    for (double a : axles) r.wheels.emplace_back(r.facingRight ? a : -a, wheelPx);
    // Scale from the category's wheel when nothing was given: the nearest category by shares first.
    std::map<std::string, double> provisional = px;
    {
        // Nose and deck in pixels need a metre; take them at shares of the length.
        provisional["nose"] = heightAt(uNose - 0.05 * lengthPx);
        provisional["deck"] = heightAt(uTail + 0.03 * lengthPx);
    }
    const auto fRead = featuresOf(provisional);
    for (const std::string& f : {"car", "heavy"})
        for (const std::string& id : idsOfFamily(f)) {
            Json e;
            std::string why;
            if (!library().resolve(id, e, why)) continue;
            Params prm;
            prm.category = id;
            std::map<std::string, double> num;
            std::vector<std::string> notes;
            if (!resolveNumbers(e, prm, num, notes, why)) continue;
            if (!num.count("length")) num["length"] = num["wheelbase"] + num["front_overhang"] + num["rear_overhang"];
            r.ranking.emplace_back(id, distanceOf(fRead, featuresOf(num)));
        }
    std::sort(r.ranking.begin(), r.ranking.end(), [](auto& a, auto& b) { return a.second < b.second; });
    if (r.ranking.size() > 4) r.ranking.resize(4);
    if (cat.empty() && !r.ranking.empty()) {
        cat = r.ranking.front().first;
        r.notes.push_back("category " + cat + " (the nearest by the read proportions; category= says it)");
    }
    r.category = cat;
    if (r.metresPerPixel <= 0) {
        Json e;
        std::string why;
        double d = 0.66;
        if (!cat.empty() && library().resolve(cat, e, why))
            if (const Json* pk = e.get("package")) d = pk->num("wheel_d", d);
        r.metresPerPixel = d / wheelPx;
        r.scaleFrom = "the " + (cat.empty() ? std::string("usual") : cat + "'s") + " wheel diameter, " + fmt(d) + " m (ASSUMED: wheel_d= or length= gives the scale)";
    }
    const double s = r.metresPerPixel;
    for (const auto& [k, v] : px) r.values[k] = v * s;
    // The bonnet's height 0.25 m behind the nose, the deck's 0.15 m ahead of the tail.
    r.values["nose"] = heightAt(uNose - 0.25 / s) * s;
    r.values["deck"] = heightAt(uTail + 0.15 / s) * s;
    // The rear glass's foot: behind the roof, where the top comes down to the deck.
    if (uRr < 1e8) {
        const double deckPx = r.values["deck"] / s;
        double found = uTail;
        for (double uu = uRr; uu >= uTail; uu -= 1)
            if (heightAt(uu) <= deckPx + 0.04 / s) {
                found = uu;
                break;
            }
        r.values["rear_glass_base"] = (uF - found) * s;
    }
    r.notes.push_back(std::to_string(axles.size()) + " wheels touch the ground" + (axles.size() > 2 ? " (the first and the last make the wheelbase)" : ""));
    r.notes.push_back("not read from the side: the width and the track (a front view gives them), the belt (where the glass starts)");
    r.ok = true;
    return r;
}

bool readFrontView(const RgbImage& img, double roofMetres, std::map<std::string, double>& values, std::vector<std::string>& notes)
{
    if (img.empty() || roofMetres <= 0) return false;
    const ObjectMask m = objectMask(img);
    if (m.empty()) {
        notes.push_back("the front view: nothing differs from its background");
        return false;
    }
    int ground = 0, topRow = m.height, left = m.width, right = -1;
    for (int y = 0; y < m.height; ++y)
        for (int x = 0; x < m.width; ++x)
            if (m.at(x, y)) ground = std::max(ground, y), topRow = std::min(topRow, y), left = std::min(left, x), right = std::max(right, x);
    const double h = ground - topRow + 1;
    if (h < 10) return false;
    const double s = roofMetres / h;
    values["width"] = (right - left + 1) * s;
    // The tyres: what touches the ground, the outermost two clusters' middles.
    const int band = std::max(2, int(std::lround(0.012 * h)));
    std::vector<std::pair<int, int>> c;
    for (int x = left; x <= right; ++x) {
        bool touch = false;
        for (int y = ground - band; y <= ground && !touch; ++y) touch = m.at(x, y);
        if (!touch) continue;
        if (!c.empty() && x - c.back().second <= 2) c.back().second = x;
        else c.emplace_back(x, x);
    }
    if (c.size() >= 2) {
        values["track"] = (0.5 * (c.back().first + c.back().second) - 0.5 * (c.front().first + c.front().second)) * s;
        values["wheel_w"] = 0.5 * ((c.back().second - c.back().first + 1) + (c.front().second - c.front().first + 1)) * s;
    } else {
        notes.push_back("the front view: the tyres could not be told apart where they touch the ground (no track read)");
    }
    notes.push_back("the front view scaled by the roof's height from the side (" + fmt(roofMetres) + " m)");
    return true;
}

std::string SideReading::text() const
{
    std::string t;
    if (!ok) return "could not read the side view: " + why;
    t += "read (metres): ";
    bool first = true;
    for (const auto& [k, v] : values) {
        t += (first ? "" : ", ") + k + " " + fmt(v, 3);
        first = false;
    }
    t += "\nscale: " + fmt(metresPerPixel * 1000, 2) + " mm a pixel, from " + scaleFrom;
    if (!ranking.empty()) {
        t += "\nnearest categories by proportion:";
        for (const auto& [id, d] : ranking) t += " " + id + " (" + fmt(d, 2) + ")";
    }
    for (const auto& n : notes) t += "\n- " + n;
    return t;
}

std::string readingCommand(const SideReading& r, double upm, const std::string& language)
{
    if (!r.ok || r.category.empty()) return {};
    std::string family;
    if (const Json* w = library().written(r.category))
        if (const Json* a = w->get("about")) family = a->str("family");
    std::string c = "Vehicle Type=" + r.category;
    if (!language.empty()) c += " Language=" + language;
    static const std::vector<std::string> any = {"wheelbase", "wheel_d", "front_overhang", "rear_overhang", "ground_clearance", "width", "track"};
    static const std::vector<std::string> cars = {"roof", "nose", "deck", "roof_front", "roof_rear", "rear_glass_base"};
    for (const auto& k : any)
        if (auto it = r.values.find(k); it != r.values.end()) c += " " + camel(k) + "=" + fmt(it->second * upm, 4);
    if (family == "car")
        for (const auto& k : cars)
            if (auto it = r.values.find(k); it != r.values.end()) c += " " + camel(k) + "=" + fmt(it->second * upm, 4);
    return c;
}

RgbImage renderSideView(const Package& p, double pxPerMetre, bool frontView)
{
    RgbImage img;
    ON_BoundingBox box;
    struct Item {
        std::unique_ptr<ON_Mesh> mesh;
        std::uint32_t colour;
        int order;
    };
    std::vector<Item> items;
    for (const Part& part : p.parts) {
        if (!part.geometry || part.hidden || part.role == "ground" || part.role == "well" || part.role == "cage" || part.role == "waterline" ||
            part.role == "person" || part.role == "power" || part.role == "luggage" || part.role == "seam")
            continue;
        std::unique_ptr<ON_Brep> own;
        const ON_Brep* b = ON_Brep::Cast(part.geometry.get());
        if (!b && part.geometry->HasBrepForm()) {
            own.reset(part.geometry->BrepForm());
            b = own.get();
        }
        if (!b) continue;
        auto mesh = meshOfBrep(*b, 0.01);
        if (!mesh || mesh->VertexCount() == 0) continue;
        const bool wheel = part.role == "wheel" || part.role == "gear";
        const bool glass = part.role == "window" || part.role == "glass" || part.role == "pane";
        box.Union(mesh->BoundingBox());
        items.push_back({std::move(mesh), wheel ? 0x303030u : glass ? 0xa8bccau : 0xd9d9d6u, wheel ? 2 : glass ? 1 : 0});
    }
    if (items.empty() || !box.IsValid()) return img;
    const double margin = 12;
    auto proj = [&](const ON_3fPoint& q) {
        const double a = frontView ? (box.m_max.y - q.y) : (q.x - box.m_min.x);
        return ON_2dPoint(margin + a * pxPerMetre, margin + (box.m_max.z - q.z) * pxPerMetre);
    };
    img.width = int(std::ceil(2 * margin + (frontView ? box.m_max.y - box.m_min.y : box.m_max.x - box.m_min.x) * pxPerMetre));
    img.height = int(std::ceil(2 * margin + (box.m_max.z - box.m_min.z) * pxPerMetre));
    img.pixels.assign(size_t(img.width) * size_t(img.height), 0xffffffu);
    std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.order < b.order; });
    for (const Item& it : items) {
        const ON_Mesh& m = *it.mesh;
        for (int f = 0; f < m.FaceCount(); ++f) {
            const ON_MeshFace& face = m.m_F[f];
            const int tris = face.IsQuad() ? 2 : 1;
            for (int t = 0; t < tris; ++t) {
                const int i0 = face.vi[0], i1 = face.vi[t == 0 ? 1 : 2], i2 = face.vi[t == 0 ? 2 : 3];
                const ON_2dPoint a = proj(m.m_V[i0]), b = proj(m.m_V[i1]), c = proj(m.m_V[i2]);
                const int ya = std::max(0, int(std::floor(std::min({a.y, b.y, c.y})))), yb = std::min(img.height - 1, int(std::ceil(std::max({a.y, b.y, c.y}))));
                const int xa = std::max(0, int(std::floor(std::min({a.x, b.x, c.x})))), xb = std::min(img.width - 1, int(std::ceil(std::max({a.x, b.x, c.x}))));
                const double area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
                if (std::fabs(area) < 1e-9) continue;
                for (int y = ya; y <= yb; ++y)
                    for (int x = xa; x <= xb; ++x) {
                        const double px = x + 0.5, py = y + 0.5;
                        const double w0 = ((b.x - px) * (c.y - py) - (c.x - px) * (b.y - py)) / area;
                        const double w1 = ((c.x - px) * (a.y - py) - (a.x - px) * (c.y - py)) / area;
                        const double w2 = 1 - w0 - w1;
                        if (w0 >= -1e-9 && w1 >= -1e-9 && w2 >= -1e-9) img.pixels[size_t(y) * size_t(img.width) + size_t(x)] = it.colour;
                    }
            }
        }
    }
    return img;
}

}  // namespace dn::vehicle
