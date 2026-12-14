// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66C: the jewelry moves library on the shared executor, and the jewelry materials (JewelryMoves.h). The craft
// moves themselves are in JewelryCraftMoves.cpp.
#include "core/JewelryMoves.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <sstream>

#include "core/FormMoves.h"
#include "core/Jewelry.h"
#include "core/JewelryCraft.h"
#include "core/arch/StyleMoves.h"
#include "core/nodes/Json.h"

namespace dn::jewelry {

namespace moves {

const char* const kPrefix = "jewelry:";

namespace {

// The library in our own words. Sizes in millimetres; shares of the panel (the decorated face) or of the centre stone.
std::vector<Info> makeLibrary()
{
    std::vector<Info> v;
    auto add = [&](const char* name, const char* group, const char* what, const char* whatZh, const char* params, const char* where = "all four",
                   bool craft = false, const char* aliasOf = "") {
        Info i;
        i.name = name, i.group = group, i.what = what, i.whatZh = whatZh, i.params = params, i.where = where, i.craft = craft, i.aliasOf = aliasOf;
        v.push_back(std::move(i));
    };
    // ---- the piece's body (card 66A)
    add("plate", "piece", "A flat plate in the panel's outline, pierced or not; on a band it stands on a hollow gallery.",
        "外轮廓板，可镂空；在戒臂和手镯上下面一圈空心托。",
        "outline round|oval|cushion|octagon|square|stepped|scalloped|bow|whiplash, size 0.4-1.2 of the panel, thickness 0.5-2 mm, "
        "holes none|garland|lace|fret|open, width 0.4-1.2 mm (open rim), keep 0.2-0.6, count 6-12 (fret)");
    add("steps", "piece", "Tiers stacked up, each set in from the one below (stepped outline).", "阶梯层，一层比一层收进。",
        "count 2-5, inset 0.5-1.5 mm, height 0.3-0.8 mm, start 0-3 mm");
    add("table", "piece", "A signet's flat table: a thick plate with a bevelled step round it.", "印章台面：厚板，四周一圈斜台。",
        "outline oval|cushion|octagon|square, length 5-10 mm, width 4-8 mm");
    add("hoop", "piece", "A hoop earring: a ring shank round a small circle, lying in the face.", "耳圈：小圈上的戒臂，平躺在正面。",
        "diameter 8-30 mm, width 1.2-4 mm, thickness 1-2.5 mm, profile D|Round|Flat|Knife", "earrings");
    add("drop", "piece", "A drop: a small stone in a bezel, a jump ring and a pear in a bezel hanging below.", "耳坠：上面一颗包镶小石，跳环，下面挂一颗包镶梨形。",
        "top 2.5-5 mm, size 4-9 mm, length 6-14 mm", "earrings, pendant");
    // ---- stones (card 66A)
    add("centre", "stones", "The centre stone: cut and size, raised on prongs, in a bezel or collet, or set flush.", "主石：切工、大小；爪、包镶、杯镶或平镶。",
        "cut (12 cuts), size 2-12 mm or share 0.2-0.7 of the panel, rise 0.1-0.6 of its width, setting prongs|bezel|collet|flush, prongs 3-8, "
        "prong_shape Round|Claw|..., head basket|none");
    add("side_stones", "stones", "Stones beside the centre, each in its own prongs.", "主石两边的副石，各自爪镶。",
        "ratio 0.4-0.8 of the centre, count 1-3 a side, gap 0.2-0.6 mm, cut");
    add("band_stones", "stones", "Stones round the band in a line, sharing beads or in a channel.", "沿戒臂排一圈石，共用钉或槽镶。",
        "size 1.2-3 mm, gap 0.1-0.3 mm, cover full|half|third, setting shared|channel", "ring, bangle");
    add("calibre", "stones", "Lines of small step-cut stones level in channels.", "槽里成线的阶梯小石，齐平。", "size 0.8-2 mm, where sides|frame|cross");
    add("cluster", "stones", "A ring of stones round the centre, each in its own cup.", "主石周围一圈石，各自杯镶。", "count 6-12, ratio 0.35-0.65, cut");
    // ---- settings
    add("halo", "setting", "A ring of small stones close round the centre on a thin frame, beads between them.", "主石周围一圈小石（光环），小钉之间。",
        "ratio 0.12-0.25 of the centre, gap 0.08-0.2 mm");
    add("basket", "setting", "Rails joining the centre's prongs under the stone, like the hoops of a basket.", "篮式托：爪之间的横梁围成篮子。",
        "rails 1-3, wire 0.35-0.7 mm, low 0.15-0.4, high 0.5-0.85 (of the way from the support to the girdle)", "all four", true);
    add("pierced_gallery", "setting", "An openwork band under the centre stone: a row of trefoil or quatrefoil openings drawn by compass "
        "(batch 47 tracery), with a rail above and below.", "开窗镂空托：主石下一圈圆规画的三叶或四叶窗（第 47 批花窗格），上下各一道边。",
        "foils 3|4, cells 6-16, wire 0.2-0.4 mm, height 0.4-0.9 of the room under the girdle", "all four", true);
    add("hidden_gallery", "setting", "A ring of small stones tucked under the centre's girdle, seen only from the side.", "隐秘托：主石腰下藏一圈小石，侧面才看得见。",
        "size 0.8-1.4 mm, drop 0.15-0.4 of the stone's width below the girdle, tilt 20-50 deg", "all four", true);
    // ---- shank and shoulders
    add("cathedral", "band", "Shoulders that rise from the band in arches up to the head, as a vault meets its keystone.", "教堂肩：戒臂两肩起拱，一直托到戒头下。",
        "angle 25-60 deg (where they leave the band), rise 0.4-1.0 (how high up the head they meet it), wire 0.6-1.4 mm, pairs 1-2 a side",
        "ring, bangle", true);
    add("split", "band", "The band divides into two arms over the top, opening round the head and closing again on the shoulders.",
        "分叉戒臂：戒臂在上半圈分成两股，绕开戒头再合上。", "gap 0.8-4 mm at the top, span 35-80 deg from the top", "ring, bangle", true);
    add("twisted", "band", "The band made of two or three round wires twisted round each other, like a rope.", "扭臂：两三股圆丝绞成绳。",
        "wires 2-3, wire 0.6-1.4 mm, pitch 3-8 mm a turn", "ring, bangle", true);
    add("knife_edge", "band", "The band's outside drawn up to a ridge, a sharp line of light round the finger.", "刀边：戒臂外侧收成一道棱。",
        "height 1.0-1.6 of the band's thickness", "ring, bangle", true);
    add("tapered", "band", "The band narrows (or widens) towards the head.", "渐窄：戒臂向戒头收窄（或放宽）。", "to 0.4-1.6 of the width at the top, thicken 1.0-1.5",
        "ring, bangle", true);
    // ---- edges and surfaces
    add("milgrain", "surface", "A row of tiny beads along an edge (millegrain).", "珠边（米粒边）：边上一排细珠。", "bead 0.25-0.6 mm, where edge|centre|both, rows 1-2");
    add("granules", "surface", "Granulation: tiny gold balls in triangles, rows, a rosette or a field.", "炸珠：小金珠排成三角、成行、玫瑰簇或满铺。",
        "bead 0.35-0.8 mm, pattern triangles|rows|rosette|field, size 0.2-0.5 (rosette), keep 0-0.5");
    add("granulation", "surface", "The same as granules.", "同 granules（炸珠）。", "as granules", "all four", true, "granules");
    add("wire_scrolls", "surface", "Filigree: a double frame wire filled with C-scrolls, rings of them parted by plain wire.", "花丝：双股框丝里填 C 形卷丝，隔圈丝分开。",
        "wire 0.25-0.5 mm, frame double|none");
    add("filigree", "surface", "The same as wire_scrolls.", "同 wire_scrolls（花丝）。", "as wire_scrolls", "all four", true, "wire_scrolls");
    add("domes", "surface", "Repousse: the metal pushed up from behind into domes, leaves or one whole raised face.", "錾刻（锤揲）：从背面顶起的鼓包、叶片或整片鼓面。",
        "pattern flower|single, count 4-10, height 0.3-1.4 mm");
    add("repousse", "surface", "The same as domes.", "同 domes（锤揲）。", "as domes", "all four", true, "domes");
    add("engraving", "surface", "Lines cut into the metal with a graver: foliate scrolls, parallel bright-cut lines or a border.",
        "雕花：刻刀刻进金属的线：卷叶、平行亮线或边线。", "pattern scroll|lines|border, width 0.15-0.45 mm, depth 0.06-0.2 mm, pitch 0.4-1.2 mm (lines)", "all four",
        true);
    add("inlay_lines", "surface", "Fine lines of another metal set level in the face: a key band and cloud scrolls.", "金银错：齐平的细线，回纹带和云纹。",
        "width 0.2-0.4 mm, pattern meander|clouds");
    add("tendrils", "surface", "Whiplash lines: long easy bends ending in tight curls, thick to thin.", "鞭线：长而缓的弯，收在紧卷，前粗后细。",
        "radius 0.35-0.8 mm, count 2-5");
    add("ribbons", "surface", "Rolled ribbons of metal: a bow of two loops, fanned pleats or a scroll.", "卷筒丝带：两圈的蝴蝶结、扇褶或卷轴。",
        "radius 0.8-1.6 mm, pattern bow|fan|both|scroll");
    add("finish", "finish", "A surface finish on the metal: polished, matte, hammered, brushed, sandblast or oxidised (seen in the viewport's "
        "Rendered mode and as a light texture in line drawings).", "表面处理：抛光、哑光、锤纹、拉丝、喷砂、做旧（视窗渲染模式和线稿里都看得见）。",
        "finish polished|matte|hammered|brushed|sandblast|oxidised, parts all|body|decor|settings|shank or role names", "all four", true);
    add("hammered", "finish", "Hammered: the metal covered in small shallow facets from a round-faced hammer.", "锤纹：小而浅的锤印铺满金属面。",
        "parts (as finish), facet 0.8-2.5 mm", "all four", true);
    add("brushed", "finish", "Brushed (satin): fine parallel lines from an abrasive wheel.", "拉丝：砂轮拉出的细平行线。", "parts (as finish), pitch 0.1-0.4 mm",
        "all four", true);
    add("sandblast", "finish", "Sandblasted: an even fine grain with no shine.", "喷砂：均匀细砂面，不反光。", "parts (as finish), grain 0.05-0.3 mm", "all four", true);
    add("oxidised", "finish", "Oxidised (darkened): the metal blackened, the high points rubbed back bright.", "做旧（氧化）：金属发黑，高处擦亮。",
        "parts (as finish), shade 0.3-0.8", "all four", true);
    add("two_tone", "finish", "Two-tone: some parts in a second metal (white heads on a yellow band, a rose decoration).", "双色金：部分零件用另一种金属。",
        "metal 18KW|18KY|18KR|Pt950|Ag925..., parts settings|decor|shank|body or role names", "all four", true);
    // ---- form
    add("organic_cast", "form", "A cast, molten look: irregular swelling nodules melted together, no straight line or repeat.",
        "有机铸造感：不规则的鼓起熔在一起，没有直线和重复。", "count 5-12, height 0.6-2.0 mm, seed", "all four", true);
    add("geometric_stepped", "form", "Faceted tiers of a polygon, each smaller and turned against the one below (a stepped star).",
        "几何阶梯：多边形的层，一层比一层小并转一个角（阶梯星）。", "count 2-5, sides 4|6|8, turn 0-45 deg, height 0.3-0.8 mm", "all four", true);
    add("overlapping", "form", "Thin leaves or discs laid round overlapping one another like shingles.", "交叠：薄叶或圆片一片压一片，像鱼鳞瓦。",
        "count 5-12, shape disc|leaf|square, size 0.25-0.5 of the panel, thickness 0.4-0.8 mm", "all four", true);
    add("woven", "form", "Wires woven over and under each other in a plain weave.", "编织：丝一上一下交织成平纹。", "pitch 1.2-3 mm, wire 0.4-0.9 mm, angle 0-45 deg",
        "all four", true);
    add("twisted_wire", "form", "A rope border: two wires twisted together round the edge (or round the centre).", "绞丝：两股丝绞在一起，绕边一圈（或绕主石）。",
        "wire 0.3-0.7 mm, pitch 1.5-4 mm a turn, where edge|centre|both", "all four", true);
    addStyleMoveInfo(v);  // card 66D
    return v;
}

}  // namespace

const std::vector<Info>& library()
{
    static const std::vector<Info> v = makeLibrary();
    return v;
}

const Info* info(const std::string& name)
{
    for (const Info& i : library())
        if (i.name == name) return &i;
    return nullptr;
}

std::string movesText()
{
    std::ostringstream o;
    o << "Moves a jewelry type's or style's build.moves may use (cards 66A and 66C; sizes in millimetres). Each move: {\"move\", \"on\" "
         "(only these test pieces: ring, pendant, earrings, bangle), its parameters}; they run in order on the shared move executor as "
         "jewelry:<move>, each on the piece the ones before it left (a band move first, then the head, then the decoration). A move that "
         "has nothing to work on (a halo with no centre stone, a band move on a pendant) says so in the piece's notes.\n";
    static const std::vector<std::pair<std::string, std::string>> groups = {{"piece", "The piece's body"},
                                                                            {"stones", "Stones"},
                                                                            {"setting", "Settings"},
                                                                            {"band", "Shank and shoulders"},
                                                                            {"surface", "Edges and surfaces"},
                                                                            {"finish", "Finishes and metals"},
                                                                            {"form", "Form"}};
    for (const auto& [g, title] : groups) {
        o << "\n" << title << ":\n";
        for (const Info& i : library()) {
            if (i.group != g) continue;
            o << "- " << i.name << " (" << i.whatZh << "): " << i.what;
            if (!i.aliasOf.empty()) o << " [another name for " << i.aliasOf << "]";
            o << " Parameters: " << i.params << ". On: " << i.where << ".\n";
        }
    }
    o << "\nFinishes (finish=...):";
    for (const Finish& f : finishes()) o << " " << f.id << " (" << f.nameZh << ": " << f.what << ")";
    o << ".\nMetals (metal=...): data/jewelry/metals.json ids (18KY, 18KW, 18KR, Pt950, Ag925 ...).";
    return o.str();
}

// ---------------------------------------------------------------- on the shared executor

namespace {

// The run's carried state: the piece as the moves before left it, and where they work (the panel, its outline, the
// centre stone ...).
struct CraftState : dn::form::Carried {
    Piece piece;
    craft::Ctx ctx;
};

}  // namespace

void ensureRegistered()
{
    static std::once_flag once;
    std::call_once(once, [] {
        // The architecture's moves first: the shared table grows only here, before any jewelry run holds a move of it.
        dn::arch::moves::ensureRegistered();
        for (const auto& [name, fn] : craft::moveTable()) {
            dn::form::MoveKind k;
            k.op = kPrefix + name;
            const Info* in = info(name);
            k.what = (in ? in->what : std::string("a jewelry move")) + " [jewelry: describe_style kind=jewelry name=moves]";
            k.whatZh = in ? in->whatZh : std::string("首饰手法");
            const craft::MoveFn f = fn;
            const std::string nm = name;
            k.translate = [f, nm](const dn::form::MoveContext& mc) {
                dn::form::MoveExpansion e;
                const auto* cur = dynamic_cast<const CraftState*>(mc.carried.get());
                if (!cur) {
                    e.gap = "a jewelry move works on a piece being made (JewelryStyle, a jewelry type or style's build.moves)";
                    return e;
                }
                auto next = std::make_shared<CraftState>(*cur);
                next->ctx.out = &next->piece;
                next->ctx.notes = &next->piece.notes;
                const size_t parts = next->piece.parts.size(), notes = next->piece.notes.size();
                f(next->ctx, *mc.move);
                const long added = long(next->piece.parts.size()) - long(parts);
                e.summary = nm + ": " + (added >= 0 ? std::to_string(added) + " part(s) added" : std::to_string(-added) + " part(s) replaced");
                for (size_t i = notes; i < next->piece.notes.size(); ++i) e.notes.push_back(next->piece.notes[i]);
                e.carriedAfter = next;
                return e;
            };
            dn::form::registerMove(std::move(k));
        }
    });
}

}  // namespace moves

namespace craft {

bool runOnExecutor(Ctx& c, Piece& out, const std::vector<Json>& ops, std::string& why)
{
    moves::ensureRegistered();
    if (ops.empty()) return true;
    Json list = Json::array();
    for (const Json& op : ops) {
        Json o = op;
        o.set("op", Json::string(std::string(moves::kPrefix) + op.str("move")));
        list.push(o);
    }
    auto st = std::make_shared<moves::CraftState>();
    st->piece = std::move(out);
    st->ctx = c;
    st->ctx.out = &st->piece;
    st->ctx.notes = &st->piece.notes;
    dn::form::RunOptions ro;
    ro.carried = st;
    ro.cancel = c.cancel;
    ro.stepSeconds = 0;  // a piece's moves are quick; the caller's cancel flag stops them
    ro.totalSeconds = 0;
    // The executor wants a shape: a jewelry move works on the carried piece, the shape is only a stand-in.
    static const std::shared_ptr<const ON_Brep> standIn(boxBrep(0, 0, 0, 1, 1, 1).release());
    const dn::form::MovesRun r = dn::form::runMoves(*standIn, list, Json::object(), ro);
    auto fin = std::dynamic_pointer_cast<const moves::CraftState>(r.carried);
    if (!fin) fin = st;
    out = fin->piece;
    c = fin->ctx;
    c.out = &out;
    c.notes = &out.notes;
    for (const auto& s : r.steps) {
        if (s.status == "gap" || s.status == "failed") {
            const std::string mv = s.op.rfind(moves::kPrefix, 0) == 0 ? s.op.substr(std::string(moves::kPrefix).size()) : s.op;
            if (s.why.rfind("no move", 0) == 0) out.notes.push_back("no move \"" + mv + "\" (skipped)");
            else out.notes.push_back(mv + ": " + s.why);
        }
    }
    if (r.cancelled) return why = "cancelled", false;
    if (!r.error.empty()) return why = r.error, false;
    return true;
}

}  // namespace craft

// ---------------------------------------------------------------- materials

namespace moves {

namespace {

ON_Color hexColour(const std::string& s, ON_Color fallback)
{
    if (s.size() != 7 || s[0] != '#') return fallback;
    unsigned v = 0;
    for (size_t i = 1; i < 7; ++i) {
        const char ch = s[i];
        v <<= 4;
        if (ch >= '0' && ch <= '9') v |= unsigned(ch - '0');
        else if (ch >= 'a' && ch <= 'f') v |= unsigned(ch - 'a' + 10);
        else if (ch >= 'A' && ch <= 'F') v |= unsigned(ch - 'A' + 10);
        else return fallback;
    }
    return ON_Color(int((v >> 16) & 255), int((v >> 8) & 255), int(v & 255));
}

std::string lowerOf(std::string s)
{
    for (char& ch : s)
        if (ch >= 'A' && ch <= 'Z') ch = char(ch - 'A' + 'a');
    return s;
}

struct Tables {
    std::map<std::string, ON_Color> metals, gems;  // by lower-case id
    std::map<std::string, std::string> metalNames;
    std::vector<Finish> finishes;
};

const Tables& tables()
{
    static const Tables t = [] {
        Tables t;
        std::string why;
        if (const auto j = dn::json::parse(jewelryTableText("metals"), &why); j && j->isObject()) {
            if (const Json* a = j->get("metals"); a && a->isArray())
                for (const Json& m : a->items) {
                    const std::string id = lowerOf(m.str("id"));
                    t.metals[id] = hexColour(m.str("colour"), ON_Color(200, 200, 198));
                    t.metalNames[id] = m.str("name");
                }
            if (const Json* a = j->get("finishes"); a && a->isArray())
                for (const Json& f : a->items) {
                    Finish x;
                    x.id = f.str("id");
                    x.name = f.str("name");
                    x.nameZh = f.str("name_zh");
                    x.what = f.str("what");
                    x.size = f.num("size", 0);
                    x.shade = f.num("shade", 0);
                    if (!x.id.empty()) t.finishes.push_back(std::move(x));
                }
        }
        if (const auto j = dn::json::parse(jewelryTableText("gem_materials"), &why); j && j->isObject())
            if (const Json* a = j->get("materials"); a && a->isArray())
                for (const Json& m : a->items) t.gems[lowerOf(m.str("id"))] = hexColour(m.str("colour"), ON_Color(170, 190, 215));
        if (t.finishes.empty()) {
            // The table without its finishes (an old user copy): the built-in six.
            for (const char* id : {"polished", "matte", "hammered", "brushed", "sandblast", "oxidised"}) {
                Finish x;
                x.id = x.name = id;
                t.finishes.push_back(x);
            }
        }
        return t;
    }();
    return t;
}

double luma(const ON_Color& c) { return (0.299 * c.Red() + 0.587 * c.Green() + 0.114 * c.Blue()) / 255.0; }

std::string hexOf(const ON_Color& c)
{
    char b[8];
    std::snprintf(b, sizeof b, "#%02x%02x%02x", c.Red(), c.Green(), c.Blue());
    return b;
}

// A colour scaled (towards black or white, hue kept) to this luma.
ON_Color atLuma(const ON_Color& c, double want)
{
    const double l = std::max(luma(c), 1e-3);
    if (l > want) {
        const double k = want / l;
        return ON_Color(int(std::lround(c.Red() * k)), int(std::lround(c.Green() * k)), int(std::lround(c.Blue() * k)));
    }
    const double k = (want - l) / std::max(1 - l, 1e-3);
    auto up = [&](int ch) { return int(std::lround(ch + (255 - ch) * k)); };
    return ON_Color(up(c.Red()), up(c.Green()), up(c.Blue()));
}

}  // namespace

const std::vector<Finish>& finishes() { return tables().finishes; }

const Finish* finish(const std::string& id)
{
    const std::string l = lowerOf(id == "oxidized" ? "oxidised" : id == "satin" ? "brushed" : id);
    for (const Finish& f : finishes())
        if (lowerOf(f.id) == l) return &f;
    return nullptr;
}

ON_Color metalColour(const std::string& id)
{
    const auto& m = tables().metals;
    if (auto it = m.find(lowerOf(id)); it != m.end()) return it->second;
    if (const Density* d = findDensity(metalDensities(), id))
        if (auto it = m.find(lowerOf(d->id)); it != m.end()) return it->second;
    return ON_Color(200, 200, 198);
}

ON_Color gemColour(const std::string& material)
{
    const auto& g = tables().gems;
    if (auto it = g.find(lowerOf(material)); it != g.end()) return it->second;
    return ON_Color(205, 220, 235);
}

namespace {

std::string metalOf(const Part& part, const Piece& piece) { return part.metal.empty() ? piece.metal : part.metal; }

std::string gemMaterialOf(const Part& part)
{
    if (!part.geometry) return "Diamond";
    if (auto g = gemOf(*part.geometry)) return g->spec.material;
    return "Diamond";
}

}  // namespace

ON_Color partColour(const Part& part, const Piece& piece)
{
    if (part.role == "gem") return gemColour(gemMaterialOf(part));
    if (!part.colour.empty()) return hexColour(part.colour, ON_Color(120, 140, 170));  // card 66D: an enamel, a pearl
    ON_Color c = metalColour(metalOf(part, piece));
    if (const Finish* f = finish(part.finish); f && f->shade > 0) {
        const double k = 1 - f->shade;
        c = ON_Color(int(c.Red() * k + 0.5), int(c.Green() * k + 0.5), int(c.Blue() * k + 0.5));
    }
    return c;
}

std::vector<std::pair<std::string, std::string>> partLook(const Part& part, const Piece& piece)
{
    std::vector<std::pair<std::string, std::string>> out;
    if (part.role == "gem") return out;
    if (!part.colour.empty()) {
        // Card 66D: an enamel field or a pearl: its colour, no metal finish.
        out.push_back({"Material", (part.role == "enamel" ? "jewelry enamel " : "jewelry ") + part.colour});
        out.push_back({"Jewelry.Colour", part.colour});
        return out;
    }
    const std::string metal = metalOf(part, piece);
    const auto& names = tables().metalNames;
    const auto it = names.find(lowerOf(metal));
    const std::string metalName = it != names.end() && !it->second.empty() ? it->second : metal;
    const Finish* f = finish(part.finish.empty() ? "polished" : part.finish);
    const std::string fid = f ? f->id : "polished";
    // The name says the finish in the diagram's own words (lineage.json's jewelry_finish) and the metal by its id, so a
    // name such as "Stainless steel" is not read as a building's steel panels.
    out.push_back({"Material", "jewelry finish " + fid + ", " + metal});
    out.push_back({"Jewelry.MetalName", metalName});
    out.push_back({"Material.Pattern", "jewelry_finish/" + fid});
    out.push_back({"Jewelry.Finish", fid});
    out.push_back({"Jewelry.Metal", metal});
    return out;
}

std::string drawingRole(const Part& part, const Piece& piece)
{
    if (part.role != "gem" && !part.colour.empty()) {
        // Card 66D: an enamel field or a pearl in its own colour, at its own lightness (kept between dark and pale so a
        // black enamel reads black and a pearl pale in greyscale).
        const ON_Color col = hexColour(part.colour, ON_Color(120, 140, 170));
        return "tint:" + hexOf(atLuma(col, std::clamp(luma(col), 0.14, 0.82)));
    }
    if (part.role == "gem") {
        // A stone a mid grey-blue (its own hue, at about 0.45 luma): in greyscale it stays a clear step darker than the
        // white and pale grey metal, with its facet lines over it.
        return "tint:" + hexOf(atLuma(gemColour(gemMaterialOf(part)), 0.45));
    }
    if (!part.metal.empty() && lowerOf(part.metal) != lowerOf(piece.metal)) {
        // A second metal: its colour, a step darker than the piece's own metal in greyscale.
        return "tint:" + hexOf(atLuma(metalColour(part.metal), 0.66));
    }
    // A darkened finish (oxidised): a dark grey with a little of the metal's hue. A light one (matte, brushed) keeps the
    // metal's white: its texture says it.
    if (const Finish* f = finish(part.finish); f && f->shade >= 0.3) {
        const ON_Color m = metalColour(metalOf(part, piece));
        const ON_Color grey((m.Red() + 2 * 128) / 3, (m.Green() + 2 * 128) / 3, (m.Blue() + 2 * 128) / 3);
        return "tint:" + hexOf(atLuma(grey, 0.4));
    }
    return {};
}

std::string drawingMaterial(const Part& part)
{
    if (part.role == "gem" || part.finish.empty()) return {};
    const Finish* f = finish(part.finish);
    return f ? "pattern:jewelry_finish/" + f->id : std::string();
}

}  // namespace moves

}  // namespace dn::jewelry
