// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 65G: an architectural style as an AI client asks for it (ArchStyleLookup.h).
#include "core/arch/ArchStyleLookup.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <regex>
#include <set>
#include <sstream>

#include "core/FormStyle.h"
#include "core/arch/ArchStyle.h"
#include "core/arch/ArchTypology.h"
#include "core/arch/StyleMoves.h"

namespace dn::arch::lookup {

namespace st = dn::arch::style;
namespace mv = dn::arch::moves;

namespace {

std::string lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

bool ascii(const std::string& s)
{
    return std::all_of(s.begin(), s.end(), [](char c) { return (unsigned char)c < 0x80; });
}

// Lower case, with dashes, underscores and punctuation as spaces; the ASCII words of it.
std::vector<std::string> words(const std::string& s)
{
    std::vector<std::string> out;
    std::string cur;
    for (char c : lower(s)) {
        const unsigned char u = (unsigned char)c;
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || u >= 0x80) {
            cur += c;
        } else if (!cur.empty()) {
            out.push_back(cur), cur.clear();
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

bool sameWord(const std::string& a, const std::string& b)
{
    if (a == b) return true;
    auto plural = [](const std::string& x, const std::string& y) {  // y is x's plural ("slit" "slits", "box" "boxes")
        return (y.size() == x.size() + 1 && y.back() == 's' && y.compare(0, x.size(), x) == 0) ||
               (y.size() == x.size() + 2 && y.compare(y.size() - 2, 2, "es") == 0 && y.compare(0, x.size(), x) == 0);
    };
    return plural(a, b) || plural(b, a);
}

// Other words people use for a move (besides its id and Chinese name).
const std::map<std::string, std::vector<std::string>>& otherNames()
{
    static const std::map<std::string, std::vector<std::string>> m = {
        {"stick_lattice", {"fine stick lattice", "fine stick", "fine sticks", "lattice", "slat screen", "timber slats", "shutters", "swing open panels", "格栅", "细杆", "木格栅", "百叶屏", "可开合门扇"}},
        {"louvres", {"louver", "louvre", "brise soleil", "sun shading", "sunshade", "百叶", "遮阳"}},
        {"light_slits", {"slit", "slit of light", "light slot", "光缝"}},
        {"wall_plates", {"wall plate", "walls running past", "free standing wall", "墙片"}},
        {"deep_openings", {"deep window", "deep reveal", "thick wall", "深窗", "厚墙"}},
        {"big_holes", {"round hole", "big hole", "circular opening", "圆洞", "大洞"}},
        {"undulating_wall", {"undulating", "wavy wall", "起伏墙", "波浪墙"}},
        {"long_window", {"ribbon window", "strip window", "带形窗", "长窗"}},
        {"scattered_openings", {"scattered windows", "random windows", "散窗", "大小不一的洞"}},
        {"gable_walls", {"horse head wall", "fire gable", "stepped gable", "马头墙", "封火山墙", "锅耳墙"}},
        {"perforated_panels", {"perforated", "穿孔"}},
        {"double_skin", {"double facade", "second skin", "双层幕墙"}},
        {"brick_bond", {"brickwork", "brick pattern", "花砌", "砌法"}},
        {"tile_wall", {"recycled tile", "瓦片墙"}},
        {"vertical_ribs", {"ribs", "fins", "竖肋"}},
        {"layered_courses", {"layered stone", "stacked stone", "叠层"}},
        {"formwork_grid", {"formwork", "tie holes", "board marked", "模板分格", "拉杆孔"}},
        {"floor_ledges", {"floor ledge", "slab edges", "continuous balconies", "horizontal bands", "楼板挑檐", "通长阳台", "水平阳台带"}},
        // Card 73A (docs/案例笔记/手法索引.md: effect, situation, problem)
        {"recess_loggia", {"loggia", "recessed balcony", "recessed loggia", "cut in balcony", "凹阳台", "凹口阳台", "挖阳台"}},
        {"awnings", {"awning", "awnings", "sun blind", "sunblind", "colourful awnings", "colorful awnings", "colour family", "color family", "residents change the facade",
                     "遮阳篷", "彩色遮阳", "彩色遮阳篷", "色卡", "一栋一个色系", "住户参与立面", "老旧板楼改造"}},
        {"folded_roof", {"折屋顶", "折板屋顶"}},
        {"deep_eaves", {"overhanging eaves", "出檐"}},
        {"thin_roof_slab", {"thin roof", "roof plate", "floating roof", "薄屋顶", "薄平板"}},
        {"sawtooth_roof", {"saw tooth", "north light", "锯齿"}},
        // card 74C6
        {"roof_plane", {"roof plane", "tilted roof", "shed roof plane", "blade roof", "sagging roof", "dished roof", "butterfly roof", "flared eave", "flared brim",
                        "floating roof", "单坡大屋面", "斜屋面", "刀口屋面", "下垂屋面", "下凹", "蝴蝶顶", "外翻", "帽檐", "浮起的屋顶"}},
        {"wavy_roof", {"wavy roof", "wave roof", "undulating roof", "rippling roof", "barrel vaults", "row of vaults", "shell roof", "波浪屋面", "起伏屋面", "一排筒拱", "筒拱", "起伏的壳"}},
        // card 74C9
        {"bridge", {"footbridge", "pedestrian bridge", "foot bridge", "cycle bridge", "side girders", "truss parapet", "ring platforms", "bridge park", "步行桥", "人行桥", "天桥", "廊桥", "桥", "侧梁栏板", "桁架栏板", "圆环平台"}},
        {"roof_garden", {"green roof", "屋顶花园"}},
        {"roof_lantern", {"lantern", "roof lantern", "light box", "light boxes", "ridge light", "ridge vent", "raised ridge", "monitor roof", "top light", "toplight", "采光塔", "采光盒", "天光", "屋脊天光", "屋脊通风", "顶光"}},  // card 74C5
        {"clerestory", {"clerestory", "clerestories", "high windows", "lifted roof", "高侧窗", "高窗", "屋顶抬起"}},  // card 74C5
        {"dome", {"cupola", "圆顶"}},
        {"pediment", {"山花"}},
        {"tall_parapet", {"parapet", "女儿墙"}},
        {"ramp", {"坡道"}},
        {"service_towers", {"service tower", "servant spaces", "服务塔"}},
        {"stacked_cantilevers", {"cantilever", "stacked boxes", "悬挑", "错叠"}},
        {"cut_corner", {"切角"}},
        {"pierced_void", {"void through", "贯通"}},
        {"pilotis", {"stilts", "raised on columns", "架空"}},
        {"terraces", {"terrace", "stepped back", "退台"}},
        {"twist", {"twisted", "扭转"}},
        {"composition", {"major minor", "体块组合"}},
        {"fan_plan", {"fan", "fan shaped", "扇形"}},
        {"courtyard", {"patio", "院子", "庭院"}},
        {"atrium", {"中庭"}},
        {"cloister", {"回廊"}},
        {"arcade", {"骑楼", "拱廊"}},
    };
    return m;
}

// How much of the phrase a name takes (0: it is not there); `taken` marks the phrase's words it uses.
size_t matchName(const std::string& name, const std::vector<std::string>& ws, const std::string& phraseLower, std::vector<bool>* taken, std::string* zhTaken)
{
    if (name.empty()) return 0;
    if (!ascii(name)) {
        if (phraseLower.find(name) == std::string::npos) return 0;
        if (zhTaken) *zhTaken = name;
        return name.size();
    }
    const auto nw = words(name);
    if (nw.empty()) return 0;
    std::vector<bool> used(ws.size(), false);
    for (const std::string& w : nw) {
        bool found = false;
        for (size_t i = 0; i < ws.size() && !found; ++i)
            if (!used[i] && sameWord(w, ws[i])) used[i] = found = true;
        if (!found) return 0;
    }
    if (taken)
        for (size_t i = 0; i < ws.size(); ++i) (*taken)[i] = (*taken)[i] || used[i];
    size_t n = 0;
    for (const std::string& w : nw) n += w.size() + 1;
    return n;
}

std::string fmt(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%g", std::round(v * 1000) / 1000);
    return b;
}

// A move's parameters as written ("mode vertical, width 0.25 m ..."), its own words for where it acts first.
std::string paramsOf(const Json& op)
{
    std::string s;
    for (const auto& [k, v] : op.fields) {
        if (k == "op" || k == "name" || k == "note" || k.empty() || k[0] == '_') continue;
        s += (s.empty() ? "" : ", ") + k + " " + dn::style::valueText(v);
    }
    return s;
}

// The id in a style's chain (itself first) whose own text writes `layer`; empty when none does.
std::string layerSource(const Json& style, const std::string& layer)
{
    const Json* chain = style.get("_chain");
    if (!chain || !chain->isArray()) return style.str("id");
    for (const Json& c : chain->items) {
        if (!c.isString()) continue;
        std::string text = st::libraryText(c.s);
        if (text.empty()) text = st::ownStyleText(c.s);
        if (text.empty()) continue;
        const auto j = dn::json::parse(text);
        if (j && j->get(layer)) return c.s;
    }
    return {};
}

const Json* opsOf(const Json& style)
{
    const Json* m = dn::style::layerOf(style, "moves");
    const Json* ops = m ? m->get("ops") : nullptr;
    return ops && ops->isArray() ? ops : nullptr;
}

const std::map<std::string, std::vector<std::string>>& materialWords()
{
    static const std::map<std::string, std::vector<std::string>> m = {
        {"砖", {"brick"}},   {"木", {"timber", "wood"}}, {"竹", {"bamboo"}},  {"石", {"stone", "granite", "marble", "travertine", "limestone"}},
        {"混凝土", {"concrete"}}, {"玻璃", {"glass"}},  {"钢", {"steel"}},  {"铜", {"copper", "bronze"}}, {"瓦", {"tile"}},
        {"夯土", {"rammed earth"}}, {"土", {"earth", "adobe", "mud"}}, {"金属", {"metal", "steel", "aluminium", "zinc", "copper"}},
        {"铝", {"aluminium"}}, {"灰", {"plaster", "render", "stucco"}},
    };
    return m;
}

const std::vector<std::string>& stopWords()
{
    static const std::vector<std::string> v = {"which", "what", "styles", "style", "use", "uses", "using", "used", "with", "a", "an", "the", "have",
                                               "has", "that", "of", "any", "all", "show", "me", "find", "list", "architects", "architect", "do",
                                               "does", "who", "make", "makes", "by", "in", "on", "and", "or"};
    return v;
}

const char* const kZhStop[] = {"哪些", "哪个", "风格", "建筑师", "用了", "使用", "用", "有", "的", "带", "什么", "？", "?", "，", "。"};

}  // namespace

std::string moveIn(const std::string& phrase, std::string* rest)
{
    const std::string pl = lower(phrase);
    const auto ws = words(phrase);
    std::string best;
    size_t bestLen = 0;
    std::vector<bool> bestTaken(ws.size(), false);
    std::string bestZh;
    for (const mv::Info& i : mv::library()) {
        std::vector<std::string> names = {i.op, i.whatZh};
        if (const auto it = otherNames().find(i.op); it != otherNames().end()) names.insert(names.end(), it->second.begin(), it->second.end());
        for (const std::string& n : names) {
            std::vector<bool> taken(ws.size(), false);
            std::string zh;
            const size_t len = matchName(n, ws, pl, &taken, &zh);
            if (len > bestLen) best = i.op, bestLen = len, bestTaken = taken, bestZh = zh;
        }
    }
    if (rest) {
        rest->clear();
        if (!best.empty()) {
            std::string r = phrase;
            if (!bestZh.empty())
                if (const size_t at = lower(r).find(bestZh); at != std::string::npos) r.erase(at, bestZh.size());
            std::string asciiRest;
            const auto rw = words(r);
            // The words the move took are left out (once each), the rest kept in order.
            std::vector<bool> takenLeft = bestTaken;
            for (const std::string& w : rw) {
                bool dropped = false;
                if (ascii(w))
                    for (size_t i = 0; i < ws.size() && !dropped; ++i)
                        if (takenLeft[i] && ws[i] == w) takenLeft[i] = false, dropped = true;
                if (!dropped) asciiRest += (asciiRest.empty() ? "" : " ") + w;
            }
            *rest = asciiRest;
        } else {
            *rest = phrase;
        }
    }
    return best;
}

bool onlyAsks(const std::string& rest)
{
    std::string zh = lower(rest);
    for (const char* w : kZhStop)
        for (size_t at; (at = zh.find(w)) != std::string::npos;) zh.erase(at, std::string(w).size());
    for (const std::string& w : words(zh))
        if (std::find(stopWords().begin(), stopWords().end(), w) == stopWords().end()) return false;
    return true;
}

std::string planIn(const std::string& phrase)
{
    const std::string pl = lower(phrase);
    const auto ws = words(phrase);
    for (const std::string& p : dn::arch::typology::planTypes()) {
        if (std::find(ws.begin(), ws.end(), p) != ws.end()) return p;
        const std::string zh = dn::arch::typology::planTypeZh(p);
        if (!zh.empty() && pl.find(zh) != std::string::npos) return p;
    }
    if (std::find(ws.begin(), ws.end(), "court") != ws.end() || std::find(ws.begin(), ws.end(), "courts") != ws.end() || pl.find("院") != std::string::npos)
        return "court";
    return {};
}

bool find(const Query& q, std::vector<Use>& out, std::string& why)
{
    out.clear();
    std::string move;
    if (!q.move.empty()) {
        move = mv::info(q.move) ? q.move : moveIn(q.move);
        if (move.empty()) {
            why = "no move \"" + q.move + "\": the moves are";
            for (const mv::Info& i : mv::library()) why += " " + i.op;
            why += " (describe_style name=moves says what each does)";
            return false;
        }
    }
    std::string plan;
    if (!q.typology.empty()) {
        plan = planIn(q.typology);
        if (plan.empty()) {
            why = "no plan type \"" + q.typology + "\": the types are";
            for (const std::string& p : dn::arch::typology::planTypes()) why += " " + p + " (" + dn::arch::typology::planTypeZh(p) + ")";
            why += ", or court (any style with a court, by its type or by a courtyard, atrium or cloister move)";
            return false;
        }
    }
    std::vector<std::string> matWords;
    if (!q.material.empty()) {
        const std::string m = lower(q.material);
        for (const auto& [zh, en] : materialWords())
            if (m.find(zh) != std::string::npos) matWords.insert(matWords.end(), en.begin(), en.end());
        for (const std::string& w : words(m))
            if (ascii(w) && w.size() >= 3) matWords.push_back(w);
        if (matWords.empty()) return why = "material: give a word in the materials' names (brick, timber, concrete, stone, 砖, 木 ...)", false;
    }
    if (move.empty() && plan.empty() && matWords.empty()) return why = "give move=, typology= or material=", false;
    std::vector<Use> own, inherited;
    for (const std::string& id : st::allIds()) {
        Json s;
        std::string w2;
        if (!st::resolve(id, s, w2)) continue;
        Use u;
        u.id = id;
        u.name = st::text(s, "about", "name", id);
        u.nameZh = st::text(s, "about", "name_zh");
        std::string reasons, from;
        if (!move.empty()) {
            const Json* ops = opsOf(s);
            const Json* hit = nullptr;
            if (ops)
                for (const Json& o : ops->items)
                    if (o.str("op") == move) hit = &o;
            // Its works that use the move in their own moves.
            int works = 0;
            if (const Json* a = dn::style::layerOf(s, "about"))
                if (const Json* wk = a->get("works"); wk && wk->isArray())
                    for (const Json& w : wk->items) {
                        const Json* ov = w.get("overrides");
                        const Json* mo = ov ? ov->get("moves") : nullptr;
                        const Json* wops = mo ? mo->get("ops") : nullptr;
                        if (wops && wops->isArray())
                            for (const Json& o : wops->items)
                                if (o.str("op") == move) {
                                    ++works;
                                    break;
                                }
                    }
            if (!hit) continue;
            u.works = works;
            const std::string src = layerSource(s, "moves");
            if (!src.empty() && src != id) from = src;
            const std::string p = paramsOf(*hit);
            reasons += "moves: " + move + (p.empty() ? std::string() : " (" + p + ")");
        }
        if (!plan.empty()) {
            const Json* t = dn::style::layerOf(s, "typology");
            const std::string sp = t ? t->str("plan") : std::string();
            std::string courtMove;
            if (plan == "court")
                if (const Json* ops = opsOf(s))
                    for (const Json& o : ops->items)
                        if (o.str("op") == "courtyard" || o.str("op") == "atrium" || o.str("op") == "cloister") courtMove = o.str("op");
            const bool courtPlan = sp == "courtyard" || sp == "siheyuan" || sp == "round" || sp == "gallery" || sp == "skywell" || sp == "fortress";
            if (plan == "court" ? !(courtPlan || !courtMove.empty()) : sp != plan) continue;
            reasons += std::string(reasons.empty() ? "" : "; ") + "typology: " +
                       (sp.empty() ? std::string("single, a court by its ") + courtMove + " move" : sp + " (" + dn::arch::typology::planTypeZh(sp) + ")");
            if (t) {
                if (t->get("storeys_min") && t->get("storeys_max")) reasons += ", " + fmt(t->num("storeys_min")) + "-" + fmt(t->num("storeys_max")) + " storeys";
                if (t->get("court_share")) reasons += ", courts " + fmt(t->num("court_share")) + " of the plan";
            }
            if (from.empty() && !sp.empty())
                if (const std::string src = layerSource(s, "typology"); !src.empty() && src != id) from = src;
        }
        if (!matWords.empty()) {
            const Json* m = dn::style::layerOf(s, "materials");
            std::string hits;
            if (m)
                for (const auto& [k, v] : m->fields) {
                    if (k == "prompt" || !v.isObject()) continue;
                    const std::string n = lower(v.str("name"));
                    for (const std::string& w : matWords)
                        if (!n.empty() && n.find(w) != std::string::npos) {
                            hits += (hits.empty() ? "" : ", ") + k + " " + v.str("name");
                            break;
                        }
                }
            if (hits.empty() && m)
                if (const Json* p = m->get("prompt"); p && p->isString())
                    for (const std::string& w : matWords)
                        if (lower(p->s).find(w) != std::string::npos) {
                            hits = "in its picture words (materials.prompt)";
                            break;
                        }
            if (hits.empty()) continue;
            reasons += std::string(reasons.empty() ? "" : "; ") + "materials: " + hits;
        }
        u.why = reasons;
        u.from = from;
        (from.empty() ? own : inherited).push_back(std::move(u));
    }
    out = own;
    out.insert(out.end(), inherited.begin(), inherited.end());
    if (q.limit > 0 && int(out.size()) > q.limit) out.resize(size_t(q.limit));
    return true;
}

std::string findText(const Query& q, const std::vector<Use>& found)
{
    std::ostringstream o;
    std::string head;
    if (!q.move.empty()) {
        const std::string m = mv::info(q.move) ? q.move : moveIn(q.move);
        const mv::Info* i = mv::info(m);
        head += "the move " + m + (i ? " (" + i->whatZh + ")" : std::string());
    }
    if (!q.typology.empty()) head += std::string(head.empty() ? "" : ", ") + "the plan type " + planIn(q.typology);
    if (!q.material.empty()) head += std::string(head.empty() ? "" : ", ") + "the material " + q.material;
    if (found.empty()) {
        o << "No style uses " << head << ". Write one that does: describe_style name=schema, a parent close to it, and the move in its moves.ops "
          << "(or ArchMove Move=... KeepAs=my-id on the masses).\n";
        return o.str();
    }
    o << "Styles using " << head << " (" << found.size() << (q.limit > 0 && int(found.size()) >= q.limit ? ", the first " + std::to_string(q.limit) : std::string())
      << "; their own first, then the ones that inherit it):\n";
    for (const Use& u : found) {
        o << "- " << u.id << ": " << u.name << (u.nameZh.empty() ? "" : " / " + u.nameZh) << " - " << u.why;
        if (!u.from.empty()) o << " [inherited from " << u.from << "]";
        if (u.works) o << " [" << u.works << " of its works too]";
        o << "\n";
    }
    o << "describe_style name=ID gives one's moves, criteria and type; ArchStyle Style=ID builds it; check checks=[\"style_fit\"] style=ID says what is missing "
         "(get_guide topic=style_loop).\n";
    return o.str();
}

namespace {

struct Row {
    const char* measure;
    bool raise;
    std::vector<Remedy> fix;
};

// What moves each measure, checked on a neutral slab (30 x 18 x 12 m, simple detail) by tests/test_arch_styles_65g.cpp:
// each move alone moves the measure the way named. Fields: the style field to change where no move does.
const std::vector<Row>& table()
{
    static const std::vector<Row> t = {
        {"wall_beyond_mass", true, {{"wall_plates", "{\"beyond\":3}", ""}}},
        {"roof_pitch", true, {{"folded_roof", "", ""}, {"", "", "roof.type gable or hip, roof.pitch in degrees"}}},
        {"roof_pitch", false, {{"", "", "roof.type flat"}}},
        {"roof_folds", true, {{"folded_roof", "{\"folds\":4}", ""}}},
        {"eave_overhang", true, {{"deep_eaves", "{\"depth\":2}", ""}, {"thin_roof_slab", "", ""}}},
        {"window_ratio", true, {{"double_skin", "", ""}, {"", "", "composition.window curtain, composition.window_ratio"}}},
        {"window_ratio", false, {{"deep_openings", "", ""}, {"long_window", "", ""}, {"light_slits", "", ""}}},
        {"lattice_share", true, {{"stick_lattice", "", ""}, {"vertical_ribs", "", ""}, {"double_skin", "", ""}}},
        {"lattice_share", false, {{"", "", "leave out the stick_lattice and louvres moves"}}},
        {"pilotis", true, {{"pilotis", "", ""}}},
        {"round_openings", true, {{"big_holes", "{\"shape\":\"round\"}", ""}}},
        {"arched_openings", true, {{"", "", "composition.window_arch round, segmental or pointed (card 74G)"}}},
        {"pointed_openings", true, {{"", "", "composition.window_arch pointed (card 74G)"}}},
        {"wall_thickness", true, {{"deep_openings", "{\"wall\":0.8}", ""}}},
        {"window_tall", true, {{"deep_openings", "{\"shape\":\"tall\"}", ""}}},
        {"window_wide", true, {{"long_window", "", ""}}},
        {"slit_share", true, {{"light_slits", "", ""}}},
        {"opening_variety", true, {{"scattered_openings", "", ""}}},
        {"opening_density", true, {{"", "", "proportion.bay smaller, composition.window punched (more, smaller windows)"}}},
        {"opening_density", false, {{"long_window", "", ""}}},
        {"cantilever", true, {{"stacked_cantilevers", "", ""}, {"floor_ledges", "", ""}}},
        {"curved_share", true, {{"twist", "", ""}, {"", "", "massing.form (a curved mass, 59A)"}}},
        {"skew_share", true, {{"fan_plan", "", ""}, {"undulating_wall", "", ""}}},
        {"tilted_share", true, {{"twist", "", ""}, {"", "", "massing.form or massing.ops (a leaning mass, 59A)"}}},
        {"court_share", true, {{"courtyard", "", ""}, {"cloister", "", ""}}},
        // Card 65C's type measures.
        {"court_count", true, {{"courtyard", "", ""}, {"", "", "typology.courts, ArchStyle Typology=Regroup"}}},
        {"ring_plan", true, {{"courtyard", "", ""}, {"", "", "typology.plan round, ArchStyle Typology=Regroup"}}},
        {"court_gallery", true, {{"cloister", "", ""}, {"", "", "typology.gallery, ArchStyle Typology=Regroup"}}},
        {"court_depth", true, {{"courtyard", "", ""}, {"cloister", "", ""}}},
        {"eave_height", false, {{"", "", "typology.storeys or storey_height (ArchStyle Typology=Regroup), or a lower mass"}}},
        {"wall_over_roof", true, {{"gable_walls", "", ""}, {"tall_parapet", "", ""}}},
        {"columns", true, {{"thin_roof_slab", "", ""}, {"pilotis", "", ""}}},
        {"plinth_height", true, {{"", "", "site.plinth_height"}}},
        // card 74C3: repeated units (RepeatUnit.h): the style's repeat layer
        {"unit_count", true, {{"", "", "repeat.arrange and repeat.count (describe_style name=repeat)"}}},
        {"unit_spacing", true, {{"", "", "repeat.spacing / spacing_max, or repeat.gap"}}},
        {"unit_spread", true, {{"", "", "repeat.arrange scatter, a wider repeat.spacing .. spacing_max"}}},
        {"unit_turn", true, {{"", "", "repeat.rotate, repeat.vary_turn or repeat.turn_last"}}},
        // card 74C5: light from above the roof line
        {"lantern_count", true, {{"roof_lantern", "", ""}}},
        {"lantern_share", true, {{"roof_lantern", "{\"size\":0.12}", ""}}},
        {"clerestory_length", true, {{"clerestory", "", ""}}},
        {"step_drop", true, {{"", "", "repeat.arrange step_down with repeat.drop, or repeat.follow terrain on a slope"}}},
        // card 74C6: the roof as a shape of its own
        {"roof_tilt", true, {{"roof_plane", "{\"rise\":4}", ""}}},
        {"roof_tilt", false, {{"", "", "a lower roof_plane rise, or profile sag / butterfly"}}},
        {"roof_overhang_max", true, {{"roof_plane", "{\"cantilever\":6}", ""}, {"thin_roof_slab", "", ""}}},
        {"roof_wave_count", true, {{"wavy_roof", "{\"count\":5}", ""}}},
        {"roof_lift", true, {{"roof_plane", "{\"lift\":1.5}", ""}}},
        {"terraces", true, {{"terraces", "", ""}}},
        {"storeys", true, {{"", "", "typology.storeys (ArchStyle Typology=Regroup), or a taller mass"}}},
        {"storeys", false, {{"", "", "typology.storeys (ArchStyle Typology=Regroup), or a lower mass"}}},
        {"reveal_depth", true, {{"deep_openings", "", ""}}},
        // Card 74C4: site elements and open sides.
        {"site_share", true, {{"reflecting_pool", "", ""}, {"sunken_ring", "", ""}}},
        {"path_length", true, {{"procession_path", "", ""}}},
        {"open_sides", true, {{"", "", "composition.window open, or per side \"S=open N=open\" (card 74C4)"}}},
        // Card 74C7: the columns' kinds.
        {"capital_span", true, {{"column_forest", "{\"kind\":\"flared\",\"capital\":0.5}", ""}}},
        {"shaped_columns", true, {{"column_forest", "", ""}}},
        // Card 74C8: below the ground.
        {"below_grade_depth", true, {{"below_grade", "{\"depth\":8}", ""}}},
        {"stair_hole_count", true, {{"below_grade", "", ""}}},
        {"ground_open_share", true, {{"below_grade", "{\"sunken_court\":true}", ""}}},
        // Card 74C9: footbridges (Bridge.h).
        {"span", true, {{"bridge", "{\"length\":60}", ""}}},
        {"deck_rise", true, {{"bridge", "{\"shape\":\"arch\",\"rise\":1.5}", ""}}},
        {"deck_rise", false, {{"", "", "bridge shape straight, rise 0.1 (a camber)"}}},
        {"parapet_height", true, {{"bridge", "{\"top\":\"arch\",\"swell\":2}", ""}}},
        {"parapet_height", false, {{"", "", "bridge parapet 1.1, top flat"}}},
        {"support_count", true, {{"bridge", "{\"support\":\"piers\"}", ""}}},
        {"support_count", false, {{"", "", "bridge support abutments (or none)"}}},
    };
    return t;
}

}  // namespace

std::vector<Remedy> remedies(const std::string& measure, bool raise)
{
    for (const Row& r : table())
        if (measure == r.measure && raise == r.raise) return r.fix;
    return {};
}

std::vector<std::pair<std::string, bool>> remedyMeasures()
{
    std::vector<std::pair<std::string, bool>> v;
    for (const Row& r : table()) v.push_back({r.measure, r.raise});
    return v;
}

std::string remedyText(const dn::form::CriterionResult& c)
{
    if (c.pass || !c.measured) return {};
    const bool raise = c.hasMin && c.value < c.min;
    const auto fix = remedies(c.measure, raise);
    if (fix.empty()) return {};
    std::string s;
    for (const Remedy& r : fix) {
        std::string one = r.move.empty() ? "set " + r.field + " in the style (write_style)"
                                         : "ArchMove Move=" + r.move + (r.params.empty() ? std::string() : " Params=" + r.params);
        s += (s.empty() ? "try " : ", or ") + one;
    }
    return s;
}

std::string profile(const Json& style)
{
    std::ostringstream o;
    const std::string id = style.str("id", "own");
    o << "For modelling (card 65G; get_guide topic=style_loop: build, check style_fit, add moves, check again):\n";
    // The moves, in the order they run.
    Json ops;
    std::string why;
    if (mv::movesOf(style, ops, why) && ops.isArray() && !ops.items.empty()) {
        const std::string src = layerSource(style, "moves");
        o << "  Signature moves, in the order they run" << (!src.empty() && src != id ? " (inherited from " + src + ")" : std::string()) << ":\n";
        for (size_t k = 0; k < ops.items.size(); ++k) {
            const Json& op = ops.items[k];
            const mv::Info* i = mv::info(op.str("op"));
            o << "    " << (k + 1) << ". " << op.str("op") << (i ? " (" + i->whatZh + ", " + i->group + ")" : std::string());
            if (const std::string n = op.str("name"); !n.empty()) o << " \"" << n << "\"";
            if (const std::string p = paramsOf(op); !p.empty()) o << ": " << p;
            o << "\n";
        }
        o << "    (ArchMove Describe=<move> gives a move's parameters and ranges; ArchMove Move=<move> Style=" << id << " KeepAs=<your-id> adds one.)\n";
    } else {
        o << "  Signature moves: none (it is drawn by its numbers and parts only; ArchMove Move=<move> Style=" << id << " KeepAs=<your-id> adds one).\n";
    }
    // The criteria, each with what moves its measure.
    const Json* rec = dn::style::layerOf(style, "recognition");
    const Json* crit = rec ? rec->get("criteria") : nullptr;
    if (crit && crit->isArray() && !crit->items.empty()) {
        const std::string src = layerSource(style, "recognition");
        o << "  Recognition criteria (check checks=[\"style_fit\"] style=" << id << " measures them on the building)"
          << (!src.empty() && src != id ? " (inherited from " + src + ")" : std::string()) << ":\n";
        for (const Json& c : crit->items) {
            const std::string m = c.str("measure");
            o << "    - " << m;
            if (c.get("min")) o << " at least " << fmt(c.num("min"));
            if (c.get("min") && c.get("max")) o << " and";
            if (c.get("max")) o << " at most " << fmt(c.num("max"));
            if (const std::string w = c.str("what"); !w.empty()) o << ": " << w;
            if (const std::string w = c.str("what_zh"); !w.empty()) o << " (" << w << ")";
            std::string moves;
            const bool raise = c.get("min") != nullptr;
            for (const Remedy& r : remedies(m, raise))
                if (!r.move.empty()) moves += (moves.empty() ? "" : ", ") + r.move;
            if (!moves.empty()) o << " [moved by " << moves << "]";
            o << "\n";
        }
    } else {
        o << "  Recognition criteria: none (check style_fit has nothing to measure; write recognition.criteria in your own style).\n";
    }
    // The type and scale.
    if (const Json* t = dn::style::layerOf(style, "typology"); t && !t->fields.empty()) {
        const std::string p = t->str("plan", "single");
        o << "  Type and scale: " << p << " (" << dn::arch::typology::planTypeZh(p) << ")";
        if (t->get("storeys")) o << ", " << fmt(t->num("storeys")) << " storeys";
        if (t->get("storeys_min") || t->get("storeys_max")) o << " (" << fmt(t->num("storeys_min", 1)) << "-" << fmt(t->num("storeys_max", 99)) << ")";
        if (t->get("court_share")) o << ", courts " << fmt(t->num("court_share")) << " of the plan";
        if (t->get("size_min") || t->get("size_max")) o << ", for masses " << fmt(t->num("size_min", 0)) << "-" << fmt(t->num("size_max", 0)) << " m";
        if (const std::string w = t->str("what"); !w.empty()) o << ": " << w;
        o << ". A mass that does not suit it: ArchStyle Typology=Regroup lays its footprint out by the type.\n";
    } else {
        o << "  Type and scale: not set (any mass; the building keeps the mass's shape).\n";
    }
    // The materials.
    if (const Json* m = dn::style::layerOf(style, "materials"); m && !m->fields.empty()) {
        std::string names;
        for (const auto& [k, v] : m->fields)
            if (v.isObject() && !v.str("name").empty()) names += (names.empty() ? "" : "; ") + k + " " + v.str("name");
        if (!names.empty()) o << "  Materials: " << names << "\n";
        // Card 73B: walls by facade.
        if (const Json* ws = m->get("wall_by_side"); ws && ws->isObject() && !ws->fields.empty()) {
            std::string sides;
            for (const auto& [k, v] : ws->fields)
                if (v.isObject()) sides += (sides.empty() ? "" : "; ") + k + " " + v.str("name", v.str("colour"));
            o << "  Walls by facade (materials.wall_by_side; the rest take wall): " << sides << "\n";
        }
        // Card 73A: colour sets, one a building (the awnings move picks one).
        if (const Json* ps = m->get("palettes"); ps && ps->isArray() && !ps->items.empty()) {
            std::string pals;
            for (const Json& p : ps->items) {
                if (!p.isObject()) continue;
                std::string cs;
                if (const Json* c = p.get("colours"); c && c->isArray())
                    for (const Json& x : c->items)
                        if (x.isString()) cs += (cs.empty() ? "" : " ") + x.s;
                pals += (pals.empty() ? "" : "; ") + p.str("name", "?") + " (" + cs + ")";
            }
            o << "  Palettes (one a building; the awnings move takes one): " << pals << "\n";
        }
        if (const Json* p = m->get("prompt"); p && p->isString() && !p->s.empty()) o << "  Picture words (materials.prompt): " << p->s << "\n";
    }
    // How it differs from its close relatives.
    if (const Json* a = dn::style::layerOf(style, "about")) {
        if (const std::string d = a->str("differs"); !d.empty()) o << "  Differs from its close relatives: " << d << "\n";
        if (const std::string d = a->str("differs_zh"); !d.empty()) o << "  和近亲的区别：" << d << "\n";
    }
    return o.str();
}

// ---- card 74I: find_styles' words

namespace {

// Words that say the same thing (Chinese and English), for the building types, sites and climates briefs name. The first
// group a word of the query is in becomes one term: a style matching several of its words counts once.
const std::vector<std::vector<std::string>>& sameWords()
{
    static const std::vector<std::vector<std::string>> g = {
        {"河边", "河畔", "江边", "水边", "溪边", "river", "riverside", "waterfront"},
        {"湖边", "湖畔", "lake", "lakeside"},
        {"海边", "海滨", "海岸", "沙滩", "海景", "sea", "seaside", "coast", "coastal", "beach", "ocean"},
        {"沙漠", "desert"},
        {"热带", "tropical", "tropics"},
        {"寒冷", "严寒", "寒地", "cold", "snow", "winter"},
        {"北方", "northern", "north"},
        {"社区中心", "community centre", "community center", "civic centre", "civic center"},
        {"社区", "community", "neighbourhood", "neighborhood"},
        {"村子", "村里", "村庄", "乡村", "村落", "village", "rural", "countryside"},
        {"市中心", "城市", "city", "urban", "downtown"},
        {"树林", "森林", "林中", "林间", "forest", "woods", "woodland"},
        {"山坡", "山地", "山上", "hillside", "mountain", "slope"},
        {"公园", "park"},
        {"广场", "square", "plaza"},
        {"临街", "街道", "街边", "street"},
        {"院子", "庭院", "合院", "courtyard", "patio"},
        {"民宿", "guesthouse", "guest house", "inn", "homestay"},
        {"客房", "guest rooms", "guest room"},
        {"别墅", "villa"},
        {"板楼", "住宅楼", "公寓楼", "居民楼", "housing", "apartment", "apartments", "flats"},
        {"住宅", "住房", "house", "dwelling"},
        {"超高层", "塔楼", "高层", "tower", "high-rise", "skyscraper"},
        {"办公楼", "写字楼", "办公", "office", "offices", "headquarters"},
        {"航站楼", "机场", "terminal", "airport"},
        {"火车站", "车站", "station", "railway"},
        {"地铁", "metro", "subway"},
        {"出入口", "入口", "entrance"},
        {"公交站", "候车亭", "bus stop", "bus shelter", "tram stop"},
        {"小学", "中学", "学校", "school"},
        {"幼儿园", "托儿所", "kindergarten", "nursery"},
        {"图书馆", "library"},
        {"美术馆", "art museum", "art gallery"},
        {"博物馆", "museum"},
        {"菜市场", "市场", "集市", "market", "covered market"},
        {"亭子", "凉亭", "pavilion"},
        {"步行桥", "人行桥", "廊桥", "footbridge", "bridge"},
        {"酒店", "宾馆", "旅馆", "hotel"},
        {"度假村", "度假", "resort"},
        {"礼拜堂", "教堂", "chapel", "church"},
        {"清真寺", "礼拜寺", "礼拜殿", "清真", "mosque", "masjid", "prayer hall", "jami"},  // card 74K
        {"纪念馆", "纪念堂", "纪念", "memorial", "monument"},
        {"洪水", "flood"},
        {"改造", "翻新", "renovation", "renovated", "conversion", "retrofit"},
        {"创意园区", "创意园", "creative park", "loft", "industrial"},
        {"厂房", "工厂", "factory", "warehouse"},
    };
    return g;
}

// Filler words: they say nothing about a style ("a", "in", "the", sizes, "quiet", "building" ...).
const std::set<std::string>& fillerWords()
{
    static const std::set<std::string> s = {
        "a",        "an",       "the",      "in",       "on",      "at",        "of",       "for",       "by",     "to",     "with",   "and",
        "or",       "from",     "into",     "near",     "next",    "over",      "under",    "its",       "it",     "this",   "that",   "these",
        "those",    "is",       "are",      "be",       "as",      "my",        "our",      "your",      "their",  "some",   "any",    "very",
        "quite",    "much",     "many",     "few",      "one",     "two",       "three",    "four",      "five",   "six",    "seven",  "eight",
        "nine",     "ten",      "small",    "little",   "big",     "large",     "tiny",     "huge",      "new",    "busy",   "quiet",  "nice",
        "beautiful", "good",    "simple",   "building", "buildings", "design",  "designed", "style",     "styles", "storey", "storeys", "story",
        "stories",  "floor",    "floors",   "high",     "tall",    "long",      "wide",     "m",         "metre",  "metres", "meter",  "meters",
        "like",     "want",     "wants",    "need",     "needs",   "please",    "make",     "build",     "hall",   "centre", "center", "town", "s"};
    return s;
}

// Chinese characters that only join ("的", "里", "在" ...): a piece of unknown Chinese is split at them. Not a size or
// place character ("中", "上", "大"): those are parts of words too (中式, 上海, 大屋顶).
const std::vector<std::string>& fillerChars()
{
    static const std::vector<std::string> v = {"的", "里", "在", "和", "与", "及", "个", "座", "栋", "之", "了", "是", "要", "做",
                                               "小镇", "镇上", "设计", "建筑", "风格", "，", "。", "、", "？", "！"};
    return v;
}

bool alnumA(char c) { return (unsigned char)c < 0x80 && std::isalnum((unsigned char)c); }

bool asciiWord(const std::string& w) { return std::all_of(w.begin(), w.end(), [](char c) { return (unsigned char)c < 0x80; }); }

// Erase every `what` in `t` (as spaces), true when there was one.
bool takeOut(std::string& t, const std::string& what, bool wholeWord)
{
    bool took = false;
    for (size_t at = t.find(what); at != std::string::npos; at = t.find(what, at + 1)) {
        if (wholeWord) {
            const bool before = at == 0 || !alnumA(t[at - 1]);
            size_t e = at + what.size();
            if (e < t.size() && t[e] == 's') ++e;  // a plural
            const bool after = e >= t.size() || !alnumA(t[e]);
            if (!before || !after) continue;
            t.replace(at, e - at, std::string(e - at, ' '));
        } else {
            t.replace(at, what.size(), std::string(what.size(), ' '));
        }
        took = true;
    }
    return took;
}

}  // namespace

std::vector<std::vector<std::string>> queryTerms(const std::string& words)
{
    std::vector<std::vector<std::string>> out;
    std::string t = lower(words);
    // decades: "70 年代", "七十年代" is not read; "the 70s", "1970s", "'70s"
    static const std::regex kDecadeZh(R"((\d{2,4})\s*年代)"), kDecadeEn(R"((?:^|[^0-9a-z])['’]?(\d{2,4})s\b)");
    std::set<int> decades;
    for (const std::regex* re : {&kDecadeZh, &kDecadeEn}) {
        std::smatch m;
        std::string rest = t;
        while (std::regex_search(rest, m, *re)) {
            int y = std::atoi(m[1].str().c_str());
            if (y < 100) y += y >= 30 ? 1900 : 2000;
            if (y >= 1000 && y % 10 == 0) decades.insert(y);
            rest = m.suffix().str();
        }
        t = std::regex_replace(t, *re, " ");
    }
    for (int d : decades) out.push_back({"@decade:" + std::to_string(d)});
    // the groups of words that say the same: their longest words first, so 社区中心 is not read as 社区
    std::vector<std::pair<std::string, size_t>> keys;
    for (size_t g = 0; g < sameWords().size(); ++g)
        for (const std::string& w : sameWords()[g]) keys.push_back({w, g});
    std::stable_sort(keys.begin(), keys.end(), [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
    std::set<size_t> used;
    for (const auto& [w, g] : keys) {
        const bool latin = asciiWord(w);
        if (!latin || w.find(' ') != std::string::npos || w.find('-') != std::string::npos) {  // Chinese, or a phrase
            if (!takeOut(t, w, latin)) continue;
            if (used.insert(g).second) out.push_back(sameWords()[g]);
        }
    }
    // the English words left, one a term (or its group's)
    std::string cur;
    std::vector<std::string> zhRuns;
    auto flushWord = [&] {
        if (cur.empty()) return;
        const std::string w = cur;
        cur.clear();
        if (std::all_of(w.begin(), w.end(), [](char c) { return std::isdigit((unsigned char)c); })) return;  // a bare number
        if (fillerWords().count(w) || w.size() < 2) return;
        for (size_t g = 0; g < sameWords().size(); ++g)
            for (const std::string& x : sameWords()[g])
                if (asciiWord(x) && (x == w || x + "s" == w || x + "es" == w)) {
                    if (used.insert(g).second) out.push_back(sameWords()[g]);
                    return;
                }
        for (const auto& o : out)
            if (o.size() == 1 && o[0] == w) return;
        out.push_back({w});
    };
    std::string zh;
    for (size_t i = 0; i <= t.size(); ++i) {
        const unsigned char c = i < t.size() ? (unsigned char)t[i] : ' ';
        if (c >= 0x80) {
            flushWord();
            zh += char(c);
            continue;
        }
        if (!zh.empty()) zhRuns.push_back(zh), zh.clear();
        if (std::isalnum(c)) cur += char(c);
        else flushWord();
    }
    // Chinese without a known word: split at its filler characters, pieces of two characters or more
    for (std::string run : zhRuns) {
        for (const std::string& f : fillerChars())
            for (size_t at; (at = run.find(f)) != std::string::npos;) run.replace(at, f.size(), " ");
        std::string piece;
        for (size_t i = 0; i <= run.size(); ++i) {
            if (i == run.size() || run[i] == ' ') {
                if (piece.size() >= 6) out.push_back({piece});  // two characters (three bytes each) or more
                piece.clear();
            } else {
                piece += run[i];
            }
        }
    }
    return out;
}

}  // namespace dn::arch::lookup
