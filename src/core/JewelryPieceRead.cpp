// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66B: a jewelry piece read back, measured, described, drawn and made as a size set (JewelryPiece.h).
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>

#include "core/Jewelry.h"
#include "core/JewelryFit.h"
#include "core/JewelryPiece.h"
#include "core/JewelryStyleLibrary.h"
#include "core/JewelryPreviews.h"
#include "core/Meshing.h"

namespace dn::jewelry::piece {

const char* const kParamsKey = "Jewelry.Params";
const char* const kIdKey = "Jewelry.PieceId";
const char* const kPartKey = "Jewelry.Part";
const char* const kGroupKey = "Jewelry.Group";
const char* const kDescKey = "Jewelry.Description";
const char* const kPlaceKey = "Jewelry.Place";

namespace {

constexpr double kPi = 3.14159265358979323846;

std::string fmt(double v, int decimals = 2)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    std::string s = buf;
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s;
}

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool bandRole(const std::string& r) { return r == "shank" || r == "band" || r == "hoop" || r == "link"; }

// ---------------------------------------------------------------- the band seen round its axis

struct BandSamples {
    bool ok = false;
    static constexpr int kBins = 72;
    std::vector<std::vector<double>> across;  // per angle bin: the points' places along the axis (mm)
    std::string why;
};

BandSamples bandSamples(const Piece& p)
{
    BandSamples S;
    if (!p.hasBand || !(p.innerRadius > 0)) return S.why = "no band (a ring, a bangle, a cuff or a collar)", S;
    const double k = p.scale > 0 ? p.scale : 1;
    ON_3dVector dir = p.axis.Direction();
    if (!dir.Unitize()) return S.why = "the band has no axis", S;
    const ON_3dPoint c = p.axis.PointAt(0.5);
    // The top: towards the first unit's face (a ring's head); else any direction square to the axis.
    ON_3dVector up = p.units.empty() ? ON_3dVector::ZAxis : ON_3dVector(p.units.front().face.origin - c);
    up = up - (up * dir) * dir;
    if (!up.Unitize()) {
        up = ON_CrossProduct(dir, ON_3dVector::XAxis);
        if (!up.Unitize()) up = ON_CrossProduct(dir, ON_3dVector::YAxis), up.Unitize();
    }
    const ON_3dVector side = ON_CrossProduct(dir, up);
    S.across.assign(BandSamples::kBins, {});
    MeshSettings ms;
    ms.maxDeviation = 0.03 * k;
    ms.maxEdge = std::clamp(0.05 * p.innerRadius, 0.2, 1.5) * k;
    int n = 0;
    for (const Part& part : p.parts) {
        if (!bandRole(part.role) || !part.geometry) continue;
        std::unique_ptr<ON_Brep> own;
        const ON_Brep* b = ON_Brep::Cast(part.geometry.get());
        if (!b)
            if (const auto* e = ON_Extrusion::Cast(part.geometry.get())) own.reset(e->BrepForm()), b = own.get();
        if (!b) continue;
        const DisplayMesh m = meshBrep(*b, ms);
        for (const ON_3dPoint& q : m.vertices) {
            const ON_3dVector d = q - c;
            const double x = (d * dir) / k;
            const ON_3dVector r = d - (d * dir) * dir;
            if (r.Length() / k < 0.4 * p.innerRadius) continue;  // a hinge or bridge near the axis: not the band
            double phi = std::atan2(r * side, r * up);  // 0 at the top
            int bin = int(std::floor((phi + kPi) / (2 * kPi) * BandSamples::kBins));
            bin = std::clamp(bin, 0, BandSamples::kBins - 1);
            S.across[size_t(bin)].push_back(x);
            ++n;
        }
    }
    if (n == 0) return S.why = "no band parts (shank, band) to read", S;
    S.ok = true;
    return S;
}

// The bin's strands: its places along the axis grouped where they part by more than `gap` mm.
int strandsIn(std::vector<double> xs, double gap = 0.35)
{
    if (xs.empty()) return 0;
    std::sort(xs.begin(), xs.end());
    int n = 1;
    for (size_t i = 1; i < xs.size(); ++i) n += xs[i] - xs[i - 1] > gap;
    return n;
}

int roleCount(const Piece& p, std::initializer_list<const char*> roles)
{
    int n = 0;
    for (const Part& q : p.parts)
        for (const char* r : roles) n += q.role == r;
    return n;
}

struct PMeasure {
    const char* name;
    const char* what;
    const char* unit;
    std::function<bool(const Piece&, double&, std::string&)> fn;
};

const std::vector<PMeasure>& pmeasures()
{
    static const std::vector<PMeasure> t = {
        {"band_open", "the share of the band's round (by angle about its axis) where there is no metal: a tension ring's or a cuff's opening", "share",
         [](const Piece& p, double& v, std::string& why) {
             const BandSamples S = bandSamples(p);
             if (!S.ok) return why = S.why, false;
             int empty = 0;
             for (const auto& b : S.across) empty += b.empty();
             v = double(empty) / BandSamples::kBins;
             return true;
         }},
        {"band_strands", "how many strands the band runs in side by side over its top half (a split shank or a crossover: 2)", "count",
         [](const Piece& p, double& v, std::string& why) {
             const BandSamples S = bandSamples(p);
             if (!S.ok) return why = S.why, false;
             // Over the top half (within 80 degrees of the top); the most strands that at least three bins show.
             std::map<int, int> bins;
             for (int i = 0; i < BandSamples::kBins; ++i) {
                 const double phi = -kPi + (i + 0.5) * 2 * kPi / BandSamples::kBins;
                 if (std::fabs(phi) > 80 * kPi / 180) continue;
                 ++bins[strandsIn(S.across[size_t(i)])];
             }
             int best = 0, run = 0;
             for (auto it = bins.rbegin(); it != bins.rend(); ++it) {
                 run += it->second;
                 if (run >= 3) {
                     best = it->first;
                     break;
                 }
             }
             v = best;
             return true;
         }},
        {"band_even", "how even the band's width is round it: its narrowest over its widest (a plain band 1, a signet a third)", "ratio",
         [](const Piece& p, double& v, std::string& why) {
             const BandSamples S = bandSamples(p);
             if (!S.ok) return why = S.why, false;
             std::vector<double> w;
             for (const auto& b : S.across)
                 if (b.size() >= 2) w.push_back(*std::max_element(b.begin(), b.end()) - *std::min_element(b.begin(), b.end()));
             if (w.size() < 6) return why = "too little of the band to read", false;
             std::sort(w.begin(), w.end());
             const double lo = w[w.size() / 10], hi = w[w.size() - 1 - w.size() / 10];
             v = hi > 0 ? lo / hi : 0;
             return true;
         }},
        {"band_width", "the band's widest along its axis (mm)", "mm",
         [](const Piece& p, double& v, std::string& why) {
             const BandSamples S = bandSamples(p);
             if (!S.ok) return why = S.why, false;
             double best = 0;
             for (const auto& b : S.across)
                 if (b.size() >= 2) best = std::max(best, *std::max_element(b.begin(), b.end()) - *std::min_element(b.begin(), b.end()));
             v = best;
             return true;
         }},
        {"has_bail", "bails and jump rings to hang it by", "count",
         [](const Piece& p, double& v, std::string&) {
             v = roleCount(p, {"bail"});
             return true;
         }},
        {"has_post", "posts (an earring's pin through the ear)", "count",
         [](const Piece& p, double& v, std::string&) {
             v = roleCount(p, {"post"});
             return true;
         }},
        {"has_pin", "a brooch's pin parts (stem, catch)", "count",
         [](const Piece& p, double& v, std::string&) {
             v = roleCount(p, {"pin"});
             return true;
         }},
    };
    return t;
}

const PMeasure* pmeasure(const std::string& name)
{
    for (const PMeasure& m : pmeasures())
        if (name == m.name) return &m;
    return nullptr;
}

std::string missText(double v, const dn::form::CriterionResult& r)
{
    if (r.hasMin && v < r.min) return fmt(v, 3) + ", needs at least " + fmt(r.min, 3) + " (" + fmt(r.min - v, 3) + " short)";
    if (r.hasMax && v > r.max) return fmt(v, 3) + ", needs at most " + fmt(r.max, 3) + " (" + fmt(v - r.max, 3) + " over)";
    return {};
}

CheckHook& hookRef()
{
    static CheckHook h;
    return h;
}

}  // namespace

std::vector<std::string> pieceMeasureNames()
{
    std::vector<std::string> out;
    for (const PMeasure& m : pmeasures()) out.push_back(m.name);
    return out;
}

std::vector<std::pair<std::string, double>> pieceMeasures(const Piece& p)
{
    std::vector<std::pair<std::string, double>> out;
    for (const PMeasure& m : pmeasures()) {
        double v = 0;
        std::string why;
        if (m.fn(p, v, why)) out.push_back({m.name, v});
    }
    return out;
}

dn::form::FitResult typeFit(const Piece& p, const std::string& typeId)
{
    const Json crit = typeCriteria(typeId);
    dn::form::FitResult out;
    out.style = typeIdOf(typeId);
    const Json* rec = crit.get("recognition");
    const Json* list = rec ? rec->get("criteria") : nullptr;
    if (!list || !list->isArray() || list->items.empty()) {
        out.error = "type " + typeId + " has no criteria";
        return out;
    }
    // 66A's measures through its own check; this card's here; the rows kept in the written order.
    Json theirs = Json::object();
    theirs.set("id", Json::string(out.style));
    Json tl = Json::array();
    for (const Json& c : list->items)
        if (!pmeasure(c.str("measure"))) tl.push(c);
    Json tr = Json::object();
    tr.set("criteria", tl);
    theirs.set("recognition", tr);
    dn::form::FitResult a;
    if (!tl.items.empty()) a = fit::fit(p, theirs);
    out.note = a.note;  // card 77N
    size_t ai = 0;
    for (const Json& c : list->items) {
        dn::form::CriterionResult r;
        if (const PMeasure* m = pmeasure(c.str("measure"))) {
            r.measure = m->name;
            r.what = c.str("what");
            r.hasMin = c.get("min") != nullptr, r.hasMax = c.get("max") != nullptr;
            r.min = c.num("min"), r.max = c.num("max");
            std::string why;
            double v = 0;
            r.measured = m->fn(p, v, why);
            r.value = v;
            if (!r.measured) r.miss = "not measured: " + why;
            else {
                r.pass = (!r.hasMin || v >= r.min - 1e-9) && (!r.hasMax || v <= r.max + 1e-9);
                if (!r.pass) r.miss = missText(v, r);
            }
        } else if (ai < a.rows.size()) {
            r = a.rows[ai++];
        } else {
            r.measure = c.str("measure");
            r.miss = a.error.empty() ? "not measured" : a.error;
        }
        out.passed += r.pass;
        out.rows.push_back(std::move(r));
    }
    return out;
}

// ---------------------------------------------------------------- description

std::string describe(const Built& b)
{
    std::ostringstream o;
    const Weights& w = b.weight;
    o << b.typeName;
    if (!b.params.style.empty()) {
        Json st;
        std::string why;
        std::string sname = b.params.style;
        if (styleLibrary().resolve(b.params.style, st, why)) sname = dn::style::text(st, "about", "name", sname);
        o << " in the " << sname << " style";
    }
    if (!b.sizeText.empty()) o << ", " << b.sizeText;
    o << ", " << (w.metalName.empty() ? b.piece.metal : w.metalName);
    if (!b.centreText.empty()) {
        int others = std::max(0, w.gems - 1);
        double rest = 0;
        std::optional<GemSpec> best;
        for (const Part& q : b.piece.parts)
            if (q.role == "gem" && q.geometry)
                if (auto gi = gemOf(*q.geometry)) {
                    if (!best || gi->spec.width * gi->spec.length > best->width * best->length) {
                        if (best) rest += gemCarats(*best);
                        best = gi->spec;
                    } else
                        rest += gemCarats(gi->spec);
                }
        const bool allSame = others > 0 && w.carats > 0 && std::fabs(rest / others - (w.carats - rest)) < 1e-3 * w.carats;
        if (allSame) o << "; " << w.gems << " stones of " << b.centreText;
        else {
            o << "; centre " << b.centreText;
            if (others > 0) o << ", and " << others << " more stone" << (others > 1 ? "s" : "") << " (" << fmt(rest, 2) << " ct)";
        }
    } else
        o << "; no stones";
    o << "; " << fmt(w.grams, 2) << " g of metal";
    if (w.carats > 0) o << ", " << fmt(w.carats, 2) << " ct in all";
    o << ". Moves: ";
    for (size_t i = 0; i < b.moves.size(); ++i) o << (i ? ", " : "") << b.moves[i];
    if (b.moves.empty()) o << "none (the band alone)";
    o << ". Parts:";
    std::vector<std::string> seen;
    for (const std::string& part : b.partOf)
        if (std::find(seen.begin(), seen.end(), part) == seen.end()) seen.push_back(part);
    for (size_t i = 0; i < seen.size(); ++i) {
        int n = 0;
        for (const std::string& part : b.partOf) n += part == seen[i];
        o << (i ? "," : "") << " " << seen[i] << " (" << n << ")";
    }
    o << ".";
    return o.str();
}

// ---------------------------------------------------------------- size sets

void setCheckHook(CheckHook hook) { hookRef() = std::move(hook); }
const CheckHook& checkHook() { return hookRef(); }

bool buildSet(const Params& base, const std::string& key, const std::vector<std::string>& values, std::vector<SetItem>& out,
              std::string& why, double gap, const std::atomic<bool>* cancel)
{
    out.clear();
    if (values.empty()) return why = "no values for the set", false;
    double x = 0;
    for (const std::string& v : values) {
        if (cancel && cancel->load()) return why = "cancelled", false;
        SetItem it;
        it.params = base;
        it.params.values[key] = v;
        if (key == "ring_size") it.params.values.erase("inner");
        if (!build(it.params, it.built, why)) {
            why = key + "=" + v + ": " + why;
            return false;
        }
        ON_BoundingBox bb;
        for (const Part& q : it.built.piece.parts)
            if (q.geometry) bb.Union(q.geometry->BoundingBox());
        const double w = bb.IsValid() ? bb.m_max.x - bb.m_min.x : 10;
        const double minX = bb.IsValid() ? bb.m_min.x : 0;
        // Side by side along x (a ring's finger axis is x: its width; the piece set down the row with gaps).
        it.offset = ON_3dVector(x - minX, 0, 0);
        x += w + gap;
        if (key == "ring_size") it.label = it.built.sizeText;
        else if (key == "centre") it.label = fmt(it.built.centre, 2) + " mm centre";
        else it.label = key + " " + v;
        if (checkHook()) it.check = checkHook()(it.built);
        out.push_back(std::move(it));
    }
    // Centred on the origin.
    const double shift = -0.5 * (x - gap);
    for (SetItem& it : out) it.offset.x += shift;
    return true;
}

// ---------------------------------------------------------------- reading back

namespace {

// A piece made by hand: its largest metal part, when it is a band round a hole (a ring, a bangle, a collar), taken as
// the band: its axis the thinnest way through its box, its inside the nearest its vertices come to that axis.
bool findBand(Piece& p, std::vector<std::string>& read)
{
    const double k = p.scale > 0 ? p.scale : 1;
    int best = -1;
    double bestSize = 0;
    for (size_t i = 0; i < p.parts.size(); ++i) {
        const Part& q = p.parts[i];
        if (q.role == "gem" || !q.geometry) continue;
        const double d = q.geometry->BoundingBox().Diagonal().Length();
        if (d > bestSize) bestSize = d, best = int(i);
    }
    if (best < 0) return false;
    Part& band = p.parts[size_t(best)];
    const ON_BoundingBox bb = band.geometry->BoundingBox();
    const ON_3dVector d = bb.Diagonal();
    int ax = 0;
    if (d.y < d[ax]) ax = 1;
    if (d.z < d[ax]) ax = 2;
    const double a = d[(ax + 1) % 3], b = d[(ax + 2) % 3];
    if (!(d[ax] < 0.8 * std::min(a, b))) return false;  // not flat enough to be a band round a hole
    ON_3dVector dir(0, 0, 0);
    dir[ax] = 1;
    const ON_3dPoint c = bb.Center();
    std::unique_ptr<ON_Brep> own;
    const ON_Brep* br = ON_Brep::Cast(band.geometry.get());
    if (!br)
        if (const auto* e = ON_Extrusion::Cast(band.geometry.get())) own.reset(e->BrepForm()), br = own.get();
    if (!br) return false;
    MeshSettings ms;
    ms.maxDeviation = 0.03 * k;
    ms.maxEdge = 0.02 * std::max(a, b);
    const DisplayMesh m = meshBrep(*br, ms);
    double rmin = 1e300, rmax = 0;
    for (const ON_3dPoint& q : m.vertices) {
        ON_3dVector v = q - c;
        v = v - (v * dir) * dir;
        rmin = std::min(rmin, v.Length()), rmax = std::max(rmax, v.Length());
    }
    if (!(rmax > 0) || rmin < 0.45 * rmax) return false;  // no hole through it
    band.role = 2 * rmin / k < 30 ? "shank" : "band";
    p.hasBand = true;
    p.axis = ON_Line(c - 0.5 * d[ax] * dir, c + 0.5 * d[ax] * dir);
    p.innerRadius = rmin / k;
    // The top: where the stones are (else the band's own +z).
    ON_3dPoint gemsAt(0, 0, 0);
    int n = 0;
    for (const Part& q : p.parts)
        if (q.role == "gem" && q.geometry) gemsAt += q.geometry->BoundingBox().Center(), ++n;
    if (n) {
        gemsAt = gemsAt / n;
        ON_3dVector up = gemsAt - c;
        up = up - (up * dir) * dir;
        if (up.Unitize() && !p.units.empty()) {
            p.units.front().face = ON_Plane(c + up * (rmax), ON_CrossProduct(dir, up), dir);
            // A face whose normal points out (up): x along the band's top, y along the axis.
            p.units.front().face = ON_Plane(c + up * rmax, ON_CrossProduct(up, dir), -dir);
        }
    }
    read.push_back("the band: " + fmt(2 * p.innerRadius, 2) + " mm inside, " + fmt(d[ax] / k, 2) + " mm wide, " + fmt((rmax - rmin) / k, 2) +
                   " mm thick at its thickest");
    return true;
}

}  // namespace

ReadBack readBack(const Piece& in, const std::string& carried)
{
    ReadBack r;
    if (!carried.empty()) {
        if (auto j = dn::json::parse(carried)) {
            std::string why;
            if (paramsFromJson(*j, r.params, &why)) {
                r.own = true;
                r.type = r.params.type;
                r.read.push_back("made by JewelryPiece: its type, style and every parameter as made");
                Built b;
                std::string bwhy;
                std::string desc;
                if (build(r.params, b, bwhy)) desc = b.description;
                std::ostringstream o;
                o << "A " << typeAbout(r.type).str("name", r.type) << " made by JewelryPiece.\n  " << paramsText(r.params) << "\n";
                if (!desc.empty()) o << "  " << desc << "\n";
                o << "  Change any value with JewelryPiece Edit (it is made again in place, one undo step).";
                r.text = o.str();
                return r;
            }
        }
    }
    // By hand: what can be read from the shape.
    Piece p = in;
    const bool band = p.hasBand || findBand(p, r.read);
    // The stones.
    std::vector<GemSpec> gems;
    for (const Part& q : p.parts)
        if (q.role == "gem" && q.geometry)
            if (auto gi = gemOf(*q.geometry)) gems.push_back(gi->spec);
    std::sort(gems.begin(), gems.end(), [](const GemSpec& a, const GemSpec& b) { return a.width * a.length > b.width * b.length; });
    if (!gems.empty()) {
        std::string cut = gemCutName(gems.front().cut);
        r.params.values["centre"] = fmt(gems.front().width, 2);
        r.params.values["cut"] = cut;
        r.read.push_back("the centre stone: " + fmt(gems.front().width, 2) + " mm " + lower(cut) + " (" + std::to_string(gems.size()) + (gems.size() == 1 ? " stone" : " stones") + " in all, by their gem data)");
        if (gems.size() > 1) r.params.values["accent"] = fmt(gems.back().width, 2);
    } else
        r.read.push_back("no stones with gem data (a stone modelled as a plain solid is read as metal)");
    if (band) {
        const double d = 2 * p.innerRadius;
        if (d < 30) {
            if (auto n = nearestRingSize("US", d)) {
                r.params.values["ring_size"] = "US:" + n->size;
                r.read.push_back("the ring size: US " + n->size + " (" + fmt(n->diameter, 2) + " mm, read " + fmt(d, 2) + " mm)");
            }
        } else {
            r.params.values["inner"] = fmt(d, 1);
            r.read.push_back("the inside: " + fmt(d, 1) + " mm");
        }
        for (const auto& [name, v] : pieceMeasures(p))
            if (name == "band_width") r.params.values["band_width"] = fmt(v, 2);
    } else
        r.unread.push_back("a band: none of the metal parts is a ring round a hole (a pendant, earrings or a brooch, or a band in several pieces)");
    r.unread.push_back("the metal: a shape does not say what it is made of (give Metal=)");
    r.unread.push_back("the style: style moves are read by check style_fit kind=jewelry, not here");
    // The type: every type's criteria on it, best first; only the families its shape can be.
    for (const std::string& id : typeIds()) {
        const std::string fam = typeFamily(id);
        if (band && (fam == "pendant" || fam == "earrings" || fam == "brooch")) continue;
        if (!band && (fam == "ring" || fam == "bracelet" || fam == "collar")) continue;
        if (band && fam == "ring" && p.innerRadius > 15) continue;
        if (band && (fam == "bracelet") && (p.innerRadius < 20 || p.innerRadius > 45)) continue;
        if (band && fam == "collar" && p.innerRadius < 45) continue;
        const dn::form::FitResult f = typeFit(p, id);
        if (f.total() == 0) continue;
        r.ranking.push_back({id, f.score()});
    }
    std::stable_sort(r.ranking.begin(), r.ranking.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    if (!r.ranking.empty() && r.ranking.front().second > 0) r.type = r.ranking.front().first;
    r.params.type = r.type;
    std::ostringstream o;
    if (r.type.empty()) o << "Not one of the jewelry types (no type's criteria pass on it).";
    else {
        o << "Read as a " << typeAbout(r.type).str("name", r.type) << " (" << int(std::lround(100 * r.ranking.front().second)) << " % of its criteria pass";
        if (r.ranking.size() > 1) {
            o << "; next ";
            for (size_t i = 1; i < std::min<size_t>(3, r.ranking.size()); ++i)
                o << (i > 1 ? ", " : "") << r.ranking[i].first << " " << int(std::lround(100 * r.ranking[i].second)) << " %";
        }
        o << ").";
    }
    o << "\n  Read:";
    for (const auto& s : r.read) o << "\n    " << s;
    o << "\n  Not read:";
    for (const auto& s : r.unread) o << "\n    " << s;
    if (!r.type.empty()) o << "\n  To make it as a type: JewelryPiece " << paramsText(r.params);
    r.text = o.str();
    return r;
}

// ---------------------------------------------------------------- pictures

std::vector<std::string> viewNames(const std::string& family)
{
    if (family == "ring" || family == "bracelet") return {"three-quarter", "through", "above"};
    if (family == "collar") return {"above", "front", "three-quarter"};
    return {"front", "side", "three-quarter"};
}

DiagramRequest viewRequest(const Built& b, int view)
{
    DiagramRequest rq = previews::requestFor(b.piece, false);
    auto custom = [&](ON_3dVector forward, ON_3dVector up) {
        forward.Unitize();
        ON_3dVector right = ON_CrossProduct(forward, up);
        right.Unitize();
        up = ON_CrossProduct(right, forward);
        up.Unitize();
        rq.view.kind = DiagramViewKind::Custom;
        rq.view.custom.perspective = false;
        rq.view.custom.forward = forward, rq.view.custom.right = right, rq.view.custom.up = up;
    };
    auto axon = [&](const ON_3dVector& from) {
        ON_3dVector f = -from;
        ON_3dVector up = ON_3dVector::ZAxis;
        custom(f, up - (up * f) / (f * f) * f);
    };
    const std::string fam = b.family;
    if (fam == "ring" || fam == "bracelet") {
        if (view == 0) axon(ON_3dVector(0.55, -1.0, 1.15));
        else if (view == 1) custom(ON_3dVector(-1, -0.05, -0.07), ON_3dVector::ZAxis);     // through the finger: the band a circle
        else custom(-ON_3dVector::ZAxis, ON_3dVector::XAxis);                      // from above, the finger up the page
    } else if (fam == "collar") {
        if (view == 0) custom(-ON_3dVector::ZAxis, ON_3dVector::YAxis);
        else if (view == 1) axon(ON_3dVector(0, -1, 0.12));
        else axon(ON_3dVector(0.6, -1, 0.8));
    } else {
        // Pendant, earrings, brooch: the face towards +z, its top +y.
        if (view == 0) custom(-ON_3dVector::ZAxis, ON_3dVector::YAxis);
        else if (view == 1) custom(fam == "brooch" ? ON_3dVector::YAxis : -ON_3dVector::XAxis, fam == "brooch" ? ON_3dVector::ZAxis : ON_3dVector::YAxis);
        else {
            ON_3dVector f(-0.6, 0.45, -0.95);
            custom(f, ON_3dVector::YAxis);
        }
    }
    return rq;
}

ON_Xform Place::xform() const
{
    ON_Xform to;
    to.Rotation(ON_Plane::World_xy, frame);
    return to * ON_Xform::DiagonalTransformation(scale);
}

std::string Place::text() const
{
    char buf[400];
    std::snprintf(buf, sizeof buf, "%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g", frame.origin.x, frame.origin.y, frame.origin.z, frame.xaxis.x,
                  frame.xaxis.y, frame.xaxis.z, frame.yaxis.x, frame.yaxis.y, frame.yaxis.z, scale);
    return buf;
}

bool Place::parse(const std::string& text, Place& out)
{
    double v[10];
    if (std::sscanf(text.c_str(), "%lf,%lf,%lf,%lf,%lf,%lf,%lf,%lf,%lf,%lf", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8], &v[9]) != 10)
        return false;
    out.frame = ON_Plane(ON_3dPoint(v[0], v[1], v[2]), ON_3dVector(v[3], v[4], v[5]), ON_3dVector(v[6], v[7], v[8]));
    out.scale = v[9];
    return out.frame.IsValid() && out.scale > 0;
}

}  // namespace dn::jewelry::piece
