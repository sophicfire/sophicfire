// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 64C (docs/commands/batch64_music_space.md, "64C 映射节点"): the music-to-space mapping nodes (core/MusicMap.h,
// core/nodes/KindsMusicMap.cpp). Every score here is written in this file as MusicXML text, and the opening bars of Bach's
// C major prelude (BWV 846, public domain) are encoded from its notes as card 64A's test does. No downloaded file.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "core/Document.h"
#include "core/Music.h"
#include "core/MusicMap.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeKinds.h"
#include "opennurbs.h"
#include "testing.h"

using namespace dn::nodes;
namespace mm = dn::music::map;

namespace {

namespace fs = std::filesystem;

bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) < tol; }

fs::path scratch(const char* name)
{
    const fs::path d = fs::temp_directory_path() / "dnurbs_music_64c";
    fs::create_directories(d);
    return d / name;
}

void writeFile(const fs::path& p, const std::string& bytes)
{
    std::ofstream f(p, std::ios::binary);
    f.write(bytes.data(), std::streamsize(bytes.size()));
}

std::set<std::string>& ran()
{
    static std::set<std::string> r;
    return r;
}

// Two voices, 4/4, two bars (divisions 2: an eighth is 1).
//   voice 1: C5 q (dynamics 50) | rest q | E5 q (100) | rest e | G5 e (140)  ||  rest h | C6 h
//   voice 2: C3 whole                                                         ||  rest h | G3 h
// Rests: voice 1 at [1,2), [3,3.5), [4,6); voice 2 at [4,6).
const char* kTwoBars = R"(<?xml version="1.0"?><score-partwise version="4.0"><part-list><score-part id="P1"><part-name>Piano</part-name></score-part></part-list>
<part id="P1"><measure number="1"><attributes><divisions>2</divisions><key><fifths>0</fifths></key><time><beats>4</beats><beat-type>4</beat-type></time></attributes>
<note dynamics="50"><pitch><step>C</step><octave>5</octave></pitch><duration>2</duration><voice>1</voice></note>
<note><rest/><duration>2</duration><voice>1</voice></note>
<note dynamics="100"><pitch><step>E</step><octave>5</octave></pitch><duration>2</duration><voice>1</voice></note>
<note><rest/><duration>1</duration><voice>1</voice></note>
<note dynamics="140"><pitch><step>G</step><octave>5</octave></pitch><duration>1</duration><voice>1</voice></note>
<backup><duration>8</duration></backup>
<note><pitch><step>C</step><octave>3</octave></pitch><duration>8</duration><voice>2</voice></note>
</measure><measure number="2">
<note><rest/><duration>4</duration><voice>1</voice></note>
<note><pitch><step>C</step><octave>6</octave></pitch><duration>4</duration><voice>1</voice></note>
<backup><duration>8</duration></backup>
<note><rest/><duration>4</duration><voice>2</voice></note>
<note><pitch><step>G</step><octave>3</octave></pitch><duration>4</duration><voice>2</voice></note>
</measure></part></score-partwise>)";

// Eight quarter notes, C4 up the C major scale to C5, 4/4.
std::string scaleXml()
{
    const char* steps[8] = {"C", "D", "E", "F", "G", "A", "B", "C"};
    std::string x = R"(<?xml version="1.0"?><score-partwise version="4.0"><part-list><score-part id="P1"><part-name>Line</part-name></score-part></part-list><part id="P1">)";
    for (int b = 0; b < 2; ++b) {
        x += "<measure number=\"" + std::to_string(b + 1) + "\">";
        if (b == 0) x += "<attributes><divisions>1</divisions><time><beats>4</beats><beat-type>4</beat-type></time></attributes>";
        for (int k = 0; k < 4; ++k) {
            const int i = b * 4 + k;
            x += std::string("<note><pitch><step>") + steps[i] + "</step><octave>" + (i == 7 ? "5" : "4") + "</octave></pitch><duration>1</duration><voice>1</voice></note>";
        }
        x += "</measure>";
    }
    return x + "</part></score-partwise>";
}

// Bach, Prelude in C major BWV 846 (public domain), bars 1-4, encoded from its notes as card 64A's test does: each half
// bar one chord broken as sixteenths; voice 1 an eighth rest then the top three notes twice, voice 5 the lowest note held
// a half, voice 6 the second note after a sixteenth rest, tied over.
std::string bwv846Xml()
{
    const int chords[4][5] = {{60, 64, 67, 72, 76}, {60, 62, 69, 74, 77}, {59, 62, 67, 74, 77}, {60, 64, 67, 72, 76}};
    auto pitchXml = [](int midi) {
        static const char* const names[] = {"C", "C", "D", "D", "E", "F", "F", "G", "G", "A", "A", "B"};
        static const int alters[] = {0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0};
        std::string s = "<pitch><step>" + std::string(names[midi % 12]) + "</step>";
        if (alters[midi % 12]) s += "<alter>1</alter>";
        return s + "<octave>" + std::to_string(midi / 12 - 1) + "</octave></pitch>";
    };
    auto note = [&](int midi, int dur, int voice, const char* extra = "") {
        return "<note>" + pitchXml(midi) + "<duration>" + std::to_string(dur) + "</duration>" + extra + "<voice>" + std::to_string(voice) + "</voice></note>";
    };
    auto rest = [](int dur, int voice) { return "<note><rest/><duration>" + std::to_string(dur) + "</duration><voice>" + std::to_string(voice) + "</voice></note>"; };
    std::string xml = R"(<?xml version="1.0"?><score-partwise version="4.0"><part-list><score-part id="P1"><part-name>Clavier</part-name></score-part></part-list><part id="P1">)";
    for (int b = 0; b < 4; ++b) {
        const int* c = chords[b];
        xml += "<measure number=\"" + std::to_string(b + 1) + "\">";
        if (b == 0) xml += "<attributes><divisions>4</divisions><key><fifths>0</fifths></key><time><beats>4</beats><beat-type>4</beat-type></time></attributes><sound tempo=\"66\"/>";
        for (int half = 0; half < 2; ++half) {
            xml += rest(2, 1);
            for (int k = 0; k < 2; ++k) xml += note(c[2], 1, 1) + note(c[3], 1, 1) + note(c[4], 1, 1);
            xml += "<backup><duration>8</duration></backup>" + note(c[0], 8, 5);
            xml += "<backup><duration>8</duration></backup>" + rest(1, 6) + note(c[1], 3, 6, "<tie type=\"start\"/>") + note(c[1], 4, 6, "<tie type=\"stop\"/>");
        }
        xml += "</measure>";
    }
    return xml + "</part></score-partwise>";
}

// A small graph runner: nodes by name, values set, outputs read.
struct G {
    Graph g;
    std::map<std::string, NodeId> ids;
    dn::Document doc;
    EvalContext ctx;
    std::unique_ptr<Evaluator> ev;
    G() { ctx.model = &doc; }
    NodeId add(const std::string& name, const std::string& kind)
    {
        const NodeId id = g.add(kind);
        CHECK(id != 0);
        ids[name] = id;
        ran().insert(kind);
        return id;
    }
    void set(const std::string& name, const char* port, const Value& v) { g.setValue(ids[name], port, Data{v}); }
    bool link(const std::string& a, const char* out, const std::string& b, const char* in) { return g.connect(ids[a], out, ids[b], in); }
    void run()
    {
        if (!ev) ev = std::make_unique<Evaluator>(g);
        ev->runAll(ctx);
    }
    const NodeState* state(const std::string& name) { return g.state(ids[name]); }
    std::string error(const std::string& name)
    {
        const NodeState* s = state(name);
        return s ? s->error : "no state";
    }
    const Data& out(const std::string& name, const char* port)
    {
        static const Data none;
        const NodeKind* k = g.kindOf(ids[name]);
        const NodeState* s = g.state(ids[name]);
        const int o = k ? k->outputIndex(port) : -1;
        if (s && !s->error.empty()) std::printf("    %s: %s\n", name.c_str(), s->error.c_str());
        return s && o >= 0 && size_t(o) < s->outputs.size() ? s->outputs[size_t(o)] : none;
    }
    // A score read from text through Read Music (by File).
    void read(const std::string& name, const std::string& xml, const char* file)
    {
        const fs::path p = scratch(file);
        writeFile(p, xml);
        add(name, "music.read");
        set(name, "File", Value::text(p.string()));
    }
};

ON_BoundingBox boxOf(const Value& v, const ON_Plane* plane = nullptr)
{
    ON_BoundingBox b;
    const auto* g = v.asGeometry();
    if (!g || !*g) return b;
    if (plane) {
        ON_Xform to;
        to.ChangeBasis(ON_Plane::World_xy, *plane);
        std::unique_ptr<ON_Geometry> copy((*g)->Duplicate());
        if (copy && copy->Transform(to)) b = copy->BoundingBox();
    } else {
        (*g)->GetTightBoundingBox(b);
    }
    return b;
}

double detailNumber(const Value& v, const char* name)
{
    const auto a = attr::attributesOf(v);
    const attr::Column* c = a ? a->find(name) : nullptr;
    return c && c->size() ? c->numberAt(0) : -12345;
}

std::string detailText(const Value& v, const char* name)
{
    const auto a = attr::attributesOf(v);
    const attr::Column* c = a ? a->find(name) : nullptr;
    return c && c->type == attr::AType::Text && !c->txt.empty() ? c->txt[0] : std::string();
}

const ON_Plane kFront(ON_3dPoint(0, 0, 0), ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1));  // not from openNURBS' statics (their order)

}  // namespace

// 4/4 two bars → 8 bays; 3/4 → 3 a bar; 6/8 → 2 a bar (pulse) or 6 (beat); the downbeat and secondary accent widths.
TEST(music_64c_1_bars_to_bays)
{
    G t;
    t.read("r", kTwoBars, "two_bars.musicxml");
    t.add("b", "music.map_bays");
    CHECK(t.link("r", "Bars", "b", "Bars"));
    t.run();
    CHECK(t.error("b").empty());
    CHECK(t.out("b", "Bays").size() == 8 && *t.out("b", "Count")[0].asInteger() == 8);
    // Equal bays a beat wide; columns at all 9 bay lines, the bar lines (0, 4, 8 beats) marked.
    const Data& widths = t.out("b", "Widths");
    bool equal = widths.size() == 8;
    for (const Value& w : widths) equal = equal && near(*w.asNumber(), 1000);
    CHECK(equal);
    const Data& cols = t.out("b", "Columns");
    CHECK(cols.size() == 9);
    int barLines = 0;
    for (const Value& c : cols)
        if (detailNumber(c, "bar_line") == 1) {
            const ON_BoundingBox bb = boxOf(c);
            barLines += near(bb.m_min.x, 0) || near(bb.m_min.x, 4000) || near(bb.m_min.x, 8000);
        }
    CHECK(barLines == 3);
    // The bays lie in the front plane, Height tall.
    const ON_BoundingBox b0 = boxOf(t.out("b", "Bays")[0]);
    CHECK(near(b0.m_min.x, 0) && near(b0.m_max.x, 1000) && near(b0.m_max.z, 4000) && near(b0.m_min.y, 0) && near(b0.m_max.y, 0));
    // Accents: 4/4 downbeat 1.5, secondary (beat 3) 1.25: 1.5 1 1.25 1 a bar.
    t.set("b", "Downbeat", Value::number(1.5));
    t.set("b", "Secondary", Value::number(1.25));
    t.run();
    const double want44[4] = {1500, 1000, 1250, 1000};
    bool accents = t.out("b", "Widths").size() == 8;
    for (size_t i = 0; i < t.out("b", "Widths").size() && accents; ++i) accents = near(*t.out("b", "Widths")[i].asNumber(), want44[i % 4]);
    CHECK(accents);
    // 3/4: three bays a bar, no secondary accent; 6/8: two felt beats (pulse), six written ones (beat).
    G m;
    m.add("b", "music.map_bays");
    m.set("b", "Meter", Value::text("3/4*2"));
    m.set("b", "Downbeat", Value::number(1.5));
    m.set("b", "Secondary", Value::number(1.25));
    m.run();
    CHECK(m.out("b", "Bays").size() == 6);
    const double want34[3] = {1500, 1000, 1000};
    bool three = m.out("b", "Widths").size() == 6;
    for (size_t i = 0; i < m.out("b", "Widths").size() && three; ++i) three = near(*m.out("b", "Widths")[i].asNumber(), want34[i % 3]);
    CHECK(three);
    m.set("b", "Meter", Value::text("6/8*2"));
    m.run();
    CHECK(m.out("b", "Bays").size() == 4 && near(*m.out("b", "Widths")[1].asNumber(), 1500 * 1.25));  // 1.5 beats × secondary
    m.set("b", "Group", Value::text("beat"));
    m.run();
    CHECK(m.out("b", "Bays").size() == 12);
    m.set("b", "Group", Value::text("bar"));
    m.set("b", "Meter", Value::text("4/4*2, 3/4"));
    m.run();
    CHECK(m.out("b", "Bays").size() == 3);
    // The core: bays in a bar and the accents.
    CHECK(mm::baysInBar(4, 4, mm::BayGroup::Pulse) == 4 && mm::baysInBar(3, 4, mm::BayGroup::Pulse) == 3 && mm::baysInBar(6, 8, mm::BayGroup::Pulse) == 2 &&
          mm::baysInBar(9, 8, mm::BayGroup::Pulse) == 3 && mm::baysInBar(12, 8, mm::BayGroup::Pulse) == 4 && mm::baysInBar(5, 4, mm::BayGroup::Pulse) == 5);
    CHECK(mm::secondaryAccent(2, 4) && !mm::secondaryAccent(1, 3) && !mm::secondaryAccent(2, 3) && mm::secondaryAccent(1, 2) && mm::secondaryAccent(2, 4));
    // A bad meter is said plainly.
    m.set("b", "Meter", Value::text("4-4"));
    m.run();
    CHECK(m.error("b").find("does not read as a time signature") != std::string::npos);
}

// The rests fall exactly where the openings are.
TEST(music_64c_2_rests_are_openings)
{
    G t;
    t.read("r", kTwoBars, "rests.musicxml");
    t.add("v", "music.map_solid_void");
    CHECK(t.link("r", "Events", "v", "Events"));
    t.run();
    CHECK(t.error("v").empty());
    // The rests from the score itself.
    dn::music::Score s;
    std::string why;
    CHECK(dn::music::readMusicXml(kTwoBars, s, why));
    std::vector<const dn::music::Event*> rests;
    for (const auto& e : s.events)
        if (e.rest()) rests.push_back(&e);
    CHECK(rests.size() == 4);
    const Data& ops = t.out("v", "Openings");
    CHECK(ops.size() == 4 && *t.out("v", "Count")[0].asInteger() == 4);
    // Every rest has one opening spanning exactly its time (Beat Length 1000, from the plane's origin), in its voice's band
    // (voice 1 the upper band, voice 2 the lower: band 3000, margin 1000, opening 0.6 of the band, centred).
    int matched = 0;
    for (const auto* r : rests) {
        for (const Value& o : ops) {
            const ON_BoundingBox b = boxOf(o, &kFront);
            if (!near(b.m_min.x, r->start * 1000) || !near(b.m_max.x, (r->start + r->duration) * 1000)) continue;
            const double mid = r->voice == 1 ? 1000 + 3000 + 1500 : 1000 + 1500;
            if (near(0.5 * (b.m_min.y + b.m_max.y), mid) && near(b.m_max.y - b.m_min.y, 1800) && detailNumber(o, "voice") == r->voice) ++matched;
        }
    }
    CHECK(matched == 4);
    if (matched != 4)
        for (const Value& o : ops) {
            const ON_BoundingBox b = boxOf(o, &kFront);
            std::printf("    opening x %g..%g y %g..%g voice %g\n", b.m_min.x, b.m_max.x, b.m_min.y, b.m_max.y, detailNumber(o, "voice"));
        }
    // The wall is one solid with the four openings through it.
    const Data& wall = t.out("v", "Wall");
    const auto* wb = wall.size() == 1 && wall[0].asGeometry() ? ON_Brep::Cast(wall[0].asGeometry()->get()) : nullptr;
    CHECK(wb && wb->IsSolid() && wb->IsValid());
    if (wb) {
        int innerLoops = 0;
        for (int f = 0; f < wb->m_F.Count(); ++f) innerLoops += wb->m_F[f].m_li.Count() - 1;
        CHECK(innerLoops == 8);  // both faces of the wall, four holes each
        ON_BoundingBox bb = wb->BoundingBox();
        CHECK(near(bb.m_min.x, -1000) && near(bb.m_max.x, 9000) && near(bb.m_max.z, 8000) && near(bb.m_max.y - bb.m_min.y, 300));
    }
    // Solids: the notes (mass and gap), 6.
    CHECK(t.out("v", "Solids").size() == 6);
    // Starts and lengths in beats.
    std::vector<double> starts;
    for (const Value& v : t.out("v", "Starts")) starts.push_back(*v.asNumber());
    std::sort(starts.begin(), starts.end());
    CHECK(starts.size() == 4 && near(starts[0], 1) && near(starts[1], 3) && near(starts[2], 4) && near(starts[3], 4));
    // A mullion narrows each opening, centred on its rest.
    t.set("v", "Mullion", Value::number(100));
    t.run();
    bool centred = t.out("v", "Openings").size() == 4;
    for (const Value& o : t.out("v", "Openings")) {
        const ON_BoundingBox b = boxOf(o, &kFront);
        const double st = detailNumber(o, "start"), len = detailNumber(o, "length");
        centred = centred && near(0.5 * (b.m_min.x + b.m_max.x), (st + 0.5 * len) * 1000) && near(b.m_max.x - b.m_min.x, len * 1000 - 100);
    }
    CHECK(centred);
    // Voids notes, rows by pitch: an opening a note, set by its pitch (the highest the highest).
    t.set("v", "Mullion", Value::number(0));
    t.set("v", "Voids", Value::text("notes"));
    t.set("v", "Rows", Value::text("pitch"));
    t.run();
    CHECK(t.error("v").empty() && t.out("v", "Openings").size() == 6);
    double topY = -1, topPitch = -1;
    for (const Value& o : t.out("v", "Openings")) {
        const ON_BoundingBox b = boxOf(o, &kFront);
        if (b.m_max.y > topY) topY = b.m_max.y, topPitch = detailNumber(o, "pitch");
    }
    CHECK(topPitch == 84);
    // Rows pitch with rests as voids is refused plainly.
    t.set("v", "Voids", Value::text("rests"));
    t.run();
    CHECK(t.error("v").find("a rest has no pitch") != std::string::npos);
    // The core: touching rests merge into one opening; Merge off keeps them apart.
    std::vector<mm::Ev> ev(3);
    ev[0].start = 0, ev[0].duration = 1, ev[0].pitch = -1;
    ev[1].start = 1, ev[1].duration = 0.5, ev[1].pitch = -1;
    ev[2].start = 1.5, ev[2].duration = 1, ev[2].pitch = 60;
    mm::VoidSpec vs;
    CHECK(mm::openings(ev, {0, 0, 0}, vs).size() == 1 && near(mm::openings(ev, {0, 0, 0}, vs)[0].length, 1.5));
    vs.merge = false;
    CHECK(mm::openings(ev, {0, 0, 0}, vs).size() == 2);
}

// The highest note maps to the highest mass.
TEST(music_64c_3_pitch_to_height)
{
    G t;
    t.read("r", kTwoBars, "pitch.musicxml");
    t.add("p", "music.map_pitch");
    CHECK(t.link("r", "Events", "p", "Events"));
    t.run();
    CHECK(t.error("p").empty());
    const Data& masses = t.out("p", "Masses");
    const Data& sizes = t.out("p", "Sizes");
    CHECK(masses.size() == 6 && sizes.size() == 6);
    size_t highest = 0, tallest = 0;
    double hp = -1, hz = -1;
    for (size_t i = 0; i < masses.size(); ++i) {
        const ON_BoundingBox b = boxOf(masses[i]);
        if (detailNumber(masses[i], "pitch") > hp) hp = detailNumber(masses[i], "pitch"), highest = i;
        if (b.m_max.z > hz) hz = b.m_max.z, tallest = i;
        // Each mass as long as its note, standing on the plane, its size the mapped one.
        const double st = detailNumber(masses[i], "start"), d = detailNumber(masses[i], "duration");
        CHECK(near(b.m_min.x, st * 1000) && near(b.m_max.x, (st + d) * 1000) && near(b.m_min.z, 0) && near(b.m_max.z, *sizes[i].asNumber()));
    }
    CHECK(highest == tallest && hp == 84 && near(hz, 12000));
    // The lowest note (C3) the lowest mass, Min Size.
    double lz = 1e9, lp = 0;
    for (const Value& m : masses)
        if (boxOf(m).m_max.z < lz) lz = boxOf(m).m_max.z, lp = detailNumber(m, "pitch");
    CHECK(lp == 48 && near(lz, 1000));
    // Depth instead: across the plane (y), the highest note the deepest.
    t.set("p", "Direction", Value::text("across"));
    t.run();
    double dy = -1, dp = -1;
    for (const Value& m : t.out("p", "Masses"))
        if (boxOf(m).m_max.y > dy) dy = boxOf(m).m_max.y, dp = detailNumber(m, "pitch");
    CHECK(dp == 84 && near(dy, 12000));
    // A fixed range: Low 60, High 72: C3 clamps to Min Size, C5 and above to Max Size.
    t.set("p", "Direction", Value::text("normal"));
    t.set("p", "Low", Value::integer(60));
    t.set("p", "High", Value::integer(72));
    t.run();
    int atMax = 0;
    for (const Value& m : t.out("p", "Masses")) atMax += detailNumber(m, "pitch") >= 72 && near(boxOf(m).m_max.z, 12000);
    CHECK(atMax == 4);
}

// Switching the mapping changes the result without reading the score again.
TEST(music_64c_4_switch_mapping_without_rereading)
{
    G t;
    const fs::path p = scratch("switch.musicxml");
    writeFile(p, scaleXml());
    t.add("r", "music.read");
    t.set("r", "File", Value::text(p.string()));
    t.add("l", "music.map_time");
    t.add("p", "music.map_pitch");
    CHECK(t.link("r", "Events", "l", "Events") && t.link("l", "Events", "p", "Events"));
    t.run();
    CHECK(t.error("l").empty() && t.error("p").empty());
    const unsigned readRev = t.state("r")->revision;
    auto tops = [&] {
        std::vector<ON_3dPoint> v;
        for (const Value& x : t.out("p", "Tops")) v.push_back(*x.asPoint());
        return v;
    };
    const auto line = tops();
    CHECK(line.size() == 8 && near(line[3].x, 3500) && near(line[3].y, 0));
    // The file is gone: reading it again would fail.
    fs::remove(p);
    t.set("l", "Layout", Value::text("circle"));
    t.run();
    CHECK(t.error("r").empty() && t.state("r")->revision == readRev);
    const auto circle = tops();
    CHECK(circle.size() == 8 && !near(circle[3].x, line[3].x));
    // Another mapping on the same events: pitch to depth, a new size range; still not read again.
    t.set("p", "Max Size", Value::number(20000));
    t.run();
    double maxZ = 0;
    for (const auto& q : tops()) maxZ = std::max(maxZ, q.z);
    CHECK(near(maxZ, 20000) && t.state("r")->revision == readRev && t.error("r").empty());
    // And a different mapping kind from the same Read Music node: rests to openings (none in a scale).
    t.add("v", "music.map_solid_void");
    CHECK(t.link("r", "Events", "v", "Events"));
    t.run();
    CHECK(t.error("v").empty() && t.out("v", "Openings").empty() && t.state("r")->revision == readRev);
}

// Spiral and circle layouts place events at the right angles and radii; the grid a bar a row.
TEST(music_64c_5_layouts)
{
    G t;
    t.read("r", scaleXml(), "layout.musicxml");
    t.add("l", "music.map_time");
    CHECK(t.link("r", "Events", "l", "Events"));
    t.set("l", "Layout", Value::text("circle"));
    t.set("l", "Beats Per Turn", Value::number(8));
    t.run();
    CHECK(t.error("l").empty());
    auto points = [&] {
        std::vector<ON_3dPoint> v;
        const auto* g = t.out("l", "Events").empty() ? nullptr : t.out("l", "Events")[0].asGeometry();
        const auto* c = g ? ON_PointCloud::Cast(attr::bareGeometry(*g).get()) : nullptr;
        for (int i = 0; c && i < c->m_P.Count(); ++i) v.push_back(c->m_P[i]);
        return v;
    };
    auto column = [&](const char* name) {
        const auto* g = t.out("l", "Events").empty() ? nullptr : t.out("l", "Events")[0].asGeometry();
        const auto a = g ? attr::attributesOf(*g) : nullptr;
        return a ? a->find(name) : nullptr;
    };
    // Circle: event k (start k beats) at 90° + 45°·k, radius 5000.
    auto pts = points();
    bool circle = pts.size() == 8;
    for (size_t k = 0; k < pts.size(); ++k) {
        const double a = (90 + 45.0 * double(k)) * ON_PI / 180;
        circle = circle && near(pts[k].x, 5000 * std::cos(a)) && near(pts[k].y, 5000 * std::sin(a)) && near(pts[k].z, 0);
        circle = circle && near(column("angle")->num[k], 90 + 45.0 * double(k)) && near(column("radius")->num[k], 5000);
    }
    CHECK(circle);
    // Clockwise, starting at 0°: 0, -45, -90 ...
    t.set("l", "Clockwise", Value::boolean(true));
    t.set("l", "Start Angle", Value::number(0));
    t.run();
    pts = points();
    bool cw = pts.size() == 8;
    for (size_t k = 0; k < pts.size(); ++k) {
        const double a = -45.0 * double(k) * ON_PI / 180;
        cw = cw && near(pts[k].x, 5000 * std::cos(a)) && near(pts[k].y, 5000 * std::sin(a));
    }
    CHECK(cw);
    // Beats Per Turn 0: the circle holds the whole piece (8 beats).
    t.set("l", "Clockwise", Value::boolean(false));
    t.set("l", "Beats Per Turn", Value::number(0));
    t.run();
    CHECK(near(column("angle")->num[2], 90.0));  // Start Angle 0 now: beat 2 of 8 a quarter turn on
    // Spiral, 4 beats a turn, 1000 gained a turn: radius 5000 + 250·k, angle 90° + 90°·k.
    t.set("l", "Layout", Value::text("spiral"));
    t.set("l", "Beats Per Turn", Value::number(4));
    t.set("l", "Growth", Value::number(1000));
    t.set("l", "Start Angle", Value::number(90));
    t.run();
    pts = points();
    bool spiral = pts.size() == 8;
    for (size_t k = 0; k < pts.size(); ++k) {
        const double a = (90 + 90.0 * double(k)) * ON_PI / 180, r = 5000 + 250.0 * double(k);
        spiral = spiral && near(pts[k].x, r * std::cos(a)) && near(pts[k].y, r * std::sin(a)) && near(column("radius")->num[k], r);
    }
    CHECK(spiral);
    // The tangent turns with the way round (perpendicular to the radius on a circle, leaning out on a spiral).
    const ON_3dVector t0 = column("tangent")->vec[0];
    CHECK(t0.x < 0 && t0.y > 0);  // at the top going anticlockwise, leaning outwards
    // Rise: each note lifted by its pitch above the lowest (C4..C5: 0..12 semitones).
    t.set("l", "Rise", Value::number(100));
    t.run();
    pts = points();
    CHECK(pts.size() == 8 && near(pts[0].z, 0) && near(pts[7].z, 1200));
    // Grid: a bar a row, rows Row Spacing apart down the plane's y.
    t.set("l", "Layout", Value::text("grid"));
    t.set("l", "Rise", Value::number(0));
    t.run();
    pts = points();
    CHECK(pts.size() == 8 && near(pts[1].x, 1000) && near(pts[1].y, 0) && near(pts[5].x, 1000) && near(pts[5].y, -2000) && column("row")->ints[5] == 1);
    CHECK(t.out("l", "Path").size() == 2 && t.out("l", "Bar Points").size() == 2);
    // Grid, 2 beats a row: four rows.
    t.set("l", "Beats Per Row", Value::number(2));
    t.run();
    CHECK(column("row")->ints[7] == 3 && near(points()[7].x, 1000));
    // Along a curve: an arc, the piece fitted to it (Beat Length 0).
    t.set("l", "Layout", Value::text("curve"));
    t.set("l", "Beat Length", Value::number(0));
    auto arc = std::make_shared<ON_ArcCurve>(ON_Arc(ON_Circle(ON_xy_plane, 8000), ON_PI));
    t.g.setValue(t.ids["l"], "Curve", Data{Value::geometry(arc)});
    t.run();
    pts = points();
    CHECK(t.error("l").empty() && pts.size() == 8);
    if (pts.size() == 8) {
        // Event k at k/8 of the half circle's length: angle π·k/8.
        bool onArc = true;
        for (size_t k = 0; k < 8; ++k) onArc = onArc && near(pts[k].x, 8000 * std::cos(ON_PI * double(k) / 8), 1e-3) && near(pts[k].y, 8000 * std::sin(ON_PI * double(k) / 8), 1e-3);
        CHECK(onArc);
    }
    // The core, directly.
    mm::LayoutSpec s;
    s.layout = mm::Layout::Spiral;
    s.beatsPerTurn = 8;
    s.growth = 800;
    s.radius = 1000;
    mm::Ev e;
    e.start = 12;  // a turn and a half
    const mm::Place pl = mm::place(s, e);
    CHECK(near(pl.radius, 1000 + 800 * 1.5) && near(pl.angle, 90 + 540));
    // Unknown layout is said plainly.
    t.set("l", "Layout", Value::text("zigzag"));
    t.run();
    CHECK(t.error("l").find("Layout is line, curve, spiral, circle or grid") != std::string::npos);
}

// Motif transforms: inversion = mirror, retrograde = reverse, augmentation = scale.
TEST(music_64c_6_motif_transforms)
{
    G t;
    t.add("m", "music.map_motif");
    // An asymmetric base shape: (0,0) → (3,0) → (3,1); box x 0..3, y 0..1.
    ON_Polyline base;
    base.Append(ON_3dPoint(0, 0, 0));
    base.Append(ON_3dPoint(3, 0, 0));
    base.Append(ON_3dPoint(3, 1, 0));
    t.g.setValue(t.ids["m"], "Shape", Data{Value::geometry(std::make_shared<ON_PolylineCurve>(base))});
    t.set("m", "Occurrences", Value::text("0 4 identity\n4 4 inversion\n8 4 retrograde\n12 8 augmentation\n20 4 retrograde-inversion\n24 2 diminution\n28 4 transposition 0 5"));
    t.set("m", "Beat Length", Value::number(1));
    t.set("m", "Pitch Step", Value::number(0.1));
    t.run();
    CHECK(t.error("m").empty());
    auto shapes = [&]() -> const Data& { return t.out("m", "Shapes"); };
    CHECK(shapes().size() == 7 && *t.out("m", "Count")[0].asInteger() == 7);
    auto corners = [&](size_t i) {
        std::vector<ON_3dPoint> v;
        const auto* g = i < shapes().size() ? shapes()[i].asGeometry() : nullptr;
        const auto* c = g ? ON_PolylineCurve::Cast(attr::bareGeometry(*g).get()) : nullptr;
        for (int k = 0; c && k < c->PointCount(); ++k) v.push_back(c->m_pline[k]);
        return v;
    };
    auto is = [&](size_t i, std::vector<std::array<double, 3>> want) {
        const auto got = corners(i);
        bool ok = got.size() == want.size();
        for (size_t k = 0; ok && k < got.size(); ++k) ok = near(got[k].x, want[k][0]) && near(got[k].y, want[k][1]) && near(got[k].z, want[k][2]);
        if (!ok) {
            std::printf("    occurrence %zu:", i + 1);
            for (const auto& p : got) std::printf(" (%g,%g)", p.x, p.y);
            std::printf("\n");
        }
        return ok;
    };
    CHECK(is(0, {{0, 0, 0}, {3, 0, 0}, {3, 1, 0}}));             // identity at beat 0
    CHECK(is(1, {{4, 1, 0}, {7, 1, 0}, {7, 0, 0}}));             // inversion: upside down, at beat 4
    CHECK(is(2, {{11, 0, 0}, {8, 0, 0}, {8, 1, 0}}));            // retrograde: back to front, at beat 8
    CHECK(is(3, {{12, -0.5, 0}, {18, -0.5, 0}, {18, 1.5, 0}}));  // augmentation: twice (8 beats over 4), from its left middle
    CHECK(is(4, {{23, 1, 0}, {20, 1, 0}, {20, 0, 0}}));          // retrograde-inversion: both
    CHECK(is(5, {{24, 0.25, 0}, {25.5, 0.25, 0}, {25.5, 0.75, 0}}));  // diminution: half (2 beats over 4)
    CHECK(is(6, {{28, 0.5, 0}, {31, 0.5, 0}, {31, 1.5, 0}}));    // transposition: 5 semitones up
    CHECK(near(*t.out("m", "Factor")[3].asNumber(), 2) && near(*t.out("m", "Factor")[5].asNumber(), 0.5));
    CHECK(detailText(shapes()[1], "relation") == "inversion" && near(detailNumber(shapes()[3], "factor"), 2));
    // The same as JSON, and as points carrying start / length / relation (64B's motif table): the same shapes.
    t.set("m", "Occurrences", Value::text(R"([{"start":4,"length":4,"relation":"inversion"},{"start":12,"length":4,"relation":"augmentation","factor":3}])"));
    t.run();
    CHECK(t.error("m").empty() && shapes().size() == 2);
    CHECK(is(0, {{4, 1, 0}, {7, 1, 0}, {7, 0, 0}}));
    CHECK(is(1, {{12, -1, 0}, {21, -1, 0}, {21, 2, 0}}));  // factor 3 as written
    {
        auto cloud = std::make_shared<ON_PointCloud>();
        cloud->m_P.Append(ON_3dPoint(8, 0, 0));
        auto a = std::make_shared<attr::Attributes>();
        const Value st = Value::number(8), len = Value::number(4), rel = Value::text("retrograde");
        a->columns = {attr::makeColumn("start", attr::Domain::Point, attr::AType::Number, 1, &st), attr::makeColumn("length", attr::Domain::Point, attr::AType::Number, 1, &len),
                      attr::makeColumn("relation", attr::Domain::Point, attr::AType::Text, 1, &rel)};
        t.g.setValue(t.ids["m"], "Occurrences", Data{Value::geometry(attr::withAttributes(attr::GeomPtr(cloud), a))});
        t.run();
        CHECK(t.error("m").empty() && shapes().size() == 1 && is(0, {{11, 0, 0}, {8, 0, 0}, {8, 1, 0}}));
    }
    // A relation it does not know is said plainly.
    t.set("m", "Occurrences", Value::text("0 4 sideways"));
    t.run();
    CHECK(t.error("m").find("is not a motif relation") != std::string::npos);
    // Into tracery (card 47): the transformed motifs cut by a frame into bars.
    t.set("m", "Occurrences", Value::text("0 4 identity; 4 4 inversion; 8 4 retrograde"));
    t.set("m", "Beat Length", Value::number(40));
    t.set("m", "Pitch Step", Value::number(4));
    ON_Polyline big;
    big.Append(ON_3dPoint(0, 0, 0));
    big.Append(ON_3dPoint(90, 0, 0));
    big.Append(ON_3dPoint(90, 30, 0));
    big.Append(ON_3dPoint(30, 30, 0));
    t.g.setValue(t.ids["m"], "Shape", Data{Value::geometry(std::make_shared<ON_PolylineCurve>(big))});
    t.add("cut", "tracery.cut");
    CHECK(t.link("m", "Shapes", "cut", "Curves"));
    ON_Polyline frame;
    for (auto p : {ON_3dPoint(-20, -20, 0), ON_3dPoint(470, -20, 0), ON_3dPoint(470, 50, 0), ON_3dPoint(-20, 50, 0), ON_3dPoint(-20, -20, 0)}) frame.Append(p);
    t.g.setValue(t.ids["cut"], "Boundary", Data{Value::geometry(std::make_shared<ON_PolylineCurve>(frame))});
    t.run();
    CHECK(t.error("m").empty() && t.error("cut").empty() && !t.out("cut", "Bars").empty());
}

// The form sequence gives one zone per section, in order; its masses feed Building Rules (card 45C).
TEST(music_64c_7_form_sequence)
{
    G t;
    t.add("f", "music.map_form");
    t.set("f", "Sections", Value::text("A 0 16\nB 16 16\nC 32 16\nA' 48 8"));
    t.run();
    CHECK(t.error("f").empty());
    const Data& zones = t.out("f", "Zones");
    const Data& roles = t.out("f", "Roles");
    CHECK(zones.size() == 4 && t.out("f", "Masses").size() == 4 && *t.out("f", "Count")[0].asInteger() == 4);
    const char* want[4] = {"entrance", "development", "climax", "return"};  // B and C as long: the later is the climax
    bool order = roles.size() == 4;
    for (size_t i = 0; i < roles.size() && order; ++i) order = *roles[i].asText() == want[i];
    CHECK(order);
    // In order along x, each its section's length (Beat Length 1000), Gap 1000 between; widths and heights by role.
    const double x0[4] = {0, 17000, 34000, 51000}, len[4] = {16000, 16000, 16000, 8000}, wf[4] = {0.6, 1, 1.4, 0.8}, hf[4] = {0.6, 1, 2, 0.7};
    bool placed = zones.size() == 4;
    for (size_t i = 0; i < zones.size() && placed; ++i) {
        const ON_BoundingBox z = boxOf(zones[i]);
        const ON_BoundingBox m = boxOf(t.out("f", "Masses")[i]);
        placed = near(z.m_min.x, x0[i]) && near(z.m_max.x, x0[i] + len[i]) && near(z.m_max.y - z.m_min.y, 6000 * wf[i]) && near(m.m_max.z, 4000 * hf[i]) &&
                 detailNumber(zones[i], "index") == double(i + 1) && detailText(zones[i], "role") == want[i];
    }
    CHECK(placed);
    CHECK(*t.out("f", "Labels")[3].asText() == "A'");
    // Roles given are kept; the events' density picks the climax when none is given.
    t.set("f", "Sections", Value::text("A 0 4; B 4 4; C 8 4 development; D 12 4"));
    t.read("r", scaleXml(), "form.musicxml");  // eight quarters in beats 0-8: A and B equally dense, C and D empty
    CHECK(t.link("r", "Events", "f", "Events"));
    t.run();
    CHECK(t.out("f", "Roles").size() == 4 && *t.out("f", "Roles")[1].asText() == "climax" && *t.out("f", "Roles")[2].asText() == "development");
    // JSON sections, out of order: sorted by start.
    t.set("f", "Sections", Value::text(R"([{"label":"B","start":8,"length":8},{"label":"A","start":0,"length":8,"role":"entrance"}])"));
    t.run();
    CHECK(t.out("f", "Labels").size() == 2 && *t.out("f", "Labels")[0].asText() == "A" && *t.out("f", "Roles")[1].asText() == "return");
    // Along a path: the zones follow it in order.
    t.set("f", "Sections", Value::text("A 0 8; B 8 8; C 8 8; D 24 8"));
    auto arc = std::make_shared<ON_ArcCurve>(ON_Arc(ON_Circle(ON_xy_plane, 20000), ON_PI));
    t.g.setValue(t.ids["f"], "Path", Data{Value::geometry(arc)});
    t.run();
    CHECK(t.error("f").empty() && t.out("f", "Zones").size() == 4);
    bool onPath = t.out("f", "Zones").size() == 4;
    double lastAngle = -1;
    for (const Value& z : t.out("f", "Zones")) {
        const ON_3dPoint c = boxOf(z).Center();
        const double ang = std::atan2(c.y, c.x);
        onPath = onPath && ang > lastAngle && std::abs(std::hypot(c.x, c.y) - 20000) < 2000;
        lastAngle = ang;
    }
    CHECK(onPath);
    // A plan sequence into Building Rules: the masses become buildings (the climax the tallest).
    G b;
    b.add("f", "music.map_form");
    b.set("f", "Sections", Value::text("A 0 16\nB 16 16\nC 32 16\nA' 48 8"));
    b.set("f", "Height", Value::number(9000));
    b.add("bld", "arch.building");
    CHECK(b.link("f", "Masses", "bld", "Masses"));
    b.run();
    CHECK(b.error("f").empty() && b.error("bld").empty());
    CHECK(!b.out("bld", "Slabs").empty() && !b.out("bld", "Walls").empty());
    const Data& heights = b.out("bld", "Heights");
    CHECK(heights.size() == 4);
    if (heights.size() == 4) CHECK(*heights[2].asNumber() > *heights[0].asNumber() && *heights[2].asNumber() > *heights[3].asNumber());
    // Sections it cannot read are said plainly.
    t.set("f", "Sections", Value::text("A zero 16"));
    t.run();
    CHECK(t.error("f").find("label start length") != std::string::npos);
    t.set("f", "Sections", Value::text("A 0 16 finale"));
    t.run();
    CHECK(t.error("f").find("is not a role") != std::string::npos);
}

// Density to spacing, velocity to thickness, voices to layers, intervals to ratios.
TEST(music_64c_8_density_velocity_voices_ratios)
{
    G t;
    t.read("r", kTwoBars, "dvr.musicxml");
    t.add("d", "music.map_density");
    t.add("vel", "music.map_velocity");
    t.add("voice", "music.map_voice");
    t.add("ratio", "music.map_ratio");
    for (const char* n : {"d", "vel", "voice", "ratio"}) CHECK(t.link("r", "Events", n, "Events"));
    CHECK(t.link("r", "Bars", "d", "Bars"));
    t.run();
    // Density: bar 1 has 4 notes (1 a beat), bar 2 two (0.5 a beat): bar 1 close (Min Spacing), bar 2 open (Max).
    CHECK(t.error("d").empty());
    const Data& sp = t.out("d", "Spacing");
    const Data& dens = t.out("d", "Density");
    CHECK(sp.size() == 2 && dens.size() == 2 && near(*dens[0].asNumber(), 1) && near(*dens[1].asNumber(), 0.5));
    // Card 64E: whole counts that keep the spacing inside 150..900 (26 members, 153.8; 5 members, 800), not rounded past it.
    if (sp.size() == 2) CHECK(near(*sp[0].asNumber(), 4000.0 / 26) && near(*sp[1].asNumber(), 4000.0 / 5) && *sp[0].asNumber() < *sp[1].asNumber());
    CHECK(*t.out("d", "Count")[0].asInteger() == 26 + 5 && t.out("d", "Members").size() == 31);
    t.set("d", "Dense Is", Value::text("open"));
    t.run();
    CHECK(*t.out("d", "Spacing")[0].asNumber() > *t.out("d", "Spacing")[1].asNumber());
    // Velocity: G5 (dynamics 140 → 126) the thickest and furthest out, C5 (50 → 45) the thinnest.
    CHECK(t.error("vel").empty() && t.out("vel", "Plates").size() == 6);
    double maxT = 0, maxV = 0, minT = 1e9, minV = 0;
    for (const Value& p : t.out("vel", "Plates")) {
        const double th = detailNumber(p, "thickness");
        if (th > maxT) maxT = th, maxV = detailNumber(p, "velocity");
        if (th < minT) minT = th, minV = detailNumber(p, "velocity");
        const ON_BoundingBox b = boxOf(p);
        CHECK(near(b.m_max.z - b.m_min.z, th) && near(b.m_max.y - b.m_min.y, detailNumber(p, "overhang")));
    }
    CHECK(near(maxT, 400) && maxV == 126 && near(minT, 50) && minV == 45);
    // Voices: two layers, the higher voice first (y 0), the bass Spacing behind (y 2000).
    CHECK(t.error("voice").empty() && *t.out("voice", "Layers")[0].asInteger() == 2 && t.out("voice", "Planes").size() == 2);
    {
        const auto* g = t.out("voice", "Events")[0].asGeometry();
        const auto* c = ON_PointCloud::Cast(attr::bareGeometry(*g).get());
        const auto a = attr::attributesOf(*g);
        bool layered = c && a && a->find("layer") && a->find("voice") && a->find("tangent");
        for (int i = 0; layered && i < c->m_P.Count(); ++i) {
            const int voice = int(a->find("voice")->numberAt(size_t(i)));
            layered = a->find("layer")->ints[size_t(i)] == voice - 1 && near(c->m_P[i].y, (voice - 1) * 2000) &&
                      near(c->m_P[i].x, a->find("start")->num[size_t(i)] * 1000);
        }
        CHECK(layered);
    }
    // ... and a mass a note on each layer: Voices to Layers into Pitch to Size.
    t.add("pm", "music.map_pitch");
    CHECK(t.link("voice", "Events", "pm", "Events"));
    t.run();
    int behind = 0;
    for (const Value& m : t.out("pm", "Masses")) behind += detailNumber(m, "voice") == 2 && near(boxOf(m).Center().y, 2000);
    CHECK(behind == 2);
    // Ratios: melodic 72→76 (5:4), 76→79 (6:5), 79→84 (4:3), 48→55 (3:2); the proportion systems know 4:3 and 3:2.
    CHECK(t.error("ratio").empty());
    std::set<std::string> names;
    for (const Value& v : t.out("ratio", "Ratios")) names.insert(*v.asText());
    CHECK(names == std::set<std::string>({"5:4", "6:5", "4:3", "3:2"}));
    CHECK(*t.out("ratio", "Systems")[0].asText() == "3:4, 2:3");
    CHECK(t.out("ratio", "Rectangles").size() == 3 && t.out("ratio", "Widths").size() == 4);
    // The fifth's rectangle reads as 2:3 in Proportion Analysis (card 48B).
    t.set("ratio", "Top", Value::integer(4));
    t.add("pa", "proportion.analyze");
    CHECK(t.link("ratio", "Rectangles", "pa", "Parts"));
    t.set("pa", "Systems", Value::text("whole"));
    t.set("pa", "Trials", Value::integer(20));
    t.run();
    CHECK(t.error("pa").empty());
    bool fifth = false;
    for (const Value& r : t.out("pa", "Relations")) fifth = fifth || r.asText()->find("2:3") != std::string::npos;
    CHECK(fifth);
    // The core's ratios.
    int p = 0, q = 0;
    mm::justRatio(7, true, p, q);
    CHECK(p == 3 && q == 2);
    mm::justRatio(19, true, p, q);
    CHECK(p == 3 && q == 2);
    mm::justRatio(19, false, p, q);
    CHECK(p == 3 && q == 1);
    mm::justRatio(12, true, p, q);
    CHECK(p == 2 && q == 1);
}

// BWV 846 bars 1-4 as a facade: 16 bays, an opening at every rest, in an even rhythm.
TEST(music_64c_9_bwv846_facade)
{
    G t;
    t.read("r", bwv846Xml(), "bwv846.musicxml");
    t.add("b", "music.map_bays");
    t.add("v", "music.map_solid_void");
    CHECK(t.link("r", "Bars", "b", "Bars") && t.link("r", "Events", "v", "Events"));
    t.set("v", "Mullion", Value::number(0));
    t.run();
    CHECK(t.error("b").empty() && t.error("v").empty());
    CHECK(t.out("b", "Bays").size() == 16);
    const Data& ops = t.out("v", "Openings");
    CHECK(ops.size() == 16);
    // Voice 1's eighth rests and voice 6's sixteenth rests, at every half bar (every 2 beats), in the top and bottom bands.
    std::map<int, std::vector<std::pair<double, double>>> byVoice;
    for (const Value& o : ops) byVoice[int(detailNumber(o, "voice"))].push_back({detailNumber(o, "start"), detailNumber(o, "length")});
    CHECK(byVoice.size() == 2 && byVoice[1].size() == 8 && byVoice[6].size() == 8);
    bool even = true;
    for (int v : {1, 6})
        for (size_t k = 0; k < byVoice[v].size(); ++k) even = even && near(byVoice[v][k].first, 2.0 * double(k)) && near(byVoice[v][k].second, v == 1 ? 0.5 : 0.25);
    CHECK(even);
    // Voice 5's held notes leave the middle band whole.
    for (const Value& o : ops) CHECK(detailNumber(o, "row") != 1);
}

// Every mapping kind has its description, its words, and was run above.
TEST(music_64c_z_coverage)
{
    int count = 0;
    for (const NodeKind& k : nodeKinds()) {
        if (k.key.rfind("music.map_", 0) != 0) continue;
        ++count;
        CHECK(k.category == "Music" && k.group == "Map");
        if (kindDescription(k.key).empty()) std::printf("  no description for %s\n", k.key.c_str());
        CHECK(!kindDescription(k.key).empty());
        if (!ran().count(k.key)) std::printf("  not tested: %s\n", k.key.c_str());
        CHECK(ran().count(k.key));
    }
    CHECK(count == 10);
}
