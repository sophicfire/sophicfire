// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 74J (docs/commands/batch74_design_moves_library.md "74J"): the design flow after the 74C ops. The programme's use
// reaches the building (a memorial, a gallery wing, a market: no homes' balconies); domes only on a monument or a mosque
// and never on an open building or a light roof; a style the flow chose gives way when it would wall in a light or
// ground signature (column forest, open sides, roof plane, wavy roof, site elements), said; a programme first tries the
// moves whose cases are its type (the entries' own situations): the kindergarten and the chapel a roof lantern, the
// memorial a pool, path or sunken ring, the market open sides, the park pavilion open sides and a light roof, the
// terminal and the station hall a column forest.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/ToolsFiles.h"
#include "core/arch/DesignFlow.h"
#include "core/arch/DesignMoves.h"
#include "core/arch/DesignMovesApply.h"
#include "core/arch/MassRoles.h"
#include "opennurbs.h"
#include "testing.h"

namespace dm = dn::arch::design_moves;
namespace df = dn::arch::design_flow;

namespace {

bool textHas(const std::string& t, const std::string& part) { return t.find(part) != std::string::npos; }

std::string lowerOf(std::string s)
{
    for (char& c : s) c = char(std::tolower((unsigned char)c));
    return s;
}

df::Given given(const char* say, double w = 0, double d = 0, double h = 0, int storeys = 0)
{
    df::Given g;
    g.say = say;
    g.width = w, g.depth = d, g.height = h, g.storeys = storeys;
    return g;
}

// The flow as intent op=design runs it: read, style, moves, the style giving way.
struct Flow {
    df::Brief b;
    df::StyleChoice s;
    df::Choice c;
    std::vector<std::string> ids() const
    {
        std::vector<std::string> o;
        for (const auto& p : c.moves) o.push_back(p.id);
        return o;
    }
    bool has(const std::string& id) const
    {
        const auto v = ids();
        return std::find(v.begin(), v.end(), id) != v.end();
    }
};

Flow flow(const df::Given& g)
{
    Flow f;
    const auto t0 = std::chrono::steady_clock::now();
    f.b = df::read(g);
    f.s = df::chooseStyle(g, f.b);
    f.c = df::chooseMoves(g, f.b, f.s.id, 1);
    if (f.c.why.empty()) df::styleForMoves(g, f.b, f.s, f.c, 1);
    std::string ids;
    for (const auto& id : f.ids()) ids += id + " ";
    std::printf("    %-44s use %-11s style %-26s moves %s(%.1f s)\n", g.say.c_str(), f.b.function.c_str(), f.s.id.c_str(), ids.c_str(),
                std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    if (const size_t at = f.s.why.find(" passed over"); at != std::string::npos) std::printf("      (%s)\n", f.s.why.substr(f.s.why.rfind("; ", at) + 2, 240).c_str());
    return f;
}

bool isDome(const std::string& id) { return id == "central-dome" || id == "freestanding-dome"; }

// A document in metres with a box, the box tagged.
struct Model {
    dn::Document doc;
    dn::CommandRunner runner{doc};
    dn::CommandFilePlayer player{runner};
    Model()
    {
        doc.setUnits(ON::LengthUnitSystem::Meters);
        doc.setAbsoluteTolerance(0.001);
        runner.onFinished([this](const std::string&) { player.commandEnded(true); });
        runner.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    dn::ObjectId box(const std::string& line, const std::vector<std::string>& tags)
    {
        player.play(dn::commandFileLines(line), "test");
        const dn::ObjectId id = doc.objects().back().id;
        if (!tags.empty()) doc.setObjectTags(id, tags);
        return id;
    }
    // the objects made whose name says balcony
    int balconies(const std::vector<dn::ObjectId>& made) const
    {
        int n = 0;
        for (auto id : made)
            if (const auto* o = doc.find(id); o && textHas(lowerOf(o->name), "balcon")) ++n;
        return n;
    }
};

}  // namespace

// Card 74J-1: the programme sets the building's use (Building Rules' function), the words over the programme: a factory
// turned gallery is public; a hotel and a guesthouse are homes; a market retail; an office tower office.
TEST(design74j_programme_sets_the_use)
{
    const std::pair<const char*, const char*> kUse[] = {
        {"a quiet memorial hall for a flood", "public"}, {"树林里的小教堂", "public"},       {"老厂房改成美术馆", "public"},
        {"an old factory converted into a gallery", "public"}, {"a covered market on a town square", "retail"},
        {"a kindergarten in a quiet neighbourhood", "public"}, {"一百米长的航站楼", "public"}, {"a pavilion in a city park", "public"},
        {"a resort hotel by the beach", "residential"},        {"河边的小民宿", "residential"}, {"a 24-storey office tower in the city centre", "office"},
        {"创意园区里的小办公楼", "office"},                     {"70 年代板楼改造", "residential"}, {"an old warehouse", ""},
    };
    for (const auto& [say, use] : kUse) {
        const df::Brief b = df::read(given(say));
        std::printf("    %-44s %s -> %s\n", say, b.what.c_str(), b.function.c_str());
        CHECK(b.function == use);
        if (*use) CHECK(textHas(df::readingText(b, {"neutral", "x"}, {}), std::string("use ") + use));
    }
    // a use said on a mass: the tag function:<word> or Arch.Function (a wrong word is none)
    namespace rl = dn::arch::roles;
    CHECK(rl::functionOf({"function:public"}, {}) == "public");
    CHECK(rl::functionOf({"Function:Museum"}, {}) == "public");
    CHECK(rl::functionOf({}, {{"Arch.Function", "retail"}}) == "retail");
    CHECK(rl::functionOf({"function:castle"}, {}).empty());
    CHECK(rl::functionOf({"existing"}, {}).empty());
}

// Card 74J-1: a mass tagged with a public use is built without homes' balconies, by apply_move and by ArchStyle; the
// same mass untagged (Building Rules' homes) has them.
TEST(design74j_public_use_has_no_balconies)
{
    auto applied = [](const std::vector<std::string>& tags) {
        Model m;
        const dn::ObjectId mass = m.box("Box 0,0,0 30,12,0 12", tags);
        dm::ApplyArgs a;
        a.id = "reflecting-pool", a.target = mass, a.seed = 1;
        m.doc.beginUndo("[AI] apply_move");
        const dm::Applied r = m.doc.find(mass) ? dm::apply(m.doc, a) : dm::Applied();
        m.doc.endUndo();
        CHECK(r.ok);
        return m.balconies(r.made);
    };
    const int homes = applied({}), pub = applied({"function:public"}), retail = applied({"function:retail"});
    std::printf("    apply_move on a 30 x 12 x 12 m box: balconies %d as homes, %d public, %d retail\n", homes, pub, retail);
    CHECK(homes > 0);
    CHECK(pub == 0);
    CHECK(retail == 0);
    // ArchStyle reads the tag too
    auto styled = [](const std::vector<std::string>& tags) {
        Model m;
        m.box("Box 0,0,0 30,12,0 12", tags);
        const size_t before = m.doc.objects().size();
        m.player.play(dn::commandFileLines("SelAll\nArchStyle Style=neutral"), "test");
        std::vector<dn::ObjectId> made;
        for (size_t i = before; i < m.doc.objects().size(); ++i) made.push_back(m.doc.objects()[i].id);
        return std::make_pair(int(made.size()), m.balconies(made));
    };
    const auto [n0, b0] = styled({});
    const auto [n1, b1] = styled({"function:public"});
    std::printf("    ArchStyle: %d objects, %d balconies as homes; %d objects, %d balconies public\n", n0, b0, n1, b1);
    CHECK(n0 > 0 && n1 > 0);
    CHECK(b0 > 0 && b1 == 0);
}

// Card 74J-2: domes only on a monument's programme or a mosque, never with open sides or a light roof; a park pavilion
// gets none.
TEST(design74j_domes_where_they_belong)
{
    for (const char* say : {"a pavilion in a city park", "a pavilion in a city park with a dome", "公园里的小亭子", "a covered market on a town square with a dome",
                            "寒冷北方村子里的社区中心"}) {
        const Flow f = flow(given(say));
        for (const auto& id : f.ids()) CHECK(!isDome(id));
    }
    // a monument may take one, but not over open sides or a thin roof
    for (const char* say : {"a memorial hall with a dome", "a memorial pavilion with a dome, open on every side", "a museum under a great dome"}) {
        const Flow f = flow(given(say));
        const bool dome = std::any_of(f.c.moves.begin(), f.c.moves.end(), [](const df::Pick& p) { return isDome(p.id); });
        const bool open = f.has("open-sides") || f.has("thin-roof-on-slim-columns") || f.has("tilted-roof-plane") || f.has("wavy-roof");
        CHECK(!(dome && open));
    }
    // a mosque may take a dome (its words ask for one)
    const Flow mosque = flow(given("a mosque with a dome"));
    CHECK(mosque.b.typeWords.find("mosque") != std::string::npos);
    bool passedAsMonument = false;
    for (const auto& p : mosque.c.passed) passedAsMonument = passedAsMonument || (textHas(p, "dome") && textHas(p, "a monument's move"));
    CHECK(!passedAsMonument);
}

// Card 74J-3: the column forest, open sides, a roof plane or a pool are not walled in by a style the flow chose: a style
// with thick walls, a courtyard or terraces gives way (said), a given style stays (its clash said).
TEST(design74j_style_gives_way_to_the_signature)
{
    const df::Pick forest{"flared-columns", "ready", "mass", "", {}, ""};
    const std::string why = df::styleHides("zhang-ke", {forest});
    std::printf("    zhang-ke against flared-columns: %s\n", why.c_str());
    CHECK(textHas(why, "would wall in flared-columns"));
    CHECK(df::styleHides("neutral", {forest}).empty());
    CHECK(df::styleHides("zhang-ke", {df::Pick{"slits-of-light", "ready", "wall", "", {}, ""}}).empty());  // not a light signature
    // the terminal and the station hall: the column forest, and the style is not one that walls it in
    for (const char* say : {"一百米长的航站楼", "a large metro station hall"}) {
        const Flow f = flow(given(say));
        CHECK(f.has("flared-columns"));
        CHECK(df::builtHides(f.s.id, f.c.moves, f.b, 1).empty());  // card 74K: as built
        if (f.s.id != "neutral") CHECK(textHas(f.s.why, "find_styles"));
        std::printf("      style why: %s\n", f.s.why.substr(0, 260).c_str());
    }
    // the flow's own choice gives way, said
    {
        df::Given g = given("一百米长的航站楼");
        df::Brief b = df::read(g);
        df::StyleChoice s{"zhang-ke", "find_styles \"x\": written for a long hall"};
        df::Choice c = df::chooseMoves(g, b, s.id, 1);
        bool forestIn = false;
        for (const auto& p : c.moves) forestIn = forestIn || p.id == "flared-columns";
        if (forestIn && !df::builtHides("zhang-ke", c.moves, b, 1).empty()) {  // card 74K: when the building as built hides it
            CHECK(df::styleForMoves(g, b, s, c, 1));
            CHECK(s.id != "zhang-ke" && textHas(s.why, "zhang-ke passed over"));
        }
    }
    // a given style stays, its clash said
    {
        df::Given g = given("一百米长的航站楼");
        g.style = "zhang-ke";
        const df::Brief b = df::read(g);
        df::StyleChoice s = df::chooseStyle(g, b);
        df::Choice c = df::chooseMoves(g, b, s.id, 1);
        df::Choice keep = c;
        CHECK(!df::styleForMoves(g, b, s, c, 1));
        CHECK(s.id == "zhang-ke");
        if (!df::builtHides("zhang-ke", keep.moves, b, 1).empty()) CHECK(textHas(c.note, "may hide the signature"));
    }
}

// Card 74J-4 and 5: a programme takes the moves its cases are: the kindergarten and the chapel a roof lantern, the
// memorial a pool, path or ring, the market open sides, the park pavilion open sides with a light roof, the terminal
// and the station hall a column forest; said why.
TEST(design74j_programmes_take_their_signatures)
{
    // card 74K: the kindergarten keeps its style and picks by the words (74I's folded roof), no pool from "quiet"
    const Flow kg = flow(given("a kindergarten in a quiet neighbourhood", 30, 16, 7, 2));
    CHECK(!kg.has("reflecting-pool"));
    const Flow chapel = flow(given("树林里的小教堂", 16, 9, 8, 1));
    CHECK(chapel.has("roof-lantern"));
    const Flow memorial = flow(given("a quiet memorial hall for a flood", 30, 30, 6, 1));
    CHECK(memorial.has("reflecting-pool") || memorial.has("procession-path") || memorial.has("sunken-ring"));
    const Flow market = flow(given("a covered market on a town square", 40, 24, 8, 1));
    CHECK(market.has("open-sides"));
    // card 74K: the park pavilion picks by the words as in 74I (74J's open sides under a tilted roof read as a house)
    const Flow park = flow(given("a pavilion in a city park", 14, 9, 4.5, 1));
    CHECK(!park.c.moves.empty());
    CHECK(flow(given("一百米长的航站楼", 100, 36, 14, 2)).has("flared-columns"));  // the eval's size
    CHECK(flow(given("a large metro station hall")).has("flared-columns"));
    // the first move says it is the programme's
    CHECK(!chapel.c.moves.empty() && textHas(chapel.c.moves.front().why, "its cases are"));
}

// DNURBS_74J_PROBE="<brief>|<style>|<id>,<id>": one trial of those moves on the brief's box (no checks).
TEST(design74j_probe)
{
    const char* p = std::getenv("DNURBS_74J_PROBE");
    if (!p) return;
    const std::string s = p;
    const size_t a = s.find('|'), b = s.find('|', a + 1);
    const df::Given g = given(s.substr(0, a).c_str());
    df::Brief br = df::read(g);
    if (const char* fn = std::getenv("DNURBS_74J_FUNCTION")) br.function = fn;
    std::vector<std::string> ids;
    for (size_t at = b + 1, e; at < s.size(); at = e + 1) {
        e = s.find(',', at);
        if (e == std::string::npos) e = s.size();
        ids.push_back(s.substr(at, e - at));
    }
    const df::Trial t = df::trial(ids, br, s.substr(a + 1, b - a - 1), 1, true);
    std::printf("    %s use %s, %.1f m, %d pieces, why %s\n", br.what.c_str(), br.function.c_str(), t.height, t.pieces, t.why.c_str());
    for (const auto& [id, bad] : t.failing)
        for (const auto& x : bad) std::printf("      %s: %s\n", id.c_str(), x.c_str());
}

// Card 74J (after 74C8): no facade move stacked onto a building taken below grade (the metro entrance: no ring of
// pivoting slats round the stair hole), nor, for a programme led by its type, onto a ground or roof signature.
TEST(design74j_no_facade_on_a_ground_signature)
{
    auto facade = [](const std::string& slot) { return slot == "skin" || slot == "wall" || slot == "materials" || slot == "elements"; };
    for (const char* say : {"地铁站出入口", "a metro entrance on a street corner"}) {
        const Flow f = flow(given(say, 12, 6, 4, 1));
        bool under = false;
        for (const auto& p : f.c.moves) under = under || p.id == "entrance-hole-canopy" || p.id == "sunken-hall";
        CHECK(under);
        for (const auto& p : f.c.moves) CHECK(!facade(p.slot));
    }
    for (const char* say : {"a quiet memorial hall for a flood", "树林里的小教堂"}) {
        const Flow f = flow(given(say));
        CHECK(!f.c.moves.empty());
        if (!f.c.moves.empty() && (f.c.moves.front().slot == "site" || f.c.moves.front().slot == "roof"))
            for (const auto& p : f.c.moves) CHECK(!facade(p.slot));
    }
}
