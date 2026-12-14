// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47C (docs/commands/tracery.md section 14): tracery motifs, trimmed bars, the Tracery command and its history,
// the examples. Every motif over a range of counts, frames and sizes evaluates with no failed step; foils, eyes, gap
// circles and the oculus touch to 1e-9; the trimmed bars are closed loops that do not cross themselves and stand exactly
// half a bar off the centre lines; extruded they are closed solids; history follows a changed option.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/History.h"
#include "core/Measure.h"
#include "core/Tracery.h"
#include "core/TraceryBars.h"
#include "core/TraceryDesign.h"
#include "core/TraceryDoc.h"
#include "core/TraceryMotifs.h"
#include "testing.h"

using namespace dn::tracery;

namespace {

constexpr double kPi = 3.14159265358979323846;

std::string outDir()
{
    const char* d = std::getenv("DNURBS_TRACERY_OUT");
    return d ? d : "";
}

void writeFile(const std::string& name, const std::string& text)
{
    if (outDir().empty()) return;
    std::ofstream(outDir() + "/" + name) << text;
}

const ItemResult* itemOf(const Evaluation& e, const std::string& n) { return e.item(n); }

Value valueOf(const Evaluation& e, const std::string& n)
{
    const ItemResult* r = e.item(n);
    return r ? r->value : Value{};
}

std::string label(const MotifSpec& s)
{
    char b[200];
    std::snprintf(b, sizeof b, "%s/%s n=%d S=%g w=%g cusps=%d lights=%d J=%g arch=%s levels=%d hub=%g", s.frame.c_str(), s.motif.c_str(), s.count,
                  s.size, s.bar, int(s.cusps), s.lights, s.jambs, s.arch.c_str(), s.levels, s.hub);
    return b;
}

// Every motif, frame and count worth trying.
std::vector<MotifSpec> allSpecs()
{
    std::vector<MotifSpec> out;
    for (const char* frame : {"circle", "rectangle", "arch"})
        for (const char* motif : {"foils", "petals", "mouchettes", "star", "polygon", "fill", "none"})
            for (int n = 2; n <= 8; ++n) {
                MotifSpec s;
                s.frame = frame, s.motif = motif, s.count = n;
                if (n == 2 && s.motif != "mouchettes") continue;
                if (s.motif == "none" && n > 3) continue;
                if (s.motif == "fill" && n > 6) continue;
                std::vector<MotifSpec> v{s};
                if (s.motif == "foils") {
                    MotifSpec c = s;
                    c.cusps = true;
                    v.push_back(c);
                }
                if (s.motif == "mouchettes") {
                    MotifSpec c = s;
                    c.hub = 0;
                    v.push_back(c);
                    s.cusps = true;  // card 77L: cusped heads (plain where they do not fit)
                    v.push_back(s);
                    c.cusps = true;
                    v.push_back(c);
                }
                if (s.motif == "fill" && n == 3)
                    for (int l : {0, 1, 3}) {
                        MotifSpec c = s;
                        c.levels = l;
                        v.push_back(c);
                    }
                std::vector<MotifSpec> w;
                for (const MotifSpec& x : v) {
                    if (x.frame == "arch")
                        for (const char* a : {"equilateral", "lancet", "drop"})
                            for (int lights : {0, 2})
                                for (double j : {0.0, 60.0}) {
                                    MotifSpec y = x;
                                    y.arch = a, y.lights = lights, y.jambs = j;
                                    if ((lights == 0 || j == 0) && std::string(a) != "equilateral" && n > 3) continue;
                                    w.push_back(y);
                                }
                    else if (x.frame == "rectangle") {
                        w.push_back(x);
                        MotifSpec y = x;
                        y.height = 70;
                        if (n <= 4) w.push_back(y);
                    } else
                        w.push_back(x);
                }
                for (const MotifSpec& x : w) out.push_back(x);
            }
    return out;
}

double distToCurve(const ProductCurve& c, Vec2 p)
{
    if (!c.isArc) {
        const double dx = c.p1.x - c.p0.x, dy = c.p1.y - c.p0.y, L2 = dx * dx + dy * dy;
        double t = ((p.x - c.p0.x) * dx + (p.y - c.p0.y) * dy) / L2;
        t = std::clamp(t, 0.0, 1.0);
        return std::hypot(p.x - c.p0.x - t * dx, p.y - c.p0.y - t * dy);
    }
    const double d = std::hypot(p.x - c.c.x, p.y - c.c.y);
    if (c.full) return std::fabs(d - c.r);
    const double lo = std::min(c.a0, c.a0 + c.sweep), sw = std::fabs(c.sweep);
    double a = std::atan2(p.y - c.c.y, p.x - c.c.x) - lo;
    a = std::fmod(a, 2 * kPi);
    if (a < 0) a += 2 * kPi;
    if (a <= sw) return std::fabs(d - c.r);
    const double e0 = std::hypot(p.x - c.c.x - c.r * std::cos(lo), p.y - c.c.y - c.r * std::sin(lo));
    const double e1 = std::hypot(p.x - c.c.x - c.r * std::cos(lo + sw), p.y - c.c.y - c.r * std::sin(lo + sw));
    return std::min(e0, e1);
}

Vec2 startOf(const ProductCurve& c) { return c.isArc ? Vec2{c.c.x + c.r * std::cos(c.a0), c.c.y + c.r * std::sin(c.a0)} : c.p0; }
Vec2 endOf(const ProductCurve& c)
{
    return c.isArc ? Vec2{c.c.x + c.r * std::cos(c.a0 + c.sweep), c.c.y + c.r * std::sin(c.a0 + c.sweep)} : c.p1;
}

bool insideLoop(const BarLoop& l, Vec2 p)
{
    const auto pts = loopPoints(l, 1);
    bool in = false;
    for (size_t i = 0, j = pts.size() - 1; i < pts.size(); j = i++)
        if ((pts[i].y > p.y) != (pts[j].y > p.y) && p.x < (pts[j].x - pts[i].x) * (p.y - pts[i].y) / (pts[j].y - pts[i].y) + pts[i].x) in = !in;
    return in;
}

// The checks on one set of bars: closed loops, not crossing themselves, inside the outer edge, half a bar off the
// centre lines. Prints what is wrong (with `what`); the number of problems.
int checkBars(const BarRegions& r, const std::vector<ProductCurve>& skel, double w, const std::string& what)
{
    int bad = 0;
    auto say = [&](const std::string& m) {
        if (bad++ < 3) std::printf("    %s: %s\n", what.c_str(), m.c_str());
    };
    if (!r.ok()) {
        say("no bars: " + r.why);
        return bad;
    }
    double scale = 0;
    for (const ProductCurve& c : skel) scale = std::max(scale, c.isArc ? std::hypot(c.c.x, c.c.y) + c.r : std::max(std::hypot(c.p0.x, c.p0.y), std::hypot(c.p1.x, c.p1.y)));
    const double tol = 1e-7 * scale;
    auto closed = [&](const BarLoop& l) {
        for (size_t i = 0; i < l.edges.size(); ++i) {
            const Vec2 a = endOf(l.edges[i]), b = startOf(l.edges[(i + 1) % l.edges.size()]);
            if (std::hypot(a.x - b.x, a.y - b.y) > tol) return false;
        }
        return true;
    };
    for (const BarLoop& l : r.outer) {
        if (!closed(l)) say("outer loop not closed");
        if (loopSelfCrosses(l)) say("outer loop crosses itself");
    }
    const int L = int(r.openings.size());
    for (int k = 0; k < L; ++k) {
        const double d = w / 2 - k * w / (2.0 * L);
        for (size_t i = 0; i < r.openings[size_t(k)].size(); ++i) {
            const BarLoop& l = r.openings[size_t(k)][i];
            if (!closed(l)) say("opening " + std::to_string(i) + " not closed");
            if (loopSelfCrosses(l)) say("opening " + std::to_string(i) + " crosses itself");
            const auto pts = loopPoints(l, 4);
            bool outside = false;
            // never nearer a centre line than half the bar (a cusp or a reflex corner may stand farther off: solid bar)
            double nearest = 1e300;
            for (const Vec2& p : pts) {
                double m = 1e300;
                for (const ProductCurve& c : skel) m = std::min(m, distToCurve(c, p));
                nearest = std::min(nearest, m - d);
                bool inOuter = false;
                for (const BarLoop& o : r.outer) inOuter = inOuter || insideLoop(o, p);
                outside = outside || !inOuter;
            }
            if (nearest < -1e-6 * scale) {
                char b[160];
                std::snprintf(b, sizeof b, "opening %zu (layer %d) comes %.3g nearer a centre line than half its bar", i, k, -nearest);
                say(b);
            }
            // and every edge exactly half a bar off a centre line: concentric with one of its circles, parallel to one of its
            // lines, or the round end of one (radius d)
            for (const ProductCurve& e : l.edges) {
                bool on = false;
                for (const ProductCurve& c : skel) {
                    if (e.isArc && c.isArc)
                        on = on || (std::hypot(e.c.x - c.c.x, e.c.y - c.c.y) < tol && std::fabs(std::fabs(e.r - c.r) - d) < tol);
                    if (!e.isArc && !c.isArc) {
                        const double dx = c.p1.x - c.p0.x, dy = c.p1.y - c.p0.y, L = std::hypot(dx, dy);
                        const double ex = e.p1.x - e.p0.x, ey = e.p1.y - e.p0.y;
                        const double par = std::fabs(dx * ey - dy * ex) / (L * std::max(1e-300, std::hypot(ex, ey)));
                        const double off = std::fabs(dx * (e.p0.y - c.p0.y) - dy * (e.p0.x - c.p0.x)) / L;
                        on = on || (par < 1e-9 && std::fabs(off - d) < tol);
                    }
                }
                on = on || (e.isArc && std::fabs(e.r - d) < tol);
                if (!on) {
                    say("an edge of opening " + std::to_string(i) + " (layer " + std::to_string(k) + ") is not half a bar off any centre line");
                    break;
                }
            }
            if (outside) say("opening " + std::to_string(i) + " is not inside the outer edge");
            // openings of one layer apart from each other (or one inside the other: an island)
            for (size_t j = i + 1; j < r.openings[size_t(k)].size(); ++j) {
                const BarLoop& m = r.openings[size_t(k)][j];
                const auto q = loopPoints(m, 6);
                int in = 0;
                for (const Vec2& p : q) in += insideLoop(l, p) ? 1 : 0;
                if (in != 0 && in != int(q.size())) say("openings " + std::to_string(i) + " and " + std::to_string(j) + " overlap");
            }
        }
    }
    return bad;
}

}  // namespace

TEST(tracery_47c_motifs_evaluate)
{
    int tried = 0, failed = 0, ambiguous = 0;
    for (MotifSpec s : allSpecs())
        for (double size : {10.0, 100.0, 2500.0}) {
            s.height = s.height > 0 ? size * 0.7 : 0;
            s.size = size;
            s.bar = size * 0.04;
            s.jambs = s.jambs > 0 ? size * 0.6 : 0;
            ++tried;
            std::string why;
            auto g = motifGraph(s, "M", &why);
            if (!g) {
                if (failed++ < 8) std::printf("    %s: %s\n", label(s).c_str(), why.c_str());
                continue;
            }
            const Evaluation e = evaluate(*g);
            bool prodOk = true;
            for (const ProductResult& p : e.products) prodOk = prodOk && p.status == Status::Ok;
            if (!e.ok() || !prodOk) {
                if (failed++ < 8) {
                    const ItemResult* f = e.item(e.firstFailure);
                    std::printf("    %s: step %s failed: %s\n", label(s).c_str(), e.firstFailure.c_str(), f ? f->why.c_str() : "a product");
                }
                continue;
            }
            for (const auto& [n, r] : e.items)
                if (r.ambiguous && ambiguous++ < 4) std::printf("    %s: %s ambiguous (%s)\n", label(s).c_str(), n.c_str(), r.choice.c_str());
            // the spec read back from the graph's roots
            auto back = specOf(*g);
            CHECK(back && structureKey(*back) == structureKey(s));
        }
    std::printf("    %d motif graphs evaluated\n", tried);
    CHECK(tried > 300);
    CHECK(failed == 0);
    CHECK(ambiguous == 0);
}

TEST(tracery_47c_tangency)
{
    for (int n = 3; n <= 8; ++n)
        for (double R : {1.0, 100.0, 5000.0}) {
            MotifSpec s;
            s.count = n, s.size = R, s.bar = R * 0.05;
            Evaluation e = evaluate(*motifGraph(s, "F"));
            const Value F = valueOf(e, "F");
            const double r = R * std::sin(kPi / n) / (1 + std::sin(kPi / n));
            CHECK(std::fabs(F.r - r) <= 1e-9 * R);
            CHECK(std::fabs(std::hypot(F.p.x, F.p.y) + F.r - R) <= 1e-9 * R);  // touches the ring inside
            const ItemResult* Fs = itemOf(e, "Fs");
            CHECK(Fs && Fs->entries.size() == size_t(n));
            if (Fs && Fs->entries.size() == size_t(n)) {
                const Value a = Fs->entries[0], b = Fs->entries[1];
                CHECK(std::fabs(std::hypot(a.p.x - b.p.x, a.p.y - b.p.y) - 2 * r) <= 1e-9 * R);  // neighbours touch
            }
            // cusped: the eyes touch each other and the ring's inner edge
            s.cusps = true;
            e = evaluate(*motifGraph(s, "C"));
            const Value E = valueOf(e, "E");
            const double Ri = R - s.bar / 2, rho = Ri * std::sin(kPi / n) / (1 + std::sin(kPi / n));
            CHECK(std::fabs(E.r - rho) <= 1e-9 * R);
            CHECK(std::fabs(std::hypot(E.p.x, E.p.y) + E.r - Ri) <= 1e-9 * R);
            const ItemResult* Ls = itemOf(e, "Ls");
            if (Ls && Ls->entries.size() > 1) {
                const double dc = std::hypot(Ls->entries[0].p.x - Ls->entries[1].p.x, Ls->entries[0].p.y - Ls->entries[1].p.y);
                CHECK(std::fabs(dc - 2 * rho) <= 1e-9 * R);  // the eyes touch: the cusps come to a point
            }
        }
    // six circles of R/3
    {
        auto s = *motifExample("circles6");
        const Evaluation e = evaluate(*motifGraph(s, "Six"));
        CHECK(std::fabs(valueOf(e, "F").r - s.size / 3) <= 1e-9 * s.size);
    }
    // fill: every gap circle touches its three
    {
        MotifSpec s;
        s.motif = "fill", s.count = 3, s.levels = 3, s.bar = 0.05;  // thin bars: every gap circle kept
        auto g = motifGraph(s, "Fill");
        const Evaluation e = evaluate(*g);
        CHECK(e.ok());
        int touching = 0;
        for (const Item& it : g->items) {
            if (it.op != "tangent" || it.name[0] != 'G') continue;  // the gap circles
            const Value X = valueOf(e, it.name);
            for (size_t k = 0; k < 3; ++k) {
                const std::string& a = it.args[k];
                Value A;
                if (a.find('.') != std::string::npos) {
                    const ItemResult* r = e.item(a.substr(0, a.find('.')));
                    A = r ? r->entries[size_t(std::atoi(a.c_str() + a.find('.') + 1))] : Value{};
                } else
                    A = valueOf(e, a);
                const double d = std::hypot(A.p.x - X.p.x, A.p.y - X.p.y);
                const bool in = a == "Outer";
                const bool ok = std::fabs(in ? d - (A.r - X.r) : d - (A.r + X.r)) <= 1e-9 * s.size;
                if (!ok) std::printf("    %s does not touch %s\n", it.name.c_str(), a.c_str());
                CHECK(ok);
                touching += ok;
            }
        }
        CHECK(touching >= 3 * 26);
    }
    // the oculus touches the arch and both lights, for every arch kind
    for (const char* a : {"equilateral", "lancet", "drop"}) {
        MotifSpec s;
        s.frame = "arch", s.arch = a, s.motif = "foils", s.count = 3;
        const Evaluation e = evaluate(*motifGraph(s, "W"));
        CHECK(e.ok());
        const Value O = valueOf(e, "Outer");
        for (const char* other : {"CW", "CE", "LE", "RW"}) {
            const Value C = valueOf(e, other);
            const double d = std::hypot(C.p.x - O.p.x, C.p.y - O.p.y);
            const bool inside = std::string(other) == "CW" || std::string(other) == "CE";
            CHECK(std::fabs(inside ? d - (C.r - O.r) : d - (C.r + O.r)) <= 1e-9 * s.size);
        }
        CHECK(std::fabs(O.p.x) <= 1e-9 * s.size);  // on the axis
    }
}

TEST(tracery_47c_trimmed_bars)
{
    int tried = 0, bad = 0, openings = 0;
    for (MotifSpec s : allSpecs())
        for (int layers : {1, 3}) {
            if (layers == 3 && s.frame != "circle") continue;
            s.layers = layers;
            auto g = motifGraph(s, "B");
            if (!g) continue;
            const Evaluation e = evaluate(*g);
            const auto skel = skeletonOf(e);
            const BarRegions r = trimBars(skel, s.bar, s.layers);
            ++tried;
            const int b = checkBars(r, skel, s.bar, label(s) + " layers=" + std::to_string(layers));
            bad += b;
            if (b && bad < 40) {  // drawn for looking at (DNURBS_TRACERY_OUT)
                std::string f = "47c_bad_" + label(s) + ".svg";
                for (char& ch : f)
                    if (ch == ' ' || ch == '/' || ch == '=') ch = '_';
                writeFile(f, barsSvg(*g, e, r, 900, false));
            }
            if (r.ok()) openings += int(r.openings[0].size());
            if (s.motif != "none" && r.ok() && r.openings[0].size() < 2) {
                std::printf("    %s: only %zu openings\n", label(s).c_str(), r.openings[0].size());
                ++bad;
            }
            // the flat region is a valid surface
            std::string why;
            auto brep = barsBrep(*g, r, 0, 0.001, why);
            if (!brep || !brep->IsValid()) {
                if (bad++ < 40) std::printf("    %s: flat bars not made (%s)\n", label(s).c_str(), why.c_str());
            }
        }
    std::printf("    %d sets of bars trimmed, %d openings\n", tried, openings);
    CHECK(tried > 300);
    CHECK(bad == 0);
    // the counts of openings the classic motifs have
    auto count = [](const MotifSpec& s) {
        auto g = motifGraph(s, "C");
        const BarRegions r = trimBars(skeletonOf(evaluate(*g)), s.bar, 1);
        return r.ok() ? int(r.openings[0].size()) : -1;
    };
    MotifSpec six = *motifExample("circles6");
    CHECK(count(six) == 6 + 1 + 6);  // six eyes, the middle, six spandrels by the ring
    MotifSpec trefoil;
    trefoil.count = 3;
    CHECK(count(trefoil) == 3 + 1 + 3);
    trefoil.cusps = true;
    CHECK(count(trefoil) == 1 + 3);  // one cusped opening, three spandrels
    MotifSpec star;
    star.motif = "star", star.count = 5;
    CHECK(count(star) == 1 + 5 + 5);  // the pentagon, the five points, the five spaces by the ring
}

TEST(tracery_47c_extruded_solids)
{
    int tried = 0, bad = 0;
    for (const std::string& name : motifExampleNames())
        for (int layers : {1, 2, 3}) {
            MotifSpec s = *motifExample(name);
            s.layers = layers;
            s.depth = s.size * 0.08;
            auto g = motifGraph(s, "X");
            const Evaluation e = evaluate(*g);
            std::string why;
            BarRegions r;
            auto b = makeBars(*g, e, 0.001, why, &r);
            ++tried;
            if (!b) {
                std::printf("    %s layers %d: no solid (%s)\n", name.c_str(), layers, why.c_str());
                ++bad;
                continue;
            }
            ON_wString log;
            ON_TextLog tl(log);
            const bool valid = b->IsValid(&tl);
            const bool solid = b->IsSolid();
            const bool vol = dn::brepVolume(*b).value > 0;
            if (!valid || !solid || !vol) {
                std::printf("    %s layers %d: valid %d solid %d volume %d, %d faces\n", name.c_str(), layers, int(valid), int(solid), int(vol), b->m_F.Count());
                ++bad;
            }
        }
    std::printf("    %d solids\n", tried);
    CHECK(bad == 0);
}

TEST(tracery_47c_document_and_history)
{
    dn::Document doc;
    dn::historySettings().always = true;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += "  | " + m + "\n"; });
    struct Show {
        std::string& s;
        int before = testing::failed;
        ~Show()
        {
            if (testing::failed != before) std::printf("%s", s.c_str());
        }
    } show{said};
    run.holdOptions({{"Frame", "Circle"}, {"Motif", "Foils"}, {"Count", "4"}, {"Size", "100"}, {"BarWidth", "6"}, {"Cusps", "No"}, {"Depth", "0"}, {"Layers", "1"}});
    CHECK(run.start("Tracery"));
    run.typed("0,0,0");
    CHECK(!run.active());
    const auto names = designNames(doc);
    CHECK(names.size() == 1 && names[0] == "Tracery1");
    const dn::ObjectId bars = barsOf(doc, "Tracery1");
    CHECK(bars != 0);
    const dn::Object* o = doc.find(bars);
    CHECK(o && dn::historyOf(*o) && dn::historyOf(*o)->command == "Tracery");
    // the layers
    const auto L = designLayers(doc);
    CHECK(o && o->layer == L.bars);
    int skeleton = 0, construction = 0;
    for (const auto& [id, key] : productObjects(doc, "Tracery1")) {
        const dn::Object* c = doc.find(id);
        if (!c) continue;
        if (c->layer == L.skeleton) ++skeleton;
        if (c->layer == L.construction) ++construction;
    }
    CHECK(skeleton == 1 + 4);  // the ring and four foils
    CHECK(construction == 4);  // the lines between the foils
    auto areaOf = [&](dn::ObjectId id) {
        const dn::Object* x = doc.find(id);
        const ON_Brep* b = x ? ON_Brep::Cast(x->geometry.get()) : nullptr;
        return b ? dn::brepArea(*b).value : 0.0;
    };
    const double area4 = areaOf(bars);
    CHECK(area4 > 0);
    // an option changed through the history record: the graph, its curves and the bars follow, in one undo step
    doc.beginUndo("set_history_value");
    std::string why;
    CHECK(dn::setHistoryValue(doc, bars, "count", 6, &why) == 1);
    doc.endUndo();
    auto g = loadGraph(doc, "Tracery1");
    CHECK(g && g->item("n") && g->item("n")->args[0] == "6");
    int foils = 0;
    for (const auto& [id, key] : productObjects(doc, "Tracery1")) foils += key.rfind("foil", 0) == 0;
    CHECK(foils == 6);
    const double area6 = areaOf(bars);
    CHECK(area6 > 0 && std::fabs(area6 - area4) > 1);
    CHECK(barsOf(doc, "Tracery1") == bars);  // the same object
    CHECK(doc.find(bars) && dn::historyOf(*doc.find(bars)));  // still a child
    // a change of structure through history: the steps are written again
    doc.beginUndo("set_history_value");
    CHECK(dn::setHistoryValue(doc, bars, "motif", 3, &why) == 1);  // star
    doc.endUndo();
    g = loadGraph(doc, "Tracery1");
    CHECK(g && g->product("edge") && !g->product("foil"));
    // the graph edited by hand: the bars follow and the record's values keep in step
    CHECK(run.start("TraceryGraph"));
    run.typed("use Tracery1");
    run.typed("set n 7");
    run.input(dn::Input::enter());
    o = doc.find(bars);
    CHECK(o && dn::historyOf(*o) && dn::historyOf(*o)->value("count") == 7);
    CHECK(o && dn::historyOf(*o) && dn::historyOf(*o)->value("motif") == 3);
    // undo walks back through it all
    CHECK(doc.undo());
    CHECK(doc.undo());
    CHECK(doc.undo());
    g = loadGraph(doc, "Tracery1");
    CHECK(g && g->item("n")->args[0] == "4" && g->product("foil"));
    CHECK(std::fabs(areaOf(bars) - area4) < 1e-6);
    // the depth: a solid
    doc.beginUndo("set_history_value");
    CHECK(dn::setHistoryValue(doc, bars, "depth", 8, &why) == 1);
    doc.endUndo();
    o = doc.find(bars);
    const ON_Brep* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    CHECK(b && b->IsSolid());
    // the 3dm file keeps it all; editing goes on
    const std::string path = (outDir().empty() ? std::string("/tmp") : outDir()) + "/tracery_47c_roundtrip.3dm";
    std::string err;
    CHECK(dn::write3dm(doc, path, &err));
    dn::Document re;
    CHECK(dn::read3dm(re, path, &err));
    CHECK(designNames(re).size() == 1);
    std::remove(path.c_str());
    dn::historySettings().always = false;
}

TEST(tracery_47c_examples)
{
    for (const std::string& name : motifExampleNames()) {
        auto s = motifExample(name);
        CHECK(s.has_value());
        if (!s) continue;
        auto g = motifGraph(*s, name);
        CHECK(g.has_value());
        if (!g) continue;
        const Evaluation e = evaluate(*g);
        CHECK(e.ok());
        BarRegions r;
        std::string why;
        auto b = makeBars(*g, e, 0.001, why, &r);
        if (!b) std::printf("    %s: %s\n", name.c_str(), why.c_str());
        CHECK(b && b->IsValid());
        CHECK(checkBars(r, skeletonOf(e), s->bar, name) == 0);
        writeFile("47c_" + name + ".svg", barsSvg(*g, e, r, 900, true));
        writeFile("47c_" + name + "_bars.svg", barsSvg(*g, e, r, 900, false));
    }
    // through the command
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.holdOptions({{"Example", "Window"}});
    CHECK(run.start("Tracery"));
    run.typed("0,0,0");
    CHECK(designNames(doc).size() == 1);
    auto g = loadGraph(doc, designNames(doc)[0]);
    CHECK(g && g->product("lightW1") && g->product("lobe"));
    // every motif drawn (for looking at)
    if (!outDir().empty())
        for (const std::string& m : motifNames()) {
            MotifSpec s;
            s.motif = m;
            s.count = m == "mouchettes" ? 3 : m == "petals" ? 10 : 5;
            if (m == "fill") s.count = 3;
            auto mg = motifGraph(s, m);
            const Evaluation me = evaluate(*mg);
            const BarRegions mr = trimBars(skeletonOf(me), s.bar, 2);
            writeFile("47c_motif_" + m + ".svg", barsSvg(*mg, me, mr, 900, true));
            writeFile("47c_motif_" + m + "_bars.svg", barsSvg(*mg, me, mr, 900, false));
        }
}
