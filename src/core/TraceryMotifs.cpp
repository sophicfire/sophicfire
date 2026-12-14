// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47C: tracery motifs as blocks of construction steps (core/TraceryMotifs.h). Our own constructions, drawn from
// the geometry: every motif is compass-and-straightedge steps of 47A with rules that keep each branch.
#include "core/TraceryMotifs.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <sstream>

namespace dn::tracery {

// The motif's step text, the fill's gaps limited to `keep` (all when null).
std::string textOf(const MotifSpec& s, const std::set<std::string>* keep);

namespace {

std::string num(double v)
{
    if (std::fabs(v) < 5e-13) v = 0;
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.10g", v);
    return buf;
}

int indexOf(const std::vector<std::string>& v, const std::string& s)
{
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i] == s) return int(i);
    return -1;
}

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// The star's step: {n/2} for five points or more, else a polygon.
int starStep(const MotifSpec& s) { return s.motif == "star" && s.count >= 5 ? 2 : 1; }

struct Text {
    std::string s;
    void line(const std::string& l) { s += l + "\n"; }
};

// The gaps of the fill: the circle touching A, B and C in the gap they leave (near the middle of their touching points),
// then the three gaps it leaves, `left` more times.
void fillGap(Text& t, const std::string& a, const std::string& b, const std::string& c, const std::string& name, int left,
             const std::set<std::string>* keep)
{
    if (keep && !keep->count(name)) return;  // too small for its bar: left out, and the gaps it would leave
    auto rule = [](const std::string& x) { return (x == "Outer" ? "in:" : "out:") + x; };
    t.line(name + "t1 = touch " + a + " " + b);
    t.line(name + "t2 = touch " + b + " " + c);
    t.line(name + "t3 = touch " + c + " " + a);
    t.line(name + "m = xy (x(" + name + "t1)+x(" + name + "t2)+x(" + name + "t3))/3 (y(" + name + "t1)+y(" + name + "t2)+y(" + name +
           "t3))/3  # inside the gap");
    t.line(name + " = tangent " + a + " " + b + " " + c + " " + rule(a) + " " + rule(b) + " " + rule(c) + " near:" + name +
           "m  # the circle filling the gap");
    t.line("g_" + name + ": circle " + name + " array O n");
    if (left <= 0) return;
    fillGap(t, a, b, name, name + "a", left - 1, keep);
    fillGap(t, b, c, name, name + "b", left - 1, keep);
    fillGap(t, c, a, name, name + "c", left - 1, keep);
}

// The fill's circles big enough to keep a clear eye inside their bar (radius at least 1.2 bar widths), worked out from the
// motif with every gap filled: a circle smaller than that would only thicken the bars into a blot.
std::set<std::string> fillKept(const MotifSpec& s)
{
    std::set<std::string> keep;
    auto g = fromText(textOf(s, nullptr), "Fill");
    if (!g) return keep;
    const Evaluation e = evaluate(*g);
    for (const Item& it : g->items) {
        if (it.name != "Core" && (it.op != "tangent" || it.name.empty() || it.name[0] != 'G')) continue;
        const ItemResult* r = e.item(it.name);
        if (r && r->status == Status::Ok && r->value.r >= 1.2 * s.bar) keep.insert(it.name);
    }
    return keep;
}

void foilSteps(Text& t, bool cusps)
{
    t.line("Top = polar O R 90  # the top of the field circle");
    t.line("Axis = line O Top");
    t.line("M1 = rotate Axis O -180/n  # the lines between the foils");
    t.line("M2 = rotate Axis O 180/n");
    t.line("D = polar O R 90+180/n");
    if (!cusps) {
        t.line("F = tangent Outer M1 M2 in:Outer near:Top  # the top foil: inside the circle, touching both lines");
        t.line("Fs = array F O n");
        t.line("foil: circle Fs.0 array O n");
    } else {
        t.line("Inner = offset Outer -w/2  # the ring bar's inner edge");
        t.line("E = tangent Inner M1 M2 in:Inner near:Top  # the top lobe's eye, touching its neighbours' eyes");
        t.line("L = offset E w/2  # the lobe's centre line");
        t.line("Ls = array L O n");
        t.line("Y = meet Ls.0 Ls.1 far:O  # where two lobes' centre lines cross, by the ring: the root of a cusp");
        t.line("Y' = mirror Y Axis");
        t.line("lobe: arc Ls.0 from Y' to Y ccw array O n  # over the top, however far the lobes overlap");
        t.line("c_eye: circle E array O n");
    }
    t.line("c_div: segment O D array O n");
}

// Card 77L (batch46 47C: "no cusps inside the fish bladders, a pair looks like a yin-yang"): each bladder's round head is
// the circle C whose one half is the spine; three lobes in it meet in sharp cusps, as in the cusped foils (the eyes
// touch), the first lobe touching the rim where the spine does, the third touching the spine.
void headSteps(Text& t)
{
    t.line("HAxis = line Cm P  # each head: three lobes in the circle the spine is half of");
    t.line("HM1 = rotate HAxis Cm -60");
    t.line("HM2 = rotate HAxis Cm 60");
    t.line("HInner = offset C -w/2  # the spine bar's inner edge");
    t.line("HE = tangent HInner HM1 HM2 in:HInner near:P  # the first lobe's eye, touching its neighbours' eyes");
    t.line("HL = offset HE w/2  # the lobe's centre line");
    t.line("HLs = array HL Cm 3");
    t.line("HY = meet HLs.0 HLs.1 far:Cm  # the root of a cusp");
    t.line("HYs = array HY Cm 3");
    t.line("lobe1: arc HLs.0 from HYs.2 to HYs.0 ccw array O n");
    t.line("lobe2: arc HLs.1 from HYs.0 to HYs.1 ccw array O n");
    t.line("lobe3: arc HLs.2 from HYs.1 to HYs.2 ccw array O n");
}

// Whether the mouchettes' heads take cusps: neighbouring heads (the circles C) at least a bar apart and the lobes' eyes
// clear (radius at least 1.5 bar widths). Else the bladders stay plain.
bool headsTakeCusps(const MotifSpec& s)
{
    if (s.motif != "mouchettes" || !s.cusps || s.count < 2 || s.hub < 0) return false;
    MotifSpec plain = s;
    plain.motif = "none";
    auto g = fromText(textOf(plain, nullptr), "Field");
    if (!g) return false;
    const Evaluation e = evaluate(*g);
    const ItemResult* R = e.item("R");
    if (!R || R->status != Status::Ok) return false;
    // Two bladders without a hub: the heads touch in the middle, where the spine runs through; else a bar's width apart.
    const double apart = ((1 + s.hub) * std::sin(ON_PI / s.count) - (1 - s.hub)) * R->value.number;
    if (!(s.count == 2 && s.hub == 0) && apart < s.bar) return false;
    const double eye = (0.5 * (1 - s.hub) * R->value.number - 0.5 * s.bar) * std::sin(ON_PI / 3) / (1 + std::sin(ON_PI / 3));
    return eye >= 1.5 * s.bar;
}

}  // namespace

const std::vector<std::string>& frameNames()
{
    static const std::vector<std::string> v = {"circle", "arch", "rectangle"};
    return v;
}
const std::vector<std::string>& motifNames()
{
    static const std::vector<std::string> v = {"foils", "petals", "mouchettes", "star", "polygon", "fill", "none"};
    return v;
}
const std::vector<std::string>& archNames()
{
    static const std::vector<std::string> v = {"equilateral", "lancet", "drop"};
    return v;
}
double archRatio(const std::string& arch) { return arch == "lancet" ? 1.5 : arch == "drop" ? 0.75 : 1.0; }

std::vector<std::string> checkSpec(const MotifSpec& s)
{
    std::vector<std::string> p;
    if (indexOf(frameNames(), s.frame) < 0) p.push_back("frame '" + s.frame + "' (circle, arch or rectangle)");
    if (indexOf(motifNames(), s.motif) < 0) p.push_back("motif '" + s.motif + "' (foils, petals, mouchettes, star, polygon, fill or none)");
    if (indexOf(archNames(), s.arch) < 0) p.push_back("arch '" + s.arch + "' (equilateral, lancet or drop)");
    const int lo = s.motif == "mouchettes" ? 2 : 3;
    if (s.count < lo || s.count > 24) p.push_back("count " + std::to_string(s.count) + " (" + std::to_string(lo) + " to 24)");
    if (!(s.size > 0)) p.push_back("size must be above 0");
    if (s.height < 0) p.push_back("height must not be below 0");
    if (s.jambs < 0) p.push_back("jambs must not be below 0");
    if (s.lights != 0 && s.lights != 2) p.push_back("lights: 0 or 2");
    if (!(s.bar > 0) || s.bar > s.size / 4) p.push_back("bar width " + num(s.bar) + " (above 0, at most a quarter of the size)");
    if (s.layers < 1 || s.layers > 6) p.push_back("layers " + std::to_string(s.layers) + " (1 to 6)");
    if (s.depth < 0) p.push_back("depth must not be below 0");
    if (s.levels < 0 || s.levels > 4) p.push_back("levels " + std::to_string(s.levels) + " (0 to 4)");
    if (s.hub < 0 || s.hub > 0.8) p.push_back("hub " + num(s.hub) + " (0 to 0.8)");
    return p;
}

std::string structureKey(const MotifSpec& s)
{
    if (s.motif == "fill" && checkSpec(s).empty()) {  // which gap circles there are depends on the sizes
        std::string k = s.frame + "/fill/levels" + std::to_string(s.levels) + (s.frame == "arch" ? "/lights" + std::to_string(s.lights) + (s.jambs > 0 ? "/jambs" : "/base") : "") + "/kept";
        for (const std::string& n : fillKept(s)) k += " " + n;
        return k;
    }
    std::string k = s.frame + "/" + s.motif;
    if (s.frame == "arch") k += "/lights" + std::to_string(s.lights) + (s.jambs > 0 ? "/jambs" : "/base");
    if (s.motif == "foils" || s.motif == "fill") k += s.cusps && s.motif == "foils" ? "/cusped" : "/round";
    if (s.motif == "fill") k += "/levels" + std::to_string(s.levels);
    if (s.motif == "star" || s.motif == "polygon") k += "/step" + std::to_string(starStep(s));
    if (s.motif == "mouchettes" || s.motif == "petals") k += s.hub > 0 ? "/hub" : "/nohub";
    if (s.motif == "mouchettes" && s.cusps && checkSpec(s).empty() && headsTakeCusps(s)) k += "/cusped";
    return k;
}

std::vector<std::pair<std::string, double>> specRoots(const MotifSpec& s)
{
    return {{"frame", double(std::max(0, indexOf(frameNames(), s.frame)))},
            {"motif", double(std::max(0, indexOf(motifNames(), s.motif)))},
            {"n", double(s.count)},
            {"S", s.size},
            {"H", s.height > 0 ? s.height : s.size},
            {"J", s.jambs},
            {"arch", double(std::max(0, indexOf(archNames(), s.arch)))},
            {"k", archRatio(s.arch)},
            {"lights", double(s.lights)},
            {"w", s.bar},
            {"layers", double(s.layers)},
            {"cusps", s.cusps ? 1.0 : 0.0},
            {"depth", s.depth},
            {"levels", double(s.levels)},
            {"q", s.hub}};
}

std::vector<std::pair<std::string, double>> specValues(const MotifSpec& s)
{
    return {{"frame", double(std::max(0, indexOf(frameNames(), s.frame)))},
            {"motif", double(std::max(0, indexOf(motifNames(), s.motif)))},
            {"count", double(s.count)},
            {"size", s.size},
            {"height", s.height},
            {"jambs", s.jambs},
            {"arch", double(std::max(0, indexOf(archNames(), s.arch)))},
            {"lights", double(s.lights)},
            {"bar", s.bar},
            {"layers", double(s.layers)},
            {"cusps", s.cusps ? 1.0 : 0.0},
            {"depth", s.depth},
            {"levels", double(s.levels)},
            {"hub", s.hub}};
}

bool setSpecValue(MotifSpec& s, const std::string& key, double v)
{
    const int i = int(std::lround(v));
    auto pick = [&](const std::vector<std::string>& names, std::string& out) {
        if (i < 0 || i >= int(names.size())) return false;
        out = names[size_t(i)];
        return true;
    };
    if (key == "frame") return pick(frameNames(), s.frame);
    if (key == "motif") return pick(motifNames(), s.motif);
    if (key == "arch") return pick(archNames(), s.arch);
    if (key == "count" || key == "n") return s.count = i, true;
    if (key == "size" || key == "S") return s.size = v, true;
    if (key == "height" || key == "H") return s.height = v, true;
    if (key == "jambs" || key == "J") return s.jambs = v, true;
    if (key == "lights") return s.lights = i, true;
    if (key == "bar" || key == "w") return s.bar = v, true;
    if (key == "layers") return s.layers = i, true;
    if (key == "cusps") return s.cusps = i != 0, true;
    if (key == "depth") return s.depth = v, true;
    if (key == "levels") return s.levels = i, true;
    if (key == "hub" || key == "q") return s.hub = v, true;
    return false;
}

std::string motifText(const MotifSpec& s)
{
    if (s.motif == "fill") {
        const auto keep = fillKept(s);
        return textOf(s, &keep);
    }
    return textOf(s, nullptr);
}

std::string textOf(const MotifSpec& s, const std::set<std::string>* keep)
{
    Text t;
    const auto roots = specRoots(s);
    const char* notes[] = {"0 circle, 1 pointed arch, 2 rectangle",
                           "0 foils, 1 petals, 2 mouchettes, 3 star, 4 polygon, 5 fill, 6 none",
                           "symmetry count",
                           "circle: radius, arch: span, rectangle: width",
                           "rectangle: height",
                           "arch: the jambs' height",
                           "0 equilateral, 1 lancet, 2 drop",
                           "arch: the arcs' radius over the span",
                           "arch: 2 lights and an oculus, or 0",
                           "bar width",
                           "moulding layers",
                           "foils: 1 one cusped opening, 0 round foils (mouchettes: 1 cusped heads)",
                           "extrusion depth (0: flat)",
                           "fill: how often the gaps are filled",
                           "mouchettes: the hub's radius over R"};
    for (size_t i = 0; i < roots.size(); ++i) t.line(roots[i].first + " = number " + num(roots[i].second) + "  # " + notes[i]);

    // ---- the frame, and the field circle (O, R, Outer) the motif sits in
    const bool motif = s.motif != "none";
    if (s.frame == "circle") {
        t.line("O = point 0 0");
        t.line("R = expr S");
        t.line("Outer = circle O R  # the frame");
        t.line("ring: circle Outer");
    } else if (s.frame == "rectangle") {
        t.line("O = point 0 0");
        t.line("P1 = xy -S/2 -H/2");
        t.line("P2 = xy S/2 -H/2");
        t.line("P3 = xy S/2 H/2");
        t.line("P4 = xy -S/2 H/2");
        t.line("sill: segment P1 P2");
        t.line("jambE: segment P2 P3");
        t.line("head: segment P3 P4");
        t.line("jambW: segment P4 P1");
        t.line("R = expr min(S,H)/2");
        t.line("Outer = circle O R  # the circle the frame holds");
        if (motif) t.line("ring: circle Outer");
    } else {  // a pointed arch over its springing line
        t.line("A = xy -S/2 0  # the west springing");
        t.line("B = xy S/2 0  # the east springing");
        t.line("Cw = xy -S/2+k*S 0  # the west arc's centre (at B when equilateral)");
        t.line("Ce = xy S/2-k*S 0");
        t.line("CW = circle Cw k*S");
        t.line("CE = circle Ce k*S");
        t.line("Apex = meet CW CE up");
        t.line("west: arc CW from A to Apex short");
        t.line("east: arc CE from Apex to B short");
        if (s.jambs > 0) {
            t.line("A2 = xy -S/2 -J");
            t.line("B2 = xy S/2 -J");
            t.line("jambW: segment A2 A");
            t.line("jambE: segment B B2");
            t.line("sill: segment A2 B2");
        } else
            t.line("base: segment A B");
        if (s.lights == 2) {
            t.line("Mid = mid A B");
            t.line("Lw = xy -S/2+k*S/2 0  # the west light: the same arch at half the span");
            t.line("Le = xy -k*S/2 0");
            t.line("LW = circle Lw k*S/2");
            t.line("LE = circle Le k*S/2");
            t.line("LApex = meet LW LE up");
            t.line("Rw = xy k*S/2 0  # the east light");
            t.line("Re = xy S/2-k*S/2 0");
            t.line("RW = circle Rw k*S/2");
            t.line("RE = circle Re k*S/2");
            t.line("RApex = meet RW RE up");
            t.line("lightW1: arc LW from A to LApex short");
            t.line("lightW2: arc LE from LApex to Mid short");
            t.line("lightE1: arc RW from Mid to RApex short");
            t.line("lightE2: arc RE from RApex to B short");
            if (s.jambs > 0) {
                t.line("Foot = xy 0 -J");
                t.line("mullion: segment Mid Foot");
            }
            t.line("Outer = tangent CW LE RW in:CW out:LE out:RW up  # the oculus: in the head, on both lights");
        } else {
            t.line("Base = line A B");
            t.line("Outer = tangent CW CE Base in:CW in:CE left:Base large  # the circle in the head");
        }
        t.line("O = center Outer");
        t.line("R = expr radius(Outer)");
        if (motif || s.lights == 2) t.line("ring: circle Outer");
        t.line("c_west: circle CW");
        t.line("c_east: circle CE");
    }

    // ---- the motif in the field circle
    if (s.motif == "foils") foilSteps(t, s.cusps);
    else if (s.motif == "petals" || s.motif == "mouchettes") {
        const bool hub = s.hub > 0;
        t.line("P = polar O R 90  # where the first one meets the rim");
        if (hub) {
            t.line("h = expr q*R");
            t.line("Hub = circle O h");
            t.line("Q = polar O h 90  # where it meets the hub");
        } else
            t.line("Q = center Outer");
        t.line("Cm = mid Q P");
        t.line("C = circle Cm P  # a half circle from Q to the rim, turning");
        t.line("Cs = array C O n");
        t.line(std::string(s.motif == "petals" ? "petal" : "bladder") + ": arc Cs.0 from Q to P ccw array O n");
        if (hub) t.line("hub: circle Hub");
        t.line("c_spine: circle C array O n");
        if (headsTakeCusps(s)) headSteps(t);
    } else if (s.motif == "star" || s.motif == "polygon") {
        t.line("V = polar O R 90  # the first point");
        t.line("Vs = array V O n");
        t.line("edge: segment Vs.0 Vs." + std::to_string(starStep(s)) + " array O n");
        t.line("c_spoke: segment O Vs.0 array O n");
    } else if (s.motif == "fill") {
        foilSteps(t, false);
        t.line("rf = expr radius(F)");
        t.line("Core = circle O R-2*rf  # the circle the foils hold in the middle");
        const bool core = !keep || keep->count("Core");
        if (core) t.line("core: circle Core");
        if (s.levels > 0) {
            fillGap(t, "Outer", "Fs.0", "Fs.1", "Ga", s.levels - 1, keep);
            if (core) fillGap(t, "Fs.0", "Fs.1", "Core", "Gb", s.levels - 1, keep);
        }
    }
    return t.s;
}

std::optional<Graph> motifGraph(const MotifSpec& s, const std::string& name, std::string* why)
{
    const auto problems = checkSpec(s);
    if (!problems.empty()) {
        if (why) *why = problems.front();
        return std::nullopt;
    }
    return fromText(motifText(s), name, why);
}

std::optional<MotifSpec> specOf(const Graph& g)
{
    auto root = [&](const std::string& n) -> std::optional<double> {
        const Item* it = g.item(n);
        if (!it || it->op != "number" || it->args.empty()) return std::nullopt;
        try {
            return std::stod(it->args[0]);
        } catch (...) {
            return std::nullopt;
        }
    };
    if (!root("motif") || !root("frame")) return std::nullopt;
    MotifSpec s;
    const std::pair<const char*, const char*> keys[] = {{"frame", "frame"}, {"motif", "motif"}, {"n", "count"},   {"S", "size"},
                                                        {"H", "height"},    {"J", "jambs"},     {"arch", "arch"}, {"lights", "lights"},
                                                        {"w", "bar"},       {"layers", "layers"}, {"cusps", "cusps"}, {"depth", "depth"},
                                                        {"levels", "levels"}, {"q", "hub"}};
    for (const auto& [r, k] : keys)
        if (auto v = root(r)) setSpecValue(s, k, *v);
    if (s.frame == "rectangle" && std::fabs(s.height - s.size) < 1e-12) s.height = 0;
    return s;
}

bool isConstruction(const std::string& productName) { return productName.rfind("c_", 0) == 0; }

// ---------------------------------------------------------------- examples

std::vector<std::string> motifExampleNames()
{
    return {"circles6", "rosette", "window", "mouchettes2", "whirl3", "star5", "fill", "panel"};
}

std::optional<MotifSpec> motifExample(const std::string& raw)
{
    const std::string name = lower(raw);
    MotifSpec s;
    if (name == "circles6") {  // six circles of R/3 in a ring
        s.motif = "foils", s.count = 6, s.bar = 4;
    } else if (name == "rosette") {  // rotating petals
        s.motif = "petals", s.count = 12, s.bar = 3, s.hub = 0.18;
    } else if (name == "window") {  // a pointed arch of two lancets with a cusped quatrefoil over them
        s.frame = "arch", s.motif = "foils", s.count = 4, s.cusps = true, s.size = 100, s.jambs = 90, s.bar = 4;
    } else if (name == "mouchettes2") {  // two counter-rotating fish bladders
        s.motif = "mouchettes", s.count = 2, s.hub = 0, s.cusps = true, s.bar = 5;
    } else if (name == "whirl3") {  // three rotating fish bladders round a hub
        s.motif = "mouchettes", s.count = 3, s.hub = 0.3, s.cusps = true, s.bar = 4;
    } else if (name == "star5") {
        s.motif = "star", s.count = 5, s.bar = 4;
    } else if (name == "fill") {  // three foils, the gaps filled twice
        s.motif = "fill", s.count = 3, s.levels = 2, s.bar = 2.5;
    } else if (name == "panel") {  // a square panel with a cusped quatrefoil
        s.frame = "rectangle", s.motif = "foils", s.count = 4, s.cusps = true, s.bar = 5;
    } else
        return std::nullopt;
    return s;
}

std::string motifExampleNote(const std::string& raw)
{
    const std::string name = lower(raw);
    if (name == "circles6") return "six circles of radius R/3 in a ring, touching the ring and each other";
    if (name == "rosette") return "twelve half circles from the centre to the rim, all turning one way: a rotating petal rosette";
    if (name == "window") return "an equilateral pointed arch of two lancet lights, a cusped quatrefoil in the oculus over them";
    if (name == "mouchettes2") return "two counter-rotating fish bladders (mouchettes) in a circle";
    if (name == "whirl3") return "three fish bladders rotating round a hub";
    if (name == "star5") return "a pentagram in a circle";
    if (name == "fill") return "three foils, the gaps filled with touching circles, twice over";
    if (name == "panel") return "a square panel with a cusped quatrefoil";
    return {};
}

}  // namespace dn::tracery
