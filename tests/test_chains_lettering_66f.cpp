// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66F (docs/commands/batch66_jewelry_language.md, "66F"): chains (six link kinds laid hook to hook along a curve,
// counted from the length, closed evened out or bridged by a clasp, the check for links that run into each other on a
// tight bend), clasps (lobster, spring ring, toggle, box; open and closed; on a chain's ends, in place of a piece's
// clasp, on a ring), lettering (the built-in stroke font, the region, the stroke check, name pendants and name rings),
// the commands at the jewelry and architecture scales, and the nodes.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "core/ChainPieces.h"
#include "core/Clasps.h"
#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/JewelNodes.h"
#include "core/Jewelry.h"
#include "core/JewelryFit.h"
#include "core/Lettering.h"
#include "core/Measure.h"
#include "core/Scales.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeGraph.h"
#include "testing.h"

namespace jwn = dn::jewelnodes;
namespace cl = dn::clasps;
namespace cp = dn::chainpieces;
namespace lt = dn::lettering;
using dn::nodes::Value;

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

double volumeOf(const ON_Brep& b) { return std::abs(dn::brepVolume(b).value); }

bool allSolid(const std::vector<std::unique_ptr<ON_Brep>>& v)
{
    if (v.empty()) return false;
    for (const auto& b : v)
        if (!b || !b->IsValid() || !b->IsSolid()) return false;
    return true;
}

std::string userString(const dn::Object& o, const std::string& key)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == key) return v;
    return {};
}

struct Run {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    explicit Run(ON::LengthUnitSystem u = ON::LengthUnitSystem::Millimeters)
    {
        doc.setUnits(u);
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    size_t count() const { return doc.objects().size(); }
};

}  // namespace

// ---------------------------------------------------------------- chains

TEST(jewel66f_chain_kinds_straight_and_closed)
{
    // Every kind: a straight chain's links keep a wire apart (they may touch, never run in), the pitch is its own.
    for (const auto& name : jwn::linkKindNames()) {
        const auto kind = *jwn::linkKindNamed(name);
        jwn::ChainSet s;
        s.kind = kind, s.wire = 0.5, s.closed = 0;
        ON_LineCurve line(P(0, 0), P(60, 0));
        const auto r = jwn::chain(line, s);
        CHECK(r.why.empty() && allSolid(r.links) && r.lines.size() == r.links.size());
        CHECK(r.clashes.empty());
        if (!r.clashes.empty()) std::printf("  %s straight: %zu clashes, worst %.3f\n", name.c_str(), r.clashes.size(), r.clashes[0].overlap);
        // The outside width a wire gives and back.
        CHECK(std::abs(jwn::linkWireForWidth(kind, jwn::linkWidthForWire(kind, 0.5)) - 0.5) < 1e-12);
        // Laid flat round a 450 mm necklace loop: closed, the count a whole round of the pattern, nothing touching.
        auto loop = cp::necklaceLoop(450, ON_xy_plane);
        CHECK(loop && std::abs(dn::arcLength(*loop, loop->Domain().Min(), loop->Domain().Max()) - 450) < 0.5);
        jwn::ChainSet c = s;
        c.closed = -1;
        const auto rc = jwn::chain(*loop, c);
        CHECK(rc.closed && allSolid(rc.links));
        const int n = int(rc.links.size());
        if (kind == jwn::LinkKind::Cable || kind == jwn::LinkKind::Oval) CHECK(n % 2 == 0);
        if (kind == jwn::LinkKind::Box || kind == jwn::LinkKind::Figaro) CHECK(n % 4 == 0);
        if (kind == jwn::LinkKind::Rope) CHECK(n % 3 == 0);
        CHECK(rc.clashes.empty());
        if (!rc.clashes.empty()) std::printf("  %s loop: %zu clashes, worst %.3f (links %d, %d of %d)\n", name.c_str(), rc.clashes.size(), rc.clashes[0].overlap, rc.clashes[0].a, rc.clashes[0].b, n);
        // The last link meets the first as the others meet: their middles a pitch apart (within a few per cent).
        auto mid = [](const std::vector<ON_3dPoint>& l) {
            ON_3dPoint m(0, 0, 0);
            for (const auto& p : l) m += p;
            return m / double(l.size());
        };
        if (kind != jwn::LinkKind::Figaro && n > 3) {
            const double first = mid(rc.lines[0]).DistanceTo(mid(rc.lines[1])), wrap = mid(rc.lines[size_t(n) - 1]).DistanceTo(mid(rc.lines[0]));
            CHECK(std::abs(wrap - first) < 0.03 * first);
        }
    }
}

TEST(jewel66f_chain_tight_bend_flagged)
{
    // A cable chain of 0.5 mm wire round a 1.6 mm radius: its links run into each other, said with where and by how much.
    jwn::ChainSet s;
    s.kind = jwn::LinkKind::Cable, s.wire = 0.5, s.closed = 0;
    ON_ArcCurve tight(ON_Arc(ON_Circle(ON_xy_plane, 1.6), ON_Interval(0, 1.9 * ON_PI)));
    const auto r = jwn::chain(tight, s);
    CHECK(!r.clashes.empty());
    if (!r.clashes.empty()) {
        CHECK(r.clashes[0].overlap > 0 && r.clashes[0].bend > 0.5 && r.clashes[0].bend < 6);
        CHECK(!cp::clashText(r.clashes, 0, "mm").empty());
        std::printf("  tight: %zu links, %zu clashes, first %d-%d by %.3f, bend %.3f\n", r.links.size(), r.clashes.size(), r.clashes[0].a, r.clashes[0].b,
                    r.clashes[0].overlap, r.clashes[0].bend);
    }
    // The least bend these links take; round a little more than it they lie clear, round less they clash.
    const double least = jwn::chainMinBend(s);
    CHECK(least > 1.6 && least < 30);
    ON_ArcCurve easy(ON_Arc(ON_Circle(ON_xy_plane, 1.25 * least), ON_Interval(0, ON_PI)));
    CHECK(jwn::chain(easy, s).clashes.empty());
    ON_ArcCurve hard(ON_Arc(ON_Circle(ON_xy_plane, 0.6 * least), ON_Interval(0, ON_PI)));
    CHECK(!jwn::chain(hard, s).clashes.empty());
    // A chain lying across itself is found too (not only neighbours).
    std::vector<std::vector<ON_3dPoint>> lines = {{P(0, 0), P(1, 0), P(1, 1), P(0, 1)}, {P(0.5, -1, 0.2), P(0.5, 2, 0.2), P(0.6, 2, 0.2), P(0.6, -1, 0.2)}};
    CHECK(!jwn::chainClashes(lines, 0.5, 0.01, false).empty());
}

TEST(jewel66f_catenary_hangs)
{
    // Two bollards 2.4 m apart (in metres): the curve meets both, is as long as asked and sags down.
    auto c = jwn::catenary(P(0, 0, 0.9), P(2.4, 0, 0.9), 2.5);
    CHECK(c != nullptr);
    if (c) {
        CHECK(c->PointAtStart().DistanceTo(P(0, 0, 0.9)) < 1e-9 && c->PointAtEnd().DistanceTo(P(2.4, 0, 0.9)) < 1e-9);
        CHECK(std::abs(dn::arcLength(*c, c->Domain().Min(), c->Domain().Max()) - 2.5) < 0.01);
        const ON_3dPoint mid = c->PointAt(c->Domain().Mid());
        CHECK(mid.z < 0.6 && std::abs(mid.x - 1.2) < 0.05);
    }
}

// ---------------------------------------------------------------- clasps

TEST(jewel66f_clasps_open_closed)
{
    for (const auto& name : cl::claspKindNames()) {
        for (bool open : {false, true}) {
            cl::ClaspSet s;
            s.kind = *cl::claspKindNamed(name), s.chainWidth = 2, s.minWall = 0.5, s.open = open;
            const cl::Clasp c = cl::makeClasp(s);
            CHECK(c.why.empty() && !c.parts.empty() && !c.mate.empty() && c.length > 0);
            for (const auto* v : {&c.parts, &c.mate})
                for (const auto& p : *v) {
                    CHECK(p.brep && p.brep->IsValid() && p.brep->IsSolid());
                    if (!(p.brep && p.brep->IsValid() && p.brep->IsSolid())) std::printf("  %s %s: %s not a solid\n", name.c_str(), open ? "open" : "closed", p.role.c_str());
                }
            if (!open) {
                CHECK(c.fits);
                if (!c.fits)
                    for (const auto& x : c.checks) std::printf("  %s: %s\n", name.c_str(), x.c_str());
            }
            CHECK(!c.sizes.empty());
            // The moving part is there, open or closed.
            if (name == "Lobster") {
                bool gate = false;
                for (const auto& p : c.parts) gate = gate || p.role == "gate";
                CHECK(gate);
            }
        }
        // Sized by the chain: a wider chain, a bigger clasp; jewellers' sizes at 2 mm.
        const auto k = *cl::claspKindNamed(name);
        CHECK(cl::claspSizeFor(k, 4, 0.5) > cl::claspSizeFor(k, 2, 0.5));
    }
    CHECK(std::abs(cl::claspSizeFor(cl::ClaspKind::Lobster, 2, 0.5) - 10.2) < 1e-9);
    CHECK(std::abs(cl::claspSizeFor(cl::ClaspKind::SpringRing, 2, 0.5) - 6) < 1e-9);
    // The lobster's end ring is round the tip when closed, let go of when open.
    cl::ClaspSet s;
    s.chainWidth = 2, s.minWall = 0.5;
    const auto closed = cl::makeClasp(s);
    s.open = true;
    const auto open = cl::makeClasp(s);
    CHECK(open.length > closed.length + 2);
}

TEST(jewel66f_necklace_with_clasp)
{
    // A 2 mm cable necklace, 450 mm round with its lobster: the clasp bridges the gap, the chain lies clear.
    auto loop = cp::necklaceLoop(450, ON_xy_plane);
    for (const char* kind : {"Cable", "Rope", "Box"}) {
        cp::ChainBuild b;
        b.kind = *jwn::linkKindNamed(kind), b.width = 2, b.clasp = cl::ClaspKind::Lobster, b.minWall = 0.5;
        auto r = cp::buildChain(*loop, b);
        CHECK(r.why.empty() && r.closed && r.links > 50);
        CHECK(r.clashes.empty());
        int links = 0, clasp = 0, caps = 0;
        for (const auto& p : r.parts) {
            CHECK(p.brep && p.brep->IsValid());
            links += p.role == "link", caps += p.role == "cap", clasp += p.role != "link" && p.role != "cap";
        }
        CHECK(links == r.links && clasp >= 4);
        CHECK((std::string(kind) == "Cable") == (caps == 0));
        CHECK(std::abs(r.width - 2) < 1e-9 && r.minBend > 0);
    }
}

// ---------------------------------------------------------------- lettering

TEST(jewel66f_font_and_stroke_check)
{
    // Every character of the font draws.
    for (char c : lt::fontCharacters()) {
        if (c == ' ') continue;
        lt::FontSet f;
        const auto l = lt::layText(std::string(1, c), f);
        CHECK((!l.strokes.empty() || !l.dots.empty()) && l.missing.empty() && l.letters.size() == 1);
    }
    lt::FontSet f;
    const auto anna = lt::layText("Anna", f);
    CHECK(anna.letters.size() == 4 && anna.letterText == "Anna" && anna.stroke > 0.7 && anna.stroke < 0.75);
    CHECK(std::abs(anna.box.m_max.y - 8) < 0.6);  // capital height
    // A character the font lacks is said, not drawn.
    CHECK(lt::layText("A\xE4\xB8\xAD", f).missing == "\xE4\xB8\xAD");
    // The check: strokes thinner than the least are found with their width; a counter too small; a narrow gap; pieces.
    {
        ON_BoundingBox box(P(-1, -1), P(20, 8));
        lt::Region r(box, 0.03);
        r.addStroke({ON_2dPoint(0, 0), ON_2dPoint(6, 0)}, 0.3);         // thin
        r.addStroke({ON_2dPoint(0, 0), ON_2dPoint(0, 6)}, 1.0);         // thick
        r.addRing(ON_2dPoint(10, 3), 0.15, 1.2);                        // a hole 0.3 across
        r.addRoundedRect(ON_2dPoint(14, 0), ON_2dPoint(16, 6), 0.1);
        r.addRoundedRect(ON_2dPoint(16.25, 0), ON_2dPoint(18, 6), 0.1);  // 0.25 from the last
        lt::CheckLimits lim;
        lim.stroke = 0.6, lim.counter = 0.5, lim.gap = 0.4;
        const auto c = lt::checkRegion(r, lim);
        int strokes = 0, counters = 0, gaps = 0, pieces = 0;
        for (const auto& s : c.spots) {
            if (s.what == "stroke") {
                ++strokes;
                CHECK(std::abs(s.size - 0.3) < 0.08 && s.at.x > 0.5 && s.at.x < 6.5);
            }
            if (s.what == "counter") {
                ++counters;
                CHECK(std::abs(s.size - 0.3) < 0.08 && s.at.DistanceTo(P(10, 3)) < 0.2);
            }
            if (s.what == "gap") {
                ++gaps;
                CHECK(std::abs(s.size - 0.25) < 0.08 && std::abs(s.at.x - 16.12) < 0.3);
            }
            if (s.what == "piece") ++pieces;
        }
        CHECK(strokes == 1 && counters == 1 && gaps == 1 && pieces == 3 && c.pieces == 4);
        if (!(strokes == 1 && counters == 1 && gaps == 1)) std::printf("  check: %s\n", lt::checkText(c, nullptr, "mm", 20).c_str());
        // The thick stroke alone passes.
        lt::Region ok(box, 0.03);
        ok.addStroke({ON_2dPoint(0, 0), ON_2dPoint(6, 0)}, 0.8);
        CHECK(lt::checkRegion(ok, lim).ok());
    }
}

TEST(jewel66f_name_pendants)
{
    lt::PendantSet s;
    s.font.height = 8;
    s.limits.stroke = 0.6, s.limits.counter = 0.5, s.limits.gap = 0.4;
    for (const auto& backing : lt::backingNames()) {
        s.backing = *lt::backingNamed(backing);
        for (const char* name : {"Anna", "Lucia", "Jo"}) {
            auto r = lt::namePendant(name, {}, s);
            CHECK(r.why.empty() && allSolid(r.solids) && r.solids.size() == 1);
            // Script letters joined (dots sitting on their stems), on a bar or a plate: one piece, strokes thick enough.
            CHECK(r.check.pieces == 1);
            if (!r.check.ok()) std::printf("  %s %s: %s\n", backing.c_str(), name, lt::checkText(r.check, &r.line, "mm").c_str());
            CHECK(r.check.ok());
            const bool loopsAtEnds = r.loops[0].x < r.box.m_min.x + 3 && r.loops[1].x > r.box.m_max.x - 3;
            CHECK(r.volume > 0 && loopsAtEnds);
            if (!loopsAtEnds)
                std::printf("  %s %s: loops at %.2f, %.2f; box %.2f..%.2f\n", backing.c_str(), name, r.loops[0].x, r.loops[1].x, r.box.m_min.x, r.box.m_max.x);
        }
    }
    // A small closed hole is said: the M on a bar leaves a pocket under its middle.
    {
        lt::PendantSet m = s;
        m.backing = lt::Backing::Bar;
        auto r = lt::namePendant("Mm", {}, m);
        std::printf("  Mm bar: %s\n", lt::checkText(r.check, &r.line, "mm").c_str());
    }
    // The plate carries raised letters: thicker than the letters alone.
    s.backing = lt::Backing::Plate;
    auto plate = lt::namePendant("Anna", {}, s);
    CHECK(plate.solids.size() == 1 && plate.box.m_max.z - plate.box.m_min.z > s.thickness);
    // Too thin to cast: 4 mm letters of 0.36 mm strokes, said with where.
    s.backing = lt::Backing::Joined;
    s.font.height = 4;
    auto thin = lt::namePendant("Anna", {}, s);
    bool strokeSaid = false;
    for (const auto& sp : thin.check.spots) strokeSaid = strokeSaid || (sp.what == "stroke" && sp.size < 0.5);
    CHECK(!thin.check.ok() && strokeSaid);
    CHECK(lt::checkText(thin.check, &thin.line, "mm").find("under 0.6") != std::string::npos);
    // Printed letters not joined: loose pieces said.
    s.font.height = 8, s.font.hand = lt::Hand::Print;
    auto loose = lt::namePendant("Anna", {}, s);
    CHECK(loose.check.pieces > 1 && !loose.check.ok());
    // Outlines given instead of text (a font's or drawn): an O with its counter.
    ON_Circle outer(ON_xy_plane, 4), inner(ON_xy_plane, 2.5);
    ON_ArcCurve a(outer), b(inner);
    s.backing = lt::Backing::Joined;
    auto o = lt::namePendant("", {&a, &b}, s);
    CHECK(o.why.empty() && allSolid(o.solids));
    if (!o.solids.empty()) {
        const double want = ON_PI * (16 - 6.25) * s.thickness;
        // The loops add a little.
        CHECK(o.volume > 0.95 * want && o.volume < 1.4 * want);
    }
}

TEST(jewel66f_name_rings)
{
    lt::RingSet s;
    s.font.height = 2.2, s.font.hand = lt::Hand::Print;
    s.limits.stroke = 0.15, s.limits.counter = 0.15, s.limits.gap = 0.15;
    // The band alone, to compare (made as nameRing makes it).
    dn::ShankSpec spec;
    spec.profile = dn::ShankProfile::Flat, spec.width = s.width, spec.thickness = s.thickness;
    std::string why;
    const auto plain = dn::ringShank(ON_Circle(ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis), 0.5 * s.inner), spec, 1.0, nullptr, nullptr, why);
    CHECK(plain && plain->IsSolid());
    // Letters wrapped round the inside, not joined (the Boolean on a curved band is slow without OCCT; the app has it):
    // closed solids, one per letter piece, lying on the inside face at the top.
    s.inside = true, s.engrave = true, s.join = false;
    auto cutters = lt::nameRing("AJ", {}, s);
    CHECK(cutters.why.empty() && cutters.band && allSolid(cutters.letters) && cutters.letters.size() == 2);
    for (const auto& l : cutters.letters) {
        const ON_BoundingBox b = l->BoundingBox();
        CHECK(b.m_max.z > 0.5 * s.inner - s.depth - 0.05 && b.m_min.z < 0.5 * s.inner + 0.05 && std::abs(b.Center().x) < 3);
    }
    CHECK(cutters.textLength > 2 && cutters.textLength < cutters.room && cutters.check.ok());
    // Joined (the band built flat with its letters, then bent round): engraved inside takes metal away by the letters'
    // area times the depth (about); raised outside adds it, standing out at the top.
    s.join = true;
    auto engraved = lt::nameRing("ALWAYS", {}, s);
    CHECK(engraved.why.empty() && engraved.band && engraved.band->IsSolid() && engraved.letters.empty());
    // The plain flat band's volume: a rectangle turned round.
    const double R0 = 0.5 * s.inner, plainV = ON_PI * ((R0 + s.thickness) * (R0 + s.thickness) - R0 * R0) * s.width;
    if (engraved.band) {
        const double v = volumeOf(*engraved.band);
        CHECK(v < plainV - 0.2 && v > 0.97 * plainV);
        if (!(v < plainV - 0.2 && v > 0.97 * plainV)) std::printf("  engraved %.3f, plain %.3f\n", v, plainV);
    }
    s.inside = false, s.engrave = false;
    auto raised = lt::nameRing("AJ", {}, s);
    CHECK(raised.why.empty() && raised.band && raised.band->IsSolid());
    if (raised.band) CHECK(volumeOf(*raised.band) > plainV + 0.1);
    if (raised.band) CHECK(raised.band->BoundingBox().m_max.z > 0.5 * s.inner + s.thickness + 0.5 * s.raise);
    // A text longer than the band has room for is said.
    lt::RingSet tiny = s;
    tiny.inner = 3, tiny.join = false;
    CHECK(!lt::nameRing("ALWAYS AND FOREVER", {}, tiny).note.empty());
}

// ---------------------------------------------------------------- commands

TEST(jewel66f_commands_chain_and_clasp)
{
    // The jewelry scale: a necklace loop with its lobster (nothing picked).
    {
        Run r;
        r.run.start("Chain", "Scale=Jewelry Type=Curb Width=3");
        r.run.input(dn::Input::enter());
        CHECK(!r.run.active() && r.count() >= 5);
        CHECK(r.said.find("Curb chain 3 mm wide") != std::string::npos && r.said.find("lobster") != std::string::npos);
        CHECK(r.said.find("No links run into each other") != std::string::npos);
    }
    // An open chain on a picked line, then a clasp on its ends.
    {
        Run r;
        const auto line = r.doc.add(ON_LineCurve(P(0, 0), P(180, 0)));
        r.doc.setSelection({line});
        r.run.start("Chain", "Scale=Jewelry Clasp=None Width=2");
        CHECK(!r.run.active());
        const dn::Object* links = nullptr;
        for (const auto& o : r.doc.objects())
            if (!userString(o, "Chain.End0").empty()) links = &o;
        CHECK(links != nullptr);
        if (links) {
            r.doc.setSelection({links->id});
            const size_t before = r.count();
            r.run.start("Clasp", "Type=SpringRing");
            CHECK(!r.run.active() && r.count() > before);
            CHECK(r.said.find("on the chain's ends") != std::string::npos);
        }
    }
    // The architecture scale, only Scale= changed: a chain hung between two bollard tops 2.4 m apart (in metres).
    {
        Run r(ON::LengthUnitSystem::Meters);
        r.run.start("Chain", "Scale=Architecture Hang=Yes");
        r.run.input(dn::Input::picked(P(0, 0, 0.9)));
        r.run.input(dn::Input::picked(P(2.4, 0, 0.9)));
        CHECK(!r.run.active());
        CHECK(r.said.find("Cable chain 0.06 m wide") != std::string::npos);
        ON_BoundingBox box;
        for (const auto& o : r.doc.objects()) box.Union(o.geometry->BoundingBox());
        CHECK(box.m_min.z < 0.9 - 0.08 && box.m_max.x > 2.35 && box.m_min.x < 0.05);
    }
    // A tennis bracelet's clasp replaced by a box clasp.
    {
        Run r;
        r.run.start("JewelryPiece", "Type=tennis");
        CHECK(!r.run.active());
        dn::ObjectId claspId = 0;
        for (const auto& o : r.doc.objects())
            if (userString(o, dn::jewelry::fit::kRoleKey) == "clasp" && !claspId) claspId = o.id;
        CHECK(claspId != 0);
        if (claspId) {
            r.doc.setSelection({claspId});
            r.said.clear();
            r.run.start("Clasp", "Type=Box");
            CHECK(!r.run.active() && r.said.find("in place of the piece's clasp") != std::string::npos);
            CHECK(r.doc.find(claspId) == nullptr);
        }
    }
}

TEST(jewel66f_commands_lettering)
{
    {
        Run r;
        r.run.start("NamePendant", "Text=\"Anna Lee\" Backing=Bar Scale=Jewelry");
        r.run.input(dn::Input::enter());
        CHECK(!r.run.active() && r.count() == 1);
        CHECK(r.said.find("\"Anna Lee\"") != std::string::npos && r.said.find("one piece") != std::string::npos);
        CHECK(r.said.find("g in silver") != std::string::npos);
    }
    {
        // Drawn outlines selected first: used instead of the font.
        Run r;
        const auto a = r.doc.add(ON_ArcCurve(ON_Circle(ON_xy_plane, 4)));
        const auto b = r.doc.add(ON_ArcCurve(ON_Circle(ON_xy_plane, 2.5)));
        r.doc.setSelection({a, b});
        r.run.start("NamePendant", "Scale=Jewelry");
        r.run.input(dn::Input::enter());
        CHECK(!r.run.active() && r.said.find("the selected curves") != std::string::npos);
    }
    {
        Run r;
        r.run.start("NameRing", "Text=I RingSize=US:7 Scale=Jewelry");
        r.run.input(dn::Input::enter());
        CHECK(!r.run.active() && r.count() >= 1);
        CHECK(r.said.find("engraved") != std::string::npos && r.said.find("17.32") != std::string::npos);
        if (r.said.find("engraved") == std::string::npos) std::printf("  NameRing said: %s\n", r.said.c_str());
    }
}

// ---------------------------------------------------------------- nodes

TEST(jewel66f_nodes)
{
    dn::Document doc;
    dn::nodes::Graph g;
    const auto whole = g.add("chain.whole");
    g.setValue(whole, "Length", {Value::number(200)});
    g.setValue(whole, "Clasp", {Value::text("Toggle")});
    const auto clasp = g.add("clasp");
    g.setValue(clasp, "Type", {Value::text("Box")});
    g.setValue(clasp, "Open", {Value::boolean(true)});
    const auto pendant = g.add("name.pendant");
    g.setValue(pendant, "Text", {Value::text("Mia")});
    const auto ring = g.add("name.ring");
    g.setValue(ring, "Join", {Value::boolean(false)});  // the Boolean on a curved band is slow without OCCT
    const auto check = g.add("stroke.check");
    g.setValue(check, "Outlines", {Value::geometry(std::make_shared<ON_ArcCurve>(ON_Circle(ON_xy_plane, 2))),
                                   Value::geometry(std::make_shared<ON_ArcCurve>(ON_Circle(ON_xy_plane, 1.9)))});
    // card 66N-1's chain node with the new kind and outputs.
    const auto chain = g.add("chain");
    g.setValue(chain, "Curve", {Value::geometry(std::make_shared<ON_ArcCurve>(ON_Circle(ON_xy_plane, 1.5)))});
    g.setValue(chain, "Link", {Value::text("Rope")});
    g.setValue(chain, "Wire", {Value::number(0.5)});
    dn::nodes::EvalContext ec;
    ec.model = &doc;
    dn::nodes::Evaluator ev(g);
    ev.runAll(ec);
    auto err = [&](dn::nodes::NodeId n) {
        const auto* s = g.state(n);
        return s ? s->error : std::string("no state");
    };
    auto outs = [&](dn::nodes::NodeId n, size_t i) -> const dn::nodes::Data& { return g.state(n)->outputs[i]; };
    CHECK(err(whole).empty() && outs(whole, 0).size() > 20 && outs(whole, 1).size() >= 4);
    CHECK(err(clasp).empty() && !outs(clasp, 0).empty() && !outs(clasp, 1).empty() && *outs(clasp, 2).front().asNumber() > 0);
    CHECK(err(pendant).empty() && outs(pendant, 0).size() == 1 && outs(pendant, 2).empty() && *outs(pendant, 4).front().asInteger() == 1);
    CHECK(err(ring).empty() && outs(ring, 0).size() == 1);
    if (!err(ring).empty()) std::printf("  name.ring: %s\n", err(ring).c_str());
    // A 0.1 mm ring wall: a stroke far under 0.6.
    CHECK(err(check).empty() && !outs(check, 0).empty());
    // A rope chain of 0.5 mm wire round a 1.5 mm radius: links run into each other, said.
    CHECK(err(chain).empty() && !outs(chain, 3).empty() && *outs(chain, 4).front().asNumber() > 1.5);
}
