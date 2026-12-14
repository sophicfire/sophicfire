// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 48B (docs/commands/proportions.md): a proportion system's control lines as a 47A construction step graph
// (core/Tracery.h): roots for the frame, one compass-and-straightedge step per point and line, the lines as products.
// So they are exact, can be changed step by step (TraceryGraph use Proportion1) and dragged (47B), and later steps can
// snap onto them. Also the Gothic section set out ad quadratum, the analysis lines put into the model, and run_code's
// dn.proportions.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>
#include <sstream>

#include "core/Document.h"
#include "core/DynamicSymmetry.h"
#include "core/Proportion.h"
#include "core/TraceryDoc.h"
#include "core/arch/ArchStyle.h"

namespace dn::proportion {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string num(double v)
{
    if (std::fabs(v) < 5e-13) v = 0;
    char buf[48];
    std::snprintf(buf, sizeof buf, "%.10g", v);
    return buf;
}

// Writes a graph's text: items and products, one line each.
struct Text {
    std::ostringstream items, products;
    void item(const std::string& name, const std::string& rest, const std::string& note = {})
    {
        items << name << " = " << rest;
        if (!note.empty()) items << "  # " << note;
        items << "\n";
    }
    void prod(const std::string& line) { products << line << "\n"; }
    std::string str() const { return items.str() + products.str(); }
};

// The frame's corners in (u, v): u along the long side, v along the short one (portrait: u is up).
struct UV {
    bool portrait = false;
    std::string at(const std::string& u, const std::string& v) const { return portrait ? "xy " + v + " " + u : "xy " + u + " " + v; }
};

void frameSteps(Text& t, const Frame& f, const UV& uv)
{
    t.item("W", "number " + num(f.width), "the frame's width");
    t.item("H", "number " + num(f.height), "the frame's height");
    t.item("L", std::string("expr ") + (uv.portrait ? "H" : "W"), "the long side");
    t.item("S", std::string("expr ") + (uv.portrait ? "W" : "H"), "the short side");
    t.item("O", "point 0 0");
    t.item("B", uv.at("L", "0"));
    t.item("C", uv.at("L", "S"));
    t.item("D", uv.at("0", "S"));
    t.item("LOB", "line O B", "the long side");
    t.item("LDC", "line D C", "the side opposite");
    t.item("LOD", "line O D", "the short side");
    t.item("LBC", "line B C");
    t.prod("frame: segment O B");
    t.prod("frame2: segment B C");
    t.prod("frame3: segment C D");
    t.prod("frame4: segment D O");
}

// a line across the frame at a point on the long side (perpendicular to it): name, nameT
void across(Text& t, const std::string& p, const std::string& prodName)
{
    t.item(p + "v", "perp LOB " + p);
    t.item(p + "T", "meet " + p + "v LDC");
    t.prod(prodName + ": segment " + p + " " + p + "T");
}
void acrossShort(Text& t, const std::string& p, const std::string& prodName)
{
    t.item(p + "h", "perp LOD " + p);
    t.item(p + "T", "meet " + p + "h LBC");
    t.prod(prodName + ": segment " + p + " " + p + "T");
}

}  // namespace

std::optional<tracery::Graph> controlGraph(const System& s, const Frame& f, const std::string& name, std::string* why)
{
    if (!(f.width > 0) || !(f.height > 0)) {
        if (why) *why = "the frame needs a width and a height above 0";
        return std::nullopt;
    }
    Text t;
    UV uv;
    uv.portrait = f.height > f.width;
    const std::string g = s.generator;
    const int levels = f.levels > 0 ? f.levels : (s.levels > 0 ? s.levels : 2);
    if (g == "golden") {
        frameSteps(t, f, uv);
        t.item("E", uv.at("L", "L/2"), "half the long side raised square at its end");
        t.item("LOE", "line O E");
        t.item("K", "circle E B");
        t.item("F", "meet K LOE near:O", "take the half off the hypotenuse");
        t.item("A2", "circle O F");
        t.item("G", "meet A2 LOB near:B", "swing the rest down: the golden cut, L/phi from O");
        t.item("Axis", "mediator O B");
        t.prod("c_be: segment B E");
        t.prod("c_oe: segment O E");
        t.prod("c_k: arc K from B to F short");
        t.prod("c_a2: arc A2 from F to G short");
        across(t, "G", "c_cut");
        t.item("G2", "mirror G Axis", "the same cut from the other end");
        across(t, "G2", "c_cut2");
        for (int k = 2; k <= levels; ++k) {
            const std::string p = "G" + std::to_string(k + 1), prev = k == 2 ? "G" : "G" + std::to_string(k);
            t.item(p, "divide O " + prev + " (sqrt(5)-1)/2", "the larger part cut again");
            across(t, p, "c_cut" + std::to_string(k + 1));
        }
        t.prod("c_d1: segment O C");
        t.prod("c_d2: segment B D");
    } else if (g == "root") {
        frameSteps(t, f, uv);
        const int upto = std::max(2, std::min(3, s.upto > 0 ? s.upto : 2));
        t.item("Q1", uv.at("S", "0"), "the square on the short side");
        t.item("Q2", uv.at("S", "S"));
        t.prod("c_sq: segment Q1 Q2");
        t.prod("c_dg: segment O Q2");
        t.item("K2", "circle O Q2", "swing the square's diagonal down");
        t.item("R2", "meet K2 LOB near:B", "S·√2 from O");
        t.prod("c_a2: arc K2 from R2 to Q2 short");
        across(t, "R2", "c_r2");
        if (upto >= 3) {
            t.prod("c_dg3: segment O R2T");
            t.item("K3", "circle O R2T", "swing the root-2 rectangle's diagonal down");
            t.item("R3", "meet K3 LOB near:B", "S·√3 from O");
            t.prod("c_a3: arc K3 from R3 to R2T short");
            across(t, "R3", "c_r3");
        }
        t.prod("c_d1: segment O C");
    } else if (g == "ratio") {
        frameSteps(t, f, uv);
        // the ratio asked for, else the one of the system nearest the frame's
        int a = 1, b = 1;
        auto parse = [&](const std::string& r) {
            const auto c = r.find(':');
            if (c == std::string::npos) return false;
            try {
                a = std::stoi(r.substr(0, c)), b = std::stoi(r.substr(c + 1));
            } catch (...) {
                return false;
            }
            if (a > b) std::swap(a, b);
            return a >= 1 && b >= 1 && b <= 12;
        };
        bool got = !f.ratio.empty() && parse(f.ratio);
        if (!got) {
            const double r = std::max(f.width, f.height) / std::min(f.width, f.height);
            const Ratio* best = nullptr;
            for (const Ratio& q : s.ratios)
                if (!best || std::fabs(std::log(r / q.value)) < std::fabs(std::log(r / best->value))) best = &q;
            if (best) parse(best->name);
        }
        for (int k = 1; k < b; ++k) {
            const std::string p = "U" + std::to_string(k);
            t.item(p, "divide O B " + std::to_string(k) + "/" + std::to_string(b), std::to_string(b) + " parts of the long side");
            across(t, p, "c_u" + std::to_string(k));
        }
        for (int k = 1; k < a; ++k) {
            const std::string p = "V" + std::to_string(k);
            t.item(p, "divide O D " + std::to_string(k) + "/" + std::to_string(a), std::to_string(a) + " parts of the short side");
            acrossShort(t, p, "c_v" + std::to_string(k));
        }
        t.prod("c_d1: segment O C");
        t.prod("c_d2: segment B D");
    } else if (g == "ad_quadratum") {
        // the governing square on the width, nested squares through the midpoints
        t.item("W", "number " + num(f.width), "the governing width");
        t.item("O", "point 0 0");
        t.item("A0", "xy W 0");
        t.item("A1", "xy W W");
        t.item("A2", "xy 0 W");
        std::vector<std::string> prev = {"O", "A0", "A1", "A2"};
        for (int i = 0; i < 4; ++i) t.prod("c_q0_" + std::to_string(i) + ": segment " + prev[size_t(i)] + " " + prev[size_t((i + 1) % 4)]);
        t.prod("c_g1: segment O A1");
        t.prod("c_g2: segment A0 A2");
        for (int k = 1; k <= std::min(levels, 8); ++k) {
            std::vector<std::string> cur;
            for (int i = 0; i < 4; ++i) {
                const std::string p = "Q" + std::to_string(k) + "_" + std::to_string(i);
                t.item(p, "mid " + prev[size_t(i)] + " " + prev[size_t((i + 1) % 4)], i == 0 ? "square " + std::to_string(k) + ": the midpoints of the one round it" : "");
                cur.push_back(p);
            }
            for (int i = 0; i < 4; ++i) t.prod("c_q" + std::to_string(k) + "_" + std::to_string(i) + ": segment " + cur[size_t(i)] + " " + cur[size_t((i + 1) % 4)]);
            prev = cur;
        }
    } else if (g == "ad_triangulum") {
        t.item("W", "number " + num(f.width), "the governing width");
        t.item("O", "point 0 0");
        t.item("B", "xy W 0");
        t.item("KO", "circle O B");
        t.item("KB", "circle B O");
        t.item("T", "meet KO KB up", "the equilateral triangle's apex");
        t.prod("c_t0_0: segment O B");
        t.prod("c_t0_1: segment B T");
        t.prod("c_t0_2: segment T O");
        t.prod("c_ko: arc KO from B to T short");
        t.prod("c_kb: arc KB from T to O short");
        std::vector<std::string> prev = {"O", "B", "T"};
        for (int k = 1; k <= std::min(levels, 8); ++k) {
            std::vector<std::string> cur;
            for (int i = 0; i < 3; ++i) {
                const std::string p = "T" + std::to_string(k) + "_" + std::to_string(i);
                t.item(p, "mid " + prev[size_t(i)] + " " + prev[size_t((i + 1) % 3)]);
                cur.push_back(p);
            }
            for (int i = 0; i < 3; ++i) t.prod("c_t" + std::to_string(k) + "_" + std::to_string(i) + ": segment " + cur[size_t(i)] + " " + cur[size_t((i + 1) % 3)]);
            prev = cur;
        }
    } else if (g == "regulating") {
        frameSteps(t, f, uv);
        t.item("LOC", "line O C", "the diagonal");
        t.item("Lp", "perp LOC B", "the perpendicular to it from the next corner");
        t.item("X", "meet Lp LDC");
        t.item("Fp", "meet Lp LOC", "its foot");
        t.prod("c_d1: segment O C");
        t.prod("c_p1: segment B X");
        across(t, "X", "c_v1");
        t.item("LBD", "line B D", "the other diagonal");
        t.item("Lq", "perp LBD O");
        t.item("Y", "meet Lq LDC");
        t.prod("c_d2: segment B D");
        t.prod("c_p2: segment O Y");
        across(t, "Y", "c_v2");
    } else if (g == "series") {
        t.item("W", "number " + num(f.width), "the frame's width");
        t.item("H", "number " + num(f.height), "the frame's height");
        const double upm = 1.0 / std::max(f.metersPerUnit, 1e-12);
        t.item("m", "number " + num(upm), "model units in a metre");
        t.item("O", "point 0 0");
        t.item("B", "xy W 0");
        t.item("C", "xy W H");
        t.item("D", "xy 0 H");
        t.prod("frame: segment O B");
        t.prod("frame2: segment B C");
        t.prod("frame3: segment C D");
        t.prod("frame4: segment D O");
        int n = 0;
        for (const SeriesTerm& term : seriesTerms(s)) {
            const double v = term.metres * upm;
            const std::string expr = num(term.blue ? s.seriesBlue : s.seriesRed) + (term.k < 0 ? "/" : "*") + "pow(" + num(s.seriesFactor) + "," +
                                     std::to_string(std::abs(term.k)) + ")*m";
            const std::string tag = std::string(term.blue ? "b" : "r") + (term.k < 0 ? "n" + std::to_string(-term.k) : std::to_string(term.k));
            if (v > 0.04 * f.width && v <= f.width * 1.0000001) {
                t.item("X" + tag, "xy " + expr + " 0", n++ == 0 ? "the series along the width, red from the figure's height, blue from twice its navel height" : "");
                t.item("X" + tag + "T", "xy " + expr + " H");
                t.prod("c_x" + tag + ": segment X" + tag + " X" + tag + "T");
            }
            if (v > 0.04 * f.height && v <= f.height * 1.0000001) {
                t.item("Y" + tag, "xy 0 " + expr);
                t.item("Y" + tag + "T", "xy W " + expr);
                t.prod("c_y" + tag + ": segment Y" + tag + " Y" + tag + "T");
            }
        }
    } else if (g == "module") {
        t.item("W", "number " + num(f.width), "the frame's width");
        t.item("H", "number " + num(f.height), "the frame's height");
        double step = 0;
        std::string what;
        if (!s.grades.empty()) {
            const int grade = f.grade > 0 ? f.grade : 3;
            const double fen = fenMetres(s, grade, 0) / std::max(f.metersPerUnit, 1e-12);
            if (!(fen > 0)) {
                if (why) *why = "no such grade of cai (1 to 8)";
                return std::nullopt;
            }
            t.item("fen", "number " + num(fen), "one fen of grade " + std::to_string(grade) + " in model units");
            // lines every k cai, k so that there are at most 24 a side
            int k = 1;
            while (std::max(f.width, f.height) / (k * 15 * fen) > 24) ++k;
            t.item("st", "expr " + std::to_string(15 * k) + "*fen", std::to_string(k) + " cai (" + std::to_string(15 * k) + " fen) a step");
            step = 15 * k * fen;
            what = "cai";
            t.item("Cw", "xy 10*fen 0", "a cai's section: 10 fen wide, 15 high");
            t.item("Ch", "xy 10*fen 15*fen");
            t.item("Cz", "xy 0 15*fen");
        } else {
            step = s.moduleStepM / std::max(f.metersPerUnit, 1e-12);
            t.item("st", "number " + num(step), "one step in model units");
            what = "step";
        }
        t.item("O", "point 0 0");
        t.item("B", "xy W 0");
        t.item("C", "xy W H");
        t.item("D", "xy 0 H");
        t.prod("frame: segment O B");
        t.prod("frame2: segment B C");
        t.prod("frame3: segment C D");
        t.prod("frame4: segment D O");
        if (!s.grades.empty()) {
            t.prod("c_cai1: segment O Cw");
            t.prod("c_cai2: segment Cw Ch");
            t.prod("c_cai3: segment Ch Cz");
        }
        for (int i = 1; step > 0 && i * step < f.width * 0.999999 && i < 200; ++i) {
            const std::string p = "X" + std::to_string(i);
            t.item(p, "xy " + std::to_string(i) + "*st 0");
            t.item(p + "T", "xy " + std::to_string(i) + "*st H");
            t.prod("c_x" + std::to_string(i) + ": segment " + p + " " + p + "T");
        }
        for (int i = 1; step > 0 && i * step < f.height * 0.999999 && i < 200; ++i) {
            const std::string p = "Y" + std::to_string(i);
            t.item(p, "xy 0 " + std::to_string(i) + "*st");
            t.item(p + "T", "xy W " + std::to_string(i) + "*st");
            t.prod("c_y" + std::to_string(i) + ": segment " + p + " " + p + "T");
        }
    } else if (g == "dynamic") {
        // card 48D: an armature on a root rectangle (core/DynamicSymmetry.h)
        dynamic::Spec sp;
        if (lower(f.root) == "frame") sp.width = f.width, sp.height = f.height;
        else sp.root = f.root.empty() ? "phi" : f.root, sp.width = f.width, sp.portrait = f.portrait;
        if (!f.armature.empty()) sp.armature = f.armature;
        if (f.increment > 0) sp.increment = f.increment;
        if (f.mad > 0) sp.mad = f.mad;
        if (f.n > 0) sp.n = f.n;
        if (!f.eye.empty()) sp.eye = f.eye;
        if (!f.show.empty()) sp.show = f.show;
        sp.pick = f.pick, sp.crop = f.crop;
        auto set = dynamic::build(sp, name, why);
        if (!set) return std::nullopt;
        return set->graph;
    } else {
        if (why) *why = s.name + " has no control lines to draw";
        return std::nullopt;
    }
    std::string w;
    auto graph = tracery::fromText(t.str(), name, &w);
    if (!graph) {
        if (why) *why = "the steps did not read: " + w;
        return std::nullopt;
    }
    return graph;
}

tracery::Graph gothicSectionGraph(double S, const std::string& name)
{
    Text t;
    t.item("S", "number " + num(S), "the governing width: the nave and both aisles, inside");
    t.item("p", "expr S/36", "pier thickness");
    t.item("tw", "expr S/22", "outer wall thickness");
    t.item("O", "point 0 0");
    t.item("B", "xy S 0");
    t.item("C", "xy S S");
    t.item("D", "xy 0 S");
    t.item("LOB", "line O B", "the floor");
    t.item("LOD", "line O D", "the aisle wall's inner face");
    t.item("Axis", "mediator O B", "the middle of the nave");
    // ad quadratum: the governing square, the turned square through its midpoints, the square through those
    t.item("M1", "mid O B", "square 2, turned: the midpoints of the governing square");
    t.item("M2", "mid B C");
    t.item("M3", "mid C D", "label: apex S");
    t.item("M4", "mid D O");
    t.item("N1", "mid M1 M2", "square 3: the midpoints of the turned square");
    t.item("N2", "mid M2 M3");
    t.item("N3", "mid M3 M4");
    t.item("N4", "mid M4 M1");
    t.item("P1", "mid N1 N2", "square 4, turned again");
    t.item("P2", "mid N2 N3");
    t.item("P3", "mid N3 N4");
    t.item("P4", "mid N4 N1");
    for (const char* l : {"c_s1: segment O B", "c_s2: segment B C", "c_s3: segment C D", "c_s4: segment D O", "c_g1: segment O C", "c_g2: segment B D",
                          "c_m1: segment M1 M2", "c_m2: segment M2 M3", "c_m3: segment M3 M4", "c_m4: segment M4 M1", "c_n1: segment N1 N2",
                          "c_n2: segment N2 N3", "c_n3: segment N3 N4", "c_n4: segment N4 N1", "c_p1: segment P1 P2", "c_p2: segment P2 P3",
                          "c_p3: segment P3 P4", "c_p4: segment P4 P1"})
        t.prod(l);
    // the levels read off the squares
    t.item("LS1", "line N4 N1", "S/4: the aisle vault springs (square 3's foot)");
    t.item("LS2", "line M4 M2", "S/2: the aisle vault's apex and the nave vault's springing (square 2's side corners)");
    t.item("LS3", "line N3 N2", "3S/4: the aisle roof meets the nave wall (square 3's head)");
    t.item("Lv1", "xy -S/6 S/4", "label: S/4");
    t.item("Lv1e", "xy S+S/6 S/4");
    t.item("Lv2", "xy -S/6 S/2", "label: S/2");
    t.item("Lv2e", "xy S+S/6 S/2");
    t.item("Lv3", "xy -S/6 3*S/4", "label: 3S/4");
    t.item("Lv3e", "xy S+S/6 3*S/4");
    t.item("Lv4", "xy -S/6 S", "label: S");
    t.item("Lv4e", "xy S+S/6 S");
    t.prod("c_l1: segment Lv1 Lv1e");
    t.prod("c_l2: segment Lv2 Lv2e");
    t.prod("c_l3: segment Lv3 Lv3e");
    t.prod("c_l4: segment Lv4 Lv4e");
    // the piers on square 3's sides (S/4 and 3S/4: nave S/2 wide, aisles S/4), mirrored about the axis
    t.item("VL", "perp LOB N4", "the arcade's axis, square 3's side");
    t.item("VLa", "offset VL p/2", "the pier's aisle face");
    t.item("VLb", "offset VL -p/2", "the pier's nave face");
    t.item("WTp", "xy 0 S+S/12");
    t.item("LWT", "parallel LOB WTp", "the nave wall's head, over the vault's apex");
    t.item("Pa0", "meet VLa LOB");
    t.item("Pa1", "meet VLa LWT");
    t.item("Pb0", "meet VLb LOB");
    t.item("Pb1", "meet VLb LWT");
    t.prod("w_pa: segment Pa0 Pa1 mirror Axis");
    t.prod("w_pb: segment Pb0 Pb1 mirror Axis");
    t.prod("w_ph: segment Pa1 Pb1 mirror Axis");
    // the outer wall and its buttress
    t.item("LODo", "offset LOD tw", "the outer wall's outer face");
    t.item("AWp", "xy 0 S/2+S/16");
    t.item("LAW", "parallel LOB AWp", "the aisle wall's head");
    t.item("Oa", "meet LODo LOB");
    t.item("Ob", "meet LOD LAW");
    t.item("Oc", "meet LODo LAW");
    t.prod("w_o1: segment O Ob mirror Axis");
    t.prod("w_o2: segment Oa Oc mirror Axis");
    t.prod("w_o3: segment Ob Oc mirror Axis");
    t.item("Bu0", "xy -tw-S/10 0", "the buttress");
    t.item("Bu1", "xy -tw-S/10 S/2");
    t.item("Bu2", "xy -tw 7*S/10", "the buttress's head, where the flyer starts");
    t.prod("w_b1: segment Oa Bu0 mirror Axis");
    t.prod("w_b2: segment Bu0 Bu1 mirror Axis");
    t.prod("w_b3: segment Bu1 Bu2 mirror Axis");
    t.prod("w_b4: segment Bu2 Oc mirror Axis");
    // the aisle vault: a pointed arch from S/4 to S/2 over the aisle; each arc's centre where the mediator of its
    // springing and the apex meets the springing line
    t.item("AL1", "meet LOD LS1", "the aisle vault springs from the wall");
    t.item("AL2", "meet VLa LS1", "... and from the pier");
    t.item("QA", "mid AL1 AL2");
    t.item("VA", "perp LS1 QA");
    t.item("AA", "meet VA LS2", "the aisle vault's apex, on S/2");
    t.item("MAl", "mediator AL1 AA");
    t.item("CAl", "meet MAl LS1");
    t.item("KAl", "circle CAl AL1");
    t.item("MAr", "mediator AL2 AA");
    t.item("CAr", "meet MAr LS1");
    t.item("KAr", "circle CAr AL2");
    t.prod("v_al: arc KAl from AL1 to AA short mirror Axis offsets S/70");
    t.prod("v_ar: arc KAr from AA to AL2 short mirror Axis offsets S/70");
    // the nave vault: from S/2 at the piers' nave faces to the apex at S (the governing square's head)
    t.item("SL", "meet VLb LS2", "the nave vault springs, S/2");
    t.item("MN", "mediator SL M3");
    t.item("CN", "meet MN LS2");
    t.item("KN", "circle CN SL");
    t.prod("v_n: arc KN from SL to M3 short mirror Axis offsets S/60");
    // the aisle roof (lean-to from the aisle wall's head to the nave wall at 3S/4) and the nave roof (equilateral over
    // the nave walls' outer faces, from their heads)
    t.item("RA", "meet VLa LS3", "the aisle roof meets the nave wall");
    t.prod("w_ra: segment Oc RA mirror Axis");
    t.item("Pa1m", "mirror Pa1 Axis");
    t.item("KR1", "circle Pa1 Pa1m");
    t.item("KR2", "circle Pa1m Pa1");
    t.item("Ridge", "meet KR1 KR2 up", "the nave roof's ridge: an equilateral triangle on the walls' heads");
    t.prod("w_rn: segment Pa1 Ridge mirror Axis");
    // the flying buttress: an arch from the buttress's head over the aisle roof to the nave wall at 4S/5
    t.item("Fbp", "xy 0 4*S/5");
    t.item("LFb", "parallel LOB Fbp");
    t.item("Fb", "meet VLa LFb", "the flyer lands on the nave wall");
    t.item("Fm", "xy (x(Bu2)+x(Fb))/2 (y(Bu2)+y(Fb))/2+S/40", "the flyer's rise over its chord");
    t.item("KF", "circle3 Bu2 Fm Fb");
    t.prod("w_fly: arc KF from Bu2 to Fb short mirror Axis");
    t.item("Ground0", "xy -S/4 0");
    t.item("Ground1", "xy S+S/4 0");
    t.prod("w_g: segment Ground0 Ground1");
    std::string why;
    auto g = tracery::fromText(t.str(), name, &why);
    if (!g) {
        tracery::Graph empty;
        empty.name = name;
        empty.items.push_back({"error", "number", {"0"}, {}, why, });
        return empty;
    }
    return *g;
}

std::string nextGraphName(const Document& doc, const std::string& base)
{
    const auto names = tracery::graphNames(doc);
    for (int i = 1;; ++i) {
        const std::string n = base + std::to_string(i);
        if (std::find(names.begin(), names.end(), n) == names.end()) return n;
    }
}

namespace {

int childLayer(Document& doc, const std::string& name, int parent, ON_Color c)
{
    const auto& L = doc.layers();
    for (size_t i = 0; i < L.size(); ++i)
        if (L[i].parent == parent && L[i].name == name) return int(i);
    Layer l;
    l.name = name;
    l.color = c;
    l.parent = parent;
    return doc.addLayer(l);
}
int proportionLayer(Document& doc, const std::string& sub)
{
    const int top = childLayer(doc, "Proportions", -1, ON_Color(170, 60, 44));
    if (top < 0 || sub.empty()) return top;
    return childLayer(doc, sub, top, ON_Color(232, 71, 43));
}

}  // namespace

std::vector<ObjectId> addControlGraph(Document& doc, tracery::Graph g, const std::string& layer, std::string* name)
{
    // the name numbered ("Proportion" -> "Proportion1"), or the next free number when it is taken
    const auto names = tracery::graphNames(doc);
    const bool numbered = !g.name.empty() && std::isdigit(static_cast<unsigned char>(g.name.back()));
    if (!numbered || std::find(names.begin(), names.end(), g.name) != names.end()) {
        std::string base = g.name.empty() ? std::string("Proportion") : g.name;
        while (!base.empty() && std::isdigit(static_cast<unsigned char>(base.back()))) base.pop_back();
        g.name = nextGraphName(doc, base.empty() ? "Proportion" : base);
    }
    const bool own = !doc.recording();
    if (own) doc.beginUndo("Proportions");
    const int li = proportionLayer(doc, layer);
    const tracery::ApplyResult r = tracery::applyGraph(doc, g, "Proportions", li);
    // the construction (c_...) keeps the layer's red; the frame and what is built are ink, as in the drawing
    for (const auto& [id, key] : tracery::productObjects(doc, r.graph.name))
        if (key.rfind("c_", 0) != 0) doc.setObjectColor(id, ON_Color(23, 25, 28));
    if (own) doc.endUndo();
    if (name) *name = r.graph.name;
    return r.objects;
}

std::vector<ObjectId> addAnalysisLines(Document& doc, const Analysis& a)
{
    const char* key = "DNURBS.Proportion";
    std::vector<ObjectId> old;
    for (const Object& o : doc.objects())
        for (const auto& [k, v] : o.userStrings)
            if (k == key && v.rfind("analysis", 0) == 0) old.push_back(o.id);
    for (ObjectId id : old) doc.remove(id);
    std::vector<ObjectId> made;
    if (!a.ok) return made;
    const int li = proportionLayer(doc, "Analysis");
    const ON_Plane& pl = a.layout.plane;
    double diag = 1;
    for (const Rect& r : a.layout.rects)
        if (r.kind == "outline") diag = std::hypot(r.w(), r.h());
    int n = 0;
    for (const Relation& r : a.relations) {
        if (++n > 14) break;
        auto tag = [&](ObjectId id) {
            if (!id) return;
            doc.setObjectUserStrings(id, {{key, "analysis|" + std::to_string(n) + "|" + r.kind}, {"DNURBS.Proportion.Text", r.text}});
            made.push_back(id);
        };
        for (const auto& [p, q] : r.lines) {
            ON_LineCurve lc(ON_Line(pl.PointAt(p.x, p.y), pl.PointAt(q.x, q.y)));
            if (lc.m_line.Length() > 0) tag(doc.add(lc, li));
        }
        for (const ON_2dPoint& p : r.marks) {
            ON_Circle c(ON_Plane(pl.PointAt(p.x, p.y), pl.xaxis, pl.yaxis), diag * 0.006);
            ON_ArcCurve ac(c);
            tag(doc.add(ac, li));
        }
    }
    return made;
}

// ---------------------------------------------------------------- run_code

bool scriptWrites(const std::string& op, const Json& args)
{
    return op == "generate" || op == "example" || (op == "analyze" && args.flag("draw", false));
}

namespace {

Json err(const std::string& why)
{
    Json o = Json::object();
    o.set("ok", Json::boolean(false));
    o.set("error", Json::string(why));
    return o;
}
Json ratiosJson(const System& s)
{
    Json a = Json::array();
    for (const Ratio& r : s.ratios) {
        Json x = Json::object();
        x.set("name", Json::string(r.name));
        x.set("value", Json::number(r.value));
        x.set("what", Json::string(r.what));
        a.push(x);
    }
    return a;
}
std::vector<std::string> namesOf(const Json* v)
{
    std::vector<std::string> out;
    if (!v) return out;
    if (v->isString()) {
        std::stringstream ss(v->s);
        for (std::string x; std::getline(ss, x, ',');) {
            while (!x.empty() && x.front() == ' ') x.erase(x.begin());
            while (!x.empty() && x.back() == ' ') x.pop_back();
            if (!x.empty()) out.push_back(x);
        }
    } else if (v->isArray()) {
        for (const Json& x : v->items)
            if (x.isString()) out.push_back(x.s);
    }
    return out;
}

}  // namespace

// The analysis options from a script's or the command's words (systems, style, tolerance in percent, trials, grade).
bool optionsFrom(const Json& args, Options& o, std::string& why, std::vector<std::string>* notes)
{
    for (const std::string& n : namesOf(args.get("systems"))) {
        if (n == "all" || n == "All" || n == "ALL") continue;
        auto r = resolveSystemName(n);
        if (!r) return why = "no proportion system \"" + n + "\"", false;
        o.systems.push_back(*r);
    }
    if (const std::string style = args.str("style"); !style.empty()) {
        Json s;
        if (!arch::style::resolve(style, s, why)) return false;
        std::vector<std::string> unknown;
        auto refs = systemsOfStyle(s, &unknown);
        if (o.systems.empty())
            for (const System& x : systems())
                if (x.family == "ratio" || x.family == "construction" || x.family == "method") o.systems.push_back({&x, {}});
        for (const SystemRef& r : refs)
            if (std::none_of(o.systems.begin(), o.systems.end(), [&](const SystemRef& q) { return q.system == r.system && q.ratio.empty(); })) o.systems.push_back(r);
        if (notes) {
            std::string names;
            for (const SystemRef& r : refs) names += (names.empty() ? "" : ", ") + (r.ratio.empty() ? r.system->id : r.ratio);
            notes->push_back("The style " + s.str("name", style) + " names " + (names.empty() ? std::string("no systems") : names) + " (proportion.ratios).");
        }
    }
    if (args.get("tolerance")) {
        const double t = args.num("tolerance", 1);
        if (!(t > 0) || t > 20) return why = "tolerance is a percentage above 0, at most 20", false;
        o.tolerance = t / 100;
    }
    if (args.get("trials")) o.trials = std::clamp(int(args.num("trials", 200)), 0, 2000);
    if (args.get("grade")) o.grade = std::clamp(int(args.num("grade", 0)), 0, 8);
    if (args.get("chi")) o.chiM = args.num("chi", 0);
    return true;
}

Json scriptCall(Document& doc, const std::string& op, const Json& args, const ON_Plane& cplane)
{
    if (op == "systems") {
        Json a = Json::array();
        for (const System& s : systems()) {
            Json x = Json::object();
            x.set("id", Json::string(s.id));
            x.set("name", Json::string(s.name));
            x.set("name_zh", Json::string(s.nameZh));
            x.set("family", Json::string(s.family));
            x.set("summary", Json::string(s.summary));
            Json al = Json::array();
            for (const std::string& n : s.aliases) al.push(Json::string(n));
            x.set("aliases", al);
            x.set("ratios", ratiosJson(s));
            a.push(x);
        }
        return a;
    }
    if (op == "system") {
        const System* s = findSystem(args.isString() ? args.s : args.str("name"));
        if (!s) return err("no proportion system \"" + (args.isString() ? args.s : args.str("name")) + "\"");
        Json o = s->json;
        if (s->family == "series") {
            Json t = Json::array();
            for (const SeriesTerm& x : seriesTerms(*s)) {
                Json e = Json::object();
                e.set("metres", Json::number(std::round(x.metres * 10000) / 10000));
                e.set("series", Json::string(x.blue ? "blue" : "red"));
                e.set("k", Json::number(x.k));
                t.push(e);
            }
            o.set("terms", t);
        }
        if (!s->grades.empty()) {
            Json t = Json::array();
            for (const CaiGrade& g : s->grades) {
                Json e = Json::object();
                e.set("grade", Json::number(g.grade));
                e.set("fen_m", Json::number(std::round(fenMetres(*s, g.grade) * 1e6) / 1e6));
                e.set("cai_m", Json::number(std::round(fenMetres(*s, g.grade) * 15 * 1e5) / 1e5));
                e.set("use", Json::string(g.use));
                t.push(e);
            }
            o.set("fen", t);
        }
        return o;
    }
    if (op == "analyze") {
        Layout l;
        std::string why;
        if (const Json* b = args.get("building")) {
            if (!styledFacade(b->str("style", "classical"), l, why, b->num("width", 48), b->num("depth", 12), b->num("height", 18))) return err(why);
        } else if (args.get("rects")) {
            if (!readLayoutJson(args, l, why)) return err(why);
            l.metersPerUnit = args.get("meters_per_unit") ? args.num("meters_per_unit") : ON::UnitScale(doc.units(), ON::LengthUnitSystem::Meters);
            l.source = args.str("source", "rectangles given");
        } else if (args.get("text")) {
            if (!readLayoutText(args.str("text"), l, why)) return err(why);
            l.metersPerUnit = ON::UnitScale(doc.units(), ON::LengthUnitSystem::Meters);
            l.source = args.str("source", "rectangles given");
        } else {
            std::vector<ObjectId> ids;
            if (const Json* o = args.get("objects"); o && o->isArray())
                for (const Json& x : o->items) ids.push_back(ObjectId(x.isObject() ? x.num("id") : x.n));
            if (ids.empty()) ids = doc.selected();
            if (ids.empty()) return err("give rects, text, objects (ids) or building {style}, or select objects first");
            const auto pl = viewPlane(args.str("view", "front"), cplane);
            if (!pl) return err("view: front, back, left, right, top or cplane");
            l = layoutFromObjects(doc, ids, *pl);
            l.source = std::to_string(l.rects.size()) + " objects seen from the " + args.str("view", "front");
        }
        Options o;
        std::vector<std::string> notes;
        if (!optionsFrom(args, o, why, &notes)) return err(why);
        Analysis a = analyze(l, o);
        for (const std::string& n : notes) a.notes.insert(a.notes.begin(), n);
        Json out = analysisJson(a);
        // card 48D: against the armatures too
        if (args.get("armature") || std::any_of(o.systems.begin(), o.systems.end(), [](const SystemRef& r) { return r.system && r.system->id == "dynamic"; })) {
            dynamic::AnalyzeOptions dopt;
            if (!dynamic::analyzeOptionsFrom(args, dopt, why)) return err(why);
            const dynamic::Analysis d = dynamic::analyze(l, dopt);
            out.set("dynamic", dynamic::analysisJson(d));
            if (args.flag("svg", false) && d.ok) out.set("dynamic_svg", Json::string(diagramSvg(dynamic::analysisSheet(d))));
        }
        out.set("text", Json::string(reportText(a, args.flag("zh", false))));
        if (args.flag("draw", false) && a.ok) {
            Json ids = Json::array();
            for (ObjectId id : addAnalysisLines(doc, a)) ids.push(Json::number(double(id)));
            out.set("objects", ids);
        }
        if (args.flag("svg", false) && a.ok) out.set("svg", Json::string(diagramSvg(analysisSheet(a, args.str("title"), args.str("caption")))));
        return out;
    }
    if (op == "armatures") {
        Json o = Json::object();
        Json rs = Json::array();
        for (const dynamic::Root& r : dynamic::roots()) {
            Json x = Json::object();
            x.set("id", Json::string(r.id)), x.set("name", Json::string(r.name)), x.set("value", Json::number(r.value)), x.set("what", Json::string(r.what));
            rs.push(x);
        }
        o.set("roots", rs);
        Json as = Json::array();
        for (const dynamic::ArmatureInfo& a : dynamic::armatures()) {
            Json x = Json::object();
            x.set("id", Json::string(a.id)), x.set("name", Json::string(a.name)), x.set("name_zh", Json::string(a.nameZh)), x.set("what", Json::string(a.what));
            Json ps = Json::array();
            for (const std::string& p : a.params) ps.push(Json::string(p));
            x.set("params", ps);
            as.push(x);
        }
        o.set("armatures", as);
        return o;
    }
    if (op == "dynamic" || (op == "generate" && lower(args.str("system")) == "dynamic")) {
        dynamic::Spec sp;
        std::string why;
        if (!dynamic::specFrom(args, sp, why)) return err(why);
        const bool into = op == "generate";
        auto set = dynamic::build(sp, into ? nextGraphName(doc, "Armature") : std::string("Armature"), &why);
        if (!set) return err(why);
        Json out = dynamic::setJson(*set, args.flag("all", false));
        out.set("ok", Json::boolean(true));
        if (args.flag("svg", false)) out.set("svg", Json::string(diagramSvg(dynamic::sheet(*set))));
        if (args.flag("steps", false) || into) out.set("text", Json::string(tracery::toText(set->graph)));
        if (into) {
            auto pl = viewPlane(args.str("view", "front"), cplane);
            if (!pl) return err("view: front, back, left, right, top or cplane");
            if (const Json* at = args.get("at"); at && at->isArray() && at->items.size() >= 2)
                pl->origin = ON_3dPoint(at->items[0].n, at->items[1].n, at->items.size() > 2 ? at->items[2].n : 0);
            pl->UpdateEquation();
            std::string name;
            const auto ids = dynamic::addSet(doc, *set, *pl, &name);
            out.set("graph", Json::string(name));
            out.set("system", Json::string("dynamic"));
            Json a = Json::array();
            for (ObjectId id : ids) a.push(Json::number(double(id)));
            out.set("objects", a);
        }
        return out;
    }
    if (op == "compose") {
        const dynamic::Composition c = dynamic::compose(args.str("root", "phi"), args.str("armature", "whirling"), args.str("at", "eye_UR"), args.num("width", 1600),
                                                        args.num("height", 1000), args.str("eye", "UR"));
        if (!c.ok) return err(c.why);
        Json o = Json::object();
        o.set("ok", Json::boolean(true));
        o.set("point", Json::string(c.point));
        o.set("u", Json::number(c.u)), o.set("v", Json::number(c.v));
        Json px = Json::array();
        px.push(Json::number(c.px)), px.push(Json::number(c.py));
        o.set("pixel", px);
        Json fr = Json::array();
        fr.push(Json::number(c.frameX)), fr.push(Json::number(c.frameY)), fr.push(Json::number(c.frameW)), fr.push(Json::number(c.frameH));
        o.set("frame", fr);
        return o;
    }
    if (op == "generate") {
        const System* s = findSystem(args.str("system", "golden"));
        std::string ratio;
        if (auto r = resolveSystemName(args.str("system", "golden")); r) s = r->system, ratio = r->ratio;
        if (!s) return err("no proportion system \"" + args.str("system") + "\"");
        Frame f;
        f.width = args.num("width", 0), f.height = args.num("height", args.num("width", 0));
        f.levels = int(args.num("levels", 0));
        f.grade = int(args.num("grade", 0));
        f.ratio = args.str("ratio", ratio);
        f.metersPerUnit = ON::UnitScale(doc.units(), ON::LengthUnitSystem::Meters);
        std::string why;
        auto g = controlGraph(*s, f, args.str("name", "Proportion"), &why);
        if (!g) return err(why);
        auto pl = viewPlane(args.str("view", "front"), cplane);
        if (!pl) return err("view: front, back, left, right, top or cplane");
        if (const Json* at = args.get("at"); at && at->isArray() && at->items.size() >= 2)
            pl->origin = ON_3dPoint(at->items[0].n, at->items[1].n, at->items.size() > 2 ? at->items[2].n : 0);
        pl->UpdateEquation();
        g->plane = *pl;
        Json out = Json::object();
        if (args.flag("svg", false)) {
            const tracery::Evaluation e = tracery::evaluate(*g);
            out.set("svg", Json::string(diagramSvg(graphSheet(*g, e, "CONTROL LINES  控制线", s->name + ": " + s->summary))));
        }
        std::string name;
        const auto ids = addControlGraph(doc, *g, s->nameZh.empty() ? s->id : s->id, &name);
        out.set("ok", Json::boolean(!ids.empty()));
        out.set("graph", Json::string(name));
        out.set("system", Json::string(s->id));
        Json a = Json::array();
        for (ObjectId id : ids) a.push(Json::number(double(id)));
        out.set("objects", a);
        out.set("text", Json::string(tracery::toText(*g)));
        return out;
    }
    if (op == "example") {
        const std::string n = args.str("name", "gothic");
        if (n == "gothic" || n == "gothic-section") {
            tracery::Graph g = gothicSectionGraph(args.num("size", 30) > 0 ? args.num("size", 30) : 30, args.str("graph", "GothicSection"));
            auto pl = viewPlane(args.str("view", "front"), cplane);
            if (!pl) pl = ON_xy_plane;
            if (const Json* at = args.get("at"); at && at->isArray() && at->items.size() >= 2)
                pl->origin = ON_3dPoint(at->items[0].n, at->items[1].n, at->items.size() > 2 ? at->items[2].n : 0);
            pl->UpdateEquation();
            g.plane = *pl;
            Json out = Json::object();
            const tracery::Evaluation e = tracery::evaluate(g);
            out.set("ok", Json::boolean(e.ok()));
            if (args.flag("svg", false))
                out.set("svg", Json::string(diagramSvg(graphSheet(g, e, "AD QUADRATUM  方形法剖面",
                                                                  "A nave and two aisles set out in a governing square: piers at S/4 and 3S/4, aisle vault S/4 to S/2, nave vault S/2 to S."))));
            std::string name;
            const auto ids = addControlGraph(doc, g, "ad-quadratum", &name);
            out.set("graph", Json::string(name));
            Json a = Json::array();
            for (ObjectId id : ids) a.push(Json::number(double(id)));
            out.set("objects", a);
            return out;
        }
        if (n == "classical" || n == "facade") {
            Json a = Json::object();
            Json b = Json::object();
            b.set("style", Json::string(args.str("style", "classical")));
            a.set("building", b);
            a.set("style", Json::string(args.str("style", "classical")));
            a.set("svg", Json::boolean(args.flag("svg", false)));
            return scriptCall(doc, "analyze", a, cplane);
        }
        return err("examples: gothic, classical");
    }
    return err("dn.proportions: systems, system, analyze, generate, example, armatures, dynamic, compose");
}

}  // namespace dn::proportion
