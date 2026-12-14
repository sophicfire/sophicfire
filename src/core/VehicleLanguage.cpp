// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 67D: the vehicle form languages, their signature moves on the shared move executor, and the measures their
// criteria use (VehicleLanguage.h).
#include "core/VehicleLanguage.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <mutex>
#include <sstream>

#include "core/FormMoves.h"
#include "core/HardSurface.h"
#include "core/JewelryMoves.h"
#include "core/StyleFit.h"
#include "core/VehicleParts.h"

namespace dn::vehicle {

const char* const kMovePrefix = "vehicle:";

namespace {

using P = ON_3dPoint;
using V = ON_3dVector;
constexpr double kPi = 3.14159265358979323846;

std::string f2(double v, int d = 2)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.*f", d, v);
    return b;
}

std::vector<std::string> strings(const Json* a)
{
    std::vector<std::string> out;
    if (a && a->isArray())
        for (const Json& x : a->items)
            if (x.isString()) out.push_back(x.s);
    return out;
}

const Json* written(const std::string& id) { return library().written(id); }

const Json* layer(const std::string& id, const char* name)
{
    const Json* w = written(id);
    return w ? w->get(name) : nullptr;
}

// ---------------------------------------------------------------- the state a run carries

// The numbers being shaped, the parts' values chosen, what the user gave (kept), what changed.
struct Shaping {
    std::map<std::string, double>* num = nullptr;
    std::map<std::string, double>* pv = nullptr;
    const Params* prm = nullptr;
    std::string family, form;
    std::set<std::string>* moved = nullptr;
    std::vector<std::string>* notes = nullptr;
    std::vector<std::string> did;  // what this move changed, for its line

    // The 67B body's defaults for the section values a category leaves out (VehicleBody.cpp buildCar).
    double def(const std::string& k) const
    {
        if (k == "shoulder") return 0.035;
        if (k == "crown") return 0.03;
        if (k == "belt_rise") return form == "sports" || form == "fastback" ? 0.04 : 0.02;
        if (k == "plan_round") return form == "van" ? 0.35 : 0.45;
        if (k == "plan_round_rear") return 0.35;
        if (k == "sheer_spring") return 0.15;
        return 0;
    }
    double get(const std::string& k) const
    {
        auto it = num->find(k);
        return it == num->end() ? def(k) : it->second;
    }
    bool given(const std::string& k) const { return prm && prm->values.count(k) > 0; }
    void set(const std::string& k, double v)
    {
        if (given(k)) {
            notes->push_back(k + " kept at the value given (" + f2(prm->values.at(k), 3) + ")");
            return;
        }
        const double was = get(k);
        (*num)[k] = v;
        moved->insert(k);
        if (std::fabs(was - v) > 1e-9) did.push_back(k + " " + f2(was, 3) + " -> " + f2(v, 3));
    }
    void add(const std::string& k, double dv) { set(k, get(k) + dv); }
    // A part's value (its kind.value key), under the user's own.
    void part(const std::string& key, double v)
    {
        if (prm && prm->partValues.count(key)) {
            notes->push_back(key + " kept at the value given");
            return;
        }
        (*pv)[key] = v;
        did.push_back(key + " " + f2(v, 3));
    }
    void shape(const std::string& kind, const std::string& shapeName)
    {
        const PartKind* k = partKind(kind);
        const int i = k ? shapeIndex(*k, shapeName) : -1;
        if (i < 0) return;
        if (prm && prm->partValues.count(kind + ".shape")) {
            notes->push_back(kind + ".shape kept at the value given");
            return;
        }
        (*pv)[kind + ".shape"] = i;
        did.push_back(kind + " " + shapeName);
    }
};

// ---------------------------------------------------------------- the moves

using MoveFn = std::function<void(Shaping& s, double a, int count)>;

struct MoveDef {
    LanguageMove info;
    MoveFn fn;
};

const std::vector<MoveDef>& moveDefs()
{
    static const std::vector<MoveDef> defs = [] {
        std::vector<MoveDef> d;
        auto car = [&](const char* name, const char* zh, const char* measure, double change, MoveFn fn, const char* params = "amount 0.3-2 (1: as written)") {
            LanguageMove m;
            m.name = name, m.family = "car", m.whatZh = zh, m.params = params, m.measure = measure, m.change = change, m.test = "sedan";
            d.push_back({m, std::move(fn)});
        };
        auto air = [&](const char* name, const char* zh, const char* measure, double change, const char* test, MoveFn fn) {
            LanguageMove m;
            m.name = name, m.family = "aircraft", m.whatZh = zh, m.params = "amount 0.3-2 (1: as written)", m.measure = measure, m.change = change, m.test = test;
            d.push_back({m, std::move(fn)});
        };
        auto boat = [&](const char* name, const char* zh, const char* measure, double change, MoveFn fn, const char* params = "amount 0.3-2 (1: as written)") {
            LanguageMove m;
            m.name = name, m.family = "boat", m.whatZh = zh, m.params = params, m.measure = measure, m.change = change, m.test = "speedboat";
            d.push_back({m, std::move(fn)});
        };
        // ---- cars: proportion
        car("wedge", "楔形：车头压低、车尾抬高，肩线一路向后升", "wedge_angle", 3, [](Shaping& s, double a, int) {
            s.set("nose", std::max(s.get("front_lip") + 0.1, s.get("nose") - 0.18 * a));
            s.add("deck", 0.14 * a);
            s.set("belt_rise", std::max(s.get("belt_rise"), 0.18 * a));
            s.set("front_lip", std::max(s.get("ground_clearance") + 0.04, s.get("front_lip") - 0.04 * a));
        });
        car("cab_forward", "驾驶舱前移：风挡底点和座舱往前推到前轮上方", "hood_share", -0.04, [](Shaping& s, double a, int) {
            s.add("cowl", -0.3 * a);
            s.add("roof_front", -0.3 * a);
        });
        car("long_hood", "长引擎盖短后舱：风挡和座舱后移，后悬变短", "hood_share", 0.04, [](Shaping& s, double a, int) {
            s.add("cowl", 0.42 * a);
            s.add("roof_front", 0.4 * a);
            s.add("roof_rear", 0.24 * a);
            s.add("rear_glass_base", 0.16 * a);
            s.add("first_row", 0.32 * a);
            s.set("rear_overhang", std::max(0.55, s.get("rear_overhang") - 0.1 * a));
        });
        car("one_box", "单厢：引擎盖和风挡连成一条线", "hood_share", -0.08, [](Shaping& s, double a, int) {
            const double cowl = s.get("cowl") - 0.55 * a;
            s.set("cowl", cowl);
            s.set("roof_front", std::max(cowl + 0.45, s.get("roof_front") - 0.35 * a));
            s.set("nose", std::min(s.get("belt") + 0.02, s.get("nose") + 0.12 * a));
        });
        car("fastback", "溜背：车顶一条线斜到车尾", "rear_glass_slope", -6, [](Shaping& s, double a, int) {
            const double tailFromAxle = s.get("wheelbase") + s.get("rear_overhang");
            const double rgb = s.get("rear_glass_base");
            s.set("rear_glass_base", rgb + (tailFromAxle - 0.28 - rgb) * std::min(1.0, a));
            s.set("deck", std::min(s.get("deck"), s.get("belt") + 0.05));
        });
        car("kamm_tail", "截尾：长斜之后车尾平切直立", "tail_face", 0.15, [](Shaping& s, double a, int) {
            s.set("tail_cut", std::min(1.0, 0.9 * a));
            s.set("deck", std::max(s.get("deck"), s.get("belt") + 0.18 * a));
            s.set("rear_lip", std::max(s.get("ground_clearance") + 0.06, s.get("rear_lip") - 0.08 * a));
            s.set("plan_round_rear", std::min(s.get("plan_round_rear"), 0.12));
        });
        car("short_overhangs", "短悬：轮子推到四角", "front_overhang_ratio", -0.04, [](Shaping& s, double a, int) {
            s.set("front_overhang", std::max(0.6, s.get("front_overhang") - 0.16 * a));
            s.set("rear_overhang", std::max(0.55, s.get("rear_overhang") - 0.14 * a));
        });
        car("big_wheels", "大轮子：同一车身里轮径更大", "wheel_share", 0.03, [](Shaping& s, double a, int) { s.add("wheel_d", 0.07 * a); });
        car("wide_stance", "宽姿态：轮距和车身加宽", "track_width", 0.05, [](Shaping& s, double a, int) {
            s.add("track", 0.07 * a);
            s.add("width", 0.05 * a);
        });
        // ---- cars: the glasshouse
        car("floating_roof", "悬浮车顶：后柱涂黑，侧窗一直接到后窗", "c_pillar", -0.1, [](Shaping& s, double a, int) { s.set("glass_wrap", std::min(1.0, a)); });
        car("tumblehome", "车窗内倾：肩线以上的玻璃大幅内收", "tumblehome_ratio", -0.04, [](Shaping& s, double a, int) { s.add("tumblehome", 0.07 * a); });
        car("tapered_glasshouse", "玻璃房向后收窄（俯视）", "glass_taper", -0.05, [](Shaping& s, double a, int) { s.add("glass_taper", 0.14 * a); });
        car("raked_windscreen", "风挡平躺", "screen_rake", -5, [](Shaping& s, double a, int) { s.add("roof_front", 0.3 * a); });
        car("upright_glasshouse", "高而直的玻璃房：细柱、低腰线", "glass_share", 0.03, [](Shaping& s, double a, int) {
            s.add("roof_front", -0.16 * a);
            s.add("belt", -0.06 * a);
            s.set("tumblehome", std::max(0.03, s.get("tumblehome") - 0.05 * a));
            s.add("roof", 0.03 * a);
            s.add("rear_glass_base", -0.1 * a);
        });
        car("high_belt", "高腰线、浅车窗", "glass_share", -0.04, [](Shaping& s, double a, int) {
            s.add("belt", 0.08 * a);
            s.add("deck", 0.05 * a);
            s.add("nose", 0.03 * a);
        });
        car("low_roof", "车顶压低（削顶）", "height_width", -0.02, [](Shaping& s, double a, int) { s.add("roof", -0.06 * a); });
        // ---- cars: plan and section
        car("coke_bottle", "可乐瓶腰：车门处收腰，前后翼子板饱满", "waist_pinch", 0.025, [](Shaping& s, double a, int) { s.add("waist", 0.045 * a); });
        car("fender_flares", "轮拱外扩", "flare_front", 0.03, [](Shaping& s, double a, int) {
            s.add("flare_front", 0.05 * a);
            s.add("flare_rear", 0.05 * a);
        });
        car("haunches", "后轮上方鼓起的后翼", "flare_rear", 0.05, [](Shaping& s, double a, int) {
            s.add("flare_rear", 0.1 * a);
            s.add("waist", 0.015 * a);
        });
        car("teardrop_plan", "俯视像水滴：向车尾收尖", "tail_taper", -0.15, [](Shaping& s, double a, int) {
            s.set("tail_taper", std::min(1.0, 0.95 * a));
            s.set("plan_round_rear", std::max(s.get("plan_round_rear"), 0.6 * a));
        });
        car("wheel_spats", "后轮裙板", "skirted_wheels", 2, [](Shaping& s, double, int) {
            s.set("spats", 1);
            // The skirt stands out over the tyre (a rounder section must not leave the wheel poking through).
            s.set("flare_rear", std::max(s.get("flare_rear"), 0.06));
        }, "none");
        car("power_bulge", "引擎盖中间隆起的鼓包", "hood_crown", 0.04, [](Shaping& s, double a, int) { s.add("hood_bulge", 0.09 * a); });
        car("crease", "平板在紧的折线处相交；俯视转角硬", "plan_corner", 0.02, [](Shaping& s, double a, int) {
            s.set("facet", std::clamp(s.get("facet") + 0.85 * a, -1.0, 1.0));
            s.set("shoulder", std::max(s.get("shoulder"), 0.035 + 0.025 * a));
            s.set("plan_round", s.get("plan_round") * std::max(0.3, 1 - 0.5 * a));
            s.set("plan_round_rear", s.get("plan_round_rear") * std::max(0.3, 1 - 0.5 * a));
            s.set("crown", std::max(0.0, s.get("crown") - 0.02 * a));
        });
        car("soft_volumes", "饱满圆润的截面和俯视，没有特征线", "section_fullness", -0.02, [](Shaping& s, double a, int) {
            s.set("facet", std::clamp(s.get("facet") - 0.85 * a, -1.0, 1.0));
            s.set("shoulder", std::max(0.008, s.get("shoulder") * (1 - 0.8 * std::min(1.0, a))));
            s.add("plan_round", 0.3 * a);
            s.add("crown", 0.04 * a);
        });
        // ---- cars: fins, trim and detail
        car("tailfins", "后翼上立起尾鳍", "fin_height", 0.1, [](Shaping& s, double a, int) { s.set("fin", 0.26 * a); });
        car("chrome_strakes", "侧面亮饰条", "strakes", 1, [](Shaping& s, double, int count) { s.set("strakes", std::max(1, count)); }, "count 1-6 (1)");
        car("character_line", "侧面一条利落的特征线，向后升起", "strake_rise", 0.05, [](Shaping& s, double a, int) {
            s.set("strakes", 1);
            s.set("strake_rise", 0.11 * a);
        });
        car("light_bar", "一条横贯全宽的细灯带（前后）", "lamp_gap", -0.3, [](Shaping& s, double, int) {
            s.shape("lamp", "slim");
            s.part("lamp.width", std::max(0.3, s.get("width") / 2 - 0.08));
            s.part("lamp.height", 0.035);
            s.part("lamp.cells", 1);
        }, "none");
        // Card 67E: the side profiles that make a language read from the side and three-quarters.
        car("wedge_line", "楔形线：引擎盖、肩线和后盖拉成一条从车头升到车尾的直线", "wedge_angle", 0.8, [](Shaping& s, double a, int) {
            s.set("wedge_line", std::min(1.0, a));
            s.add("deck", 0.1 * a);  // the line ends high at the tail
        });
        car("arc_roof", "一弓到底：车顶从车头一条弧线拱过座舱落到车尾", "screen_rake", -4, [](Shaping& s, double a, int) {
            s.set("arc_roof", std::min(1.0, a));
        });
        car("fender_line", "翼子板在前后轮上方隆起，高过引擎盖", "fender_peak", 0.03, [](Shaping& s, double a, int) {
            s.set("fender_rise_f", 0.07 * a);
            s.set("fender_rise_r", 0.05 * a);
        });
        car("hips", "后轮上方的后翼向上向外鼓起（臀线）", "flare_rear", 0.03, [](Shaping& s, double a, int) {
            s.set("fender_rise_r", std::max(s.get("fender_rise_r"), 0.08 * a));
            s.set("flare_rear", std::max(s.get("flare_rear"), 0.04 * a));
        });
        car("long_line", "一条贯穿车身全长的利落折线", "strakes", 1, [](Shaping& s, double a, int) {
            s.set("strakes", 1);
            s.set("strake_long", 2);
            s.set("strake_share", 0.84);
            s.set("strake_rise", 0.0 * a);
        });
        car("rising_cut", "从前轮后一刀斜切升到车尾的线", "strake_rise", 0.15, [](Shaping& s, double a, int) {
            s.set("strakes", 1);
            s.set("strake_long", 1);
            s.set("strake_share", 0.5);
            s.set("strake_rise", 0.26 * a);
        });
        car("door_line", "车门上一条利落的水平线", "strakes", 1, [](Shaping& s, double, int) {
            s.set("strakes", 1);
            s.set("strake_long", 0);
            s.set("strake_share", 0.5);
            s.set("strake_rise", 0);
        }, "none");
        car("aero_wheels", "封闭的平盘空气动力轮", "wheel_spokes", -4, [](Shaping& s, double, int) { s.shape("wheel", "disc"); }, "none");
        car("wire_wheels", "细密的钢丝辐条轮", "wheel_spokes", 10, [](Shaping& s, double, int) {
            s.shape("wheel", "wire");
            s.part("wheel.spokes", 24);
        }, "none");
        car("closed_grille", "封闭光顺的车头，没有格栅开口", "grille_open", -1, [](Shaping& s, double, int) { s.shape("grille", "closed"); }, "none");
        car("flush_handles", "门把手和车身齐平", "handle_depth", -0.005, [](Shaping& s, double, int) { s.shape("handle", "flush"); }, "none");
        car("round_lamps", "圆灯", "lamp_aspect", -2, [](Shaping& s, double, int) {
            s.shape("lamp", "round");
            s.part("lamp.cells", 2);
            s.part("lamp.width", 0.24);
            s.part("lamp.height", 0.12);
        }, "none");
        car("slim_lamps", "细长的灯带", "lamp_aspect", 1, [](Shaping& s, double, int) {
            s.shape("lamp", "slim");
            s.part("lamp.width", 0.44);
            s.part("lamp.height", 0.045);
        }, "none");
        // ---- aircraft
        air("swept_wing", "机翼和尾翼后掠", "sweep", 8, "airliner", [](Shaping& s, double a, int) {
            s.set("sweep", 20 + 16 * a);
            s.set("tail_sweep", 26 + 16 * a);
        });
        air("straight_wing", "平直不后掠的梯形翼", "sweep", -15, "airliner", [](Shaping& s, double, int) {
            s.set("sweep", 1);
            s.set("tail_sweep", 6);
            s.set("tip_chord", std::max(s.get("tip_chord"), 0.55 * s.get("root_chord")));
        });
        air("high_aspect_wing", "细长的大展弦比机翼", "aspect_ratio", 1.5, "airliner", [](Shaping& s, double a, int) {
            s.set("span", s.get("span") * (1 + 0.25 * a));
            s.set("root_chord", s.get("root_chord") * (1 - 0.16 * a));
            s.set("tip_chord", s.get("tip_chord") * (1 - 0.22 * a));
        });
        air("winglets", "翼梢上翘的小翼", "winglets", 2, "airliner", [](Shaping& s, double a, int) {
            s.set("winglet", std::clamp(0.06 * s.get("span") * a, 0.25, 3.0));
        });
        air("t_tail", "平尾装在垂尾顶上", "htail_height", 0.5, "airliner", [](Shaping& s, double, int) { s.set("htail_z", 1); });
        air("slender_fuselage", "机身更细长", "fineness", 1, "airliner", [](Shaping& s, double a, int) { s.set("fuselage_d", s.get("fuselage_d") * (1 - 0.12 * a)); });
        air("blunt_nose", "圆钝的机头（星形发动机罩）", "nose_bluntness", 0.2, "light-aircraft", [](Shaping& s, double a, int) {
            s.set("nose_blunt", std::clamp(a, 0.0, 1.0));
        });
        // ---- boats
        boat("deep_v", "深 V 船底：斜升角一路到船尾都大", "deadrise", 5, [](Shaping& s, double a, int) {
            s.set("deadrise", std::clamp(s.get("deadrise") + 7 * a, 2.0, 28.0));
        });
        boat("plumb_bow", "直立的首柱", "stem_rake", -0.005, [](Shaping& s, double, int) { s.set("stem_rake", 0); }, "none");
        boat("raked_stem", "前倾的首柱：船首伸出水面", "stem_rake", 0.02, [](Shaping& s, double a, int) { s.set("stem_rake", std::clamp(0.9 * a, 0.0, 1.0)); });
        boat("sheer_spring", "舷线向船首翘起", "sheer_spring", 0.12, [](Shaping& s, double a, int) { s.set("sheer_spring", 0.15 + 0.45 * a); });
        boat("flat_sheer", "近乎平直的舷线", "sheer_spring", -0.05, [](Shaping& s, double, int) { s.set("sheer_spring", 0.02); }, "none");
        boat("planking", "船侧的船板线", "strakes", 3, [](Shaping& s, double, int count) { s.set("planks", count > 0 ? count : 4); }, "count 1-10 (4)");
        boat("low_freeboard", "低干舷：船体贴着水面", "freeboard_ratio", -0.005, [](Shaping& s, double a, int) {
            s.set("freeboard", s.get("freeboard") * (1 - 0.2 * a));
        });
        return d;
    }();
    return defs;
}

const MoveDef* moveDef(const std::string& name)
{
    for (const MoveDef& m : moveDefs())
        if (m.info.name == name) return &m;
    return nullptr;
}

// The English lines are the schema's (data/vehicles/schema.json "moves", written by tools/vehicles/languages.py).
std::string moveWhat(const std::string& name)
{
    if (const Json* mv = library().schema().get("moves"))
        if (const Json* w = mv->get(name); w && w->isString()) return w->s;
    return name;
}

// The run's carried state on the executor.
struct VehicleState : dn::form::Carried {
    std::map<std::string, double> num, pv;
    std::set<std::string> moved;
    std::vector<std::string> notes, steps;
    std::string family, form;
    Params prm;
};

}  // namespace

const std::vector<LanguageMove>& languageMoves()
{
    static const std::vector<LanguageMove> v = [] {
        std::vector<LanguageMove> out;
        for (const MoveDef& m : moveDefs()) {
            LanguageMove x = m.info;
            x.what = moveWhat(x.name);
            out.push_back(x);
        }
        return out;
    }();
    return v;
}

const LanguageMove* languageMove(const std::string& name)
{
    for (const LanguageMove& m : languageMoves())
        if (m.name == name) return &m;
    return nullptr;
}

std::string languageMovesText()
{
    std::ostringstream o;
    o << "Vehicle form language moves (" << languageMoves().size() << "; a language's language.moves runs them in order on the package's numbers and parts before the body is built):";
    std::string fam;
    for (const LanguageMove& m : languageMoves()) {
        if (m.family != fam) o << "\n  " << (fam = m.family) << ":";
        o << "\n    " << m.name << " - " << m.what << " (" << m.whatZh << "); " << m.params << "; check: " << m.measure << (m.change > 0 ? " +" : " ") << m.change << " on " << m.test;
    }
    return o.str();
}

bool applyMove(const std::string& move, double amount, int count, const Params& prm, const std::string& family, std::map<std::string, double>& num,
               std::map<std::string, double>& partValues, std::string& why)
{
    const MoveDef* d = moveDef(move);
    if (!d) return why = "no move \"" + move + "\" (Vehicle Language=moves lists them)", false;
    if (d->info.family != family) return why = "the " + move + " move shapes " + (d->info.family == "car" ? std::string("cars") : d->info.family == "aircraft" ? "aircraft" : "boats") + ", not this " + family, false;
    std::set<std::string> moved;
    std::vector<std::string> notes;
    Shaping s;
    s.num = &num, s.pv = &partValues, s.prm = &prm, s.family = family, s.moved = &moved, s.notes = &notes;
    if (const Json* pk = layer(prm.category, "package")) s.form = pk->str("form");
    d->fn(s, amount, count);
    return true;
}

void ensureLanguageMoves()
{
    static std::once_flag once;
    std::call_once(once, [] {
        // The earlier tables first (the shared table only grows, before any vehicle run holds a move of it).
        dn::jewelry::moves::ensureRegistered();
        for (const MoveDef& def : moveDefs()) {
            dn::form::MoveKind k;
            k.op = std::string(kMovePrefix) + def.info.name;
            k.what = moveWhat(def.info.name) + " [vehicle: Vehicle Language=moves]";
            k.whatZh = def.info.whatZh;
            k.arch = true;  // not one of the form languages' moves (left out of their list)
            const MoveFn fn = def.fn;
            const LanguageMove info = def.info;
            k.translate = [fn, info](const dn::form::MoveContext& mc) {
                dn::form::MoveExpansion e;
                const auto* cur = dynamic_cast<const VehicleState*>(mc.carried.get());
                if (!cur) {
                    e.gap = "a vehicle move shapes a package being made (Vehicle Language=, a form language's language.moves)";
                    return e;
                }
                if (cur->family != info.family) {
                    e.skip = "the " + info.name + " move shapes " + (info.family == "car" ? std::string("cars") : info.family == "aircraft" ? "aircraft" : "boats") +
                             ", not this " + cur->family;
                    return e;
                }
                auto next = std::make_shared<VehicleState>(*cur);
                Shaping s;
                s.num = &next->num, s.pv = &next->pv, s.prm = &next->prm, s.family = next->family, s.form = next->form, s.moved = &next->moved,
                s.notes = &next->notes;
                const double amount = mc.move->num("amount", 1);
                const int count = int(std::lround(mc.move->num("count", 0)));
                const size_t notes = next->notes.size();
                fn(s, amount, count);
                std::string line = info.name;
                if (std::fabs(amount - 1) > 1e-9) line += " x" + f2(amount, 2);
                line += ": ";
                for (size_t i = 0; i < s.did.size(); ++i) line += (i ? ", " : "") + s.did[i];
                if (s.did.empty()) line += "nothing to change";
                next->steps.push_back(line);
                e.summary = line;
                for (size_t i = notes; i < next->notes.size(); ++i) e.notes.push_back(next->notes[i]);
                e.carriedAfter = next;
                return e;
            };
            dn::form::registerMove(std::move(k));
        }
    });
}

// ---------------------------------------------------------------- the languages

std::vector<std::string> languageIds()
{
    std::vector<std::string> out;
    for (const std::string& id : library().libraryIds())
        if (isLanguageEntry(id)) out.push_back(id);
    return out;
}

std::string languageOf(const std::string& name)
{
    const std::string id = library().idByName(name);
    return isLanguageEntry(id) ? id : std::string();
}

std::vector<std::string> languageGroups()
{
    static const std::vector<std::string> order = {"car-round", "car-angular", "car-regions", "air-period", "boat-period"};
    std::vector<std::string> out = order;
    for (const std::string& id : languageIds())
        if (const Json* a = layer(id, "about")) {
            const std::string g = a->str("group");
            if (!g.empty() && std::find(out.begin(), out.end(), g) == out.end()) out.push_back(g);
        }
    return out;
}

std::vector<std::string> languageGroupMembers(const std::string& group)
{
    std::vector<std::string> out;
    for (const std::string& id : languageIds())
        if (const Json* a = layer(id, "about"); a && a->str("group") == group) out.push_back(id);
    return out;
}

std::vector<std::string> languageApplies(const std::string& id)
{
    const Json* l = layer(id, "language");
    return strings(l ? l->get("applies") : nullptr);
}

std::vector<std::string> languageTests(const std::string& id)
{
    const Json* l = layer(id, "language");
    return strings(l ? l->get("test") : nullptr);
}

std::string languageText(const std::string& id)
{
    const Json* w = written(id);
    if (!w || !isLanguageEntry(id)) return "no form language \"" + id + "\" (Vehicle Language=List names them)";
    const Json* a = w->get("about");
    const Json* l = w->get("language");
    std::ostringstream o;
    o << a->str("name") << " (" << a->str("name_zh") << "; " << a->str("period") << ", " << a->str("region") << "): " << a->str("summary");
    o << "\n  applies to:";
    for (const std::string& c : languageApplies(id)) o << " " << c;
    o << "; tested on:";
    for (const std::string& c : languageTests(id)) o << " " << c;
    o << "\n  signature: " << (l ? l->str("signature") : std::string());
    for (const std::string& s : strings(a->get("principles"))) o << "\n  principle: " << s;
    if (const Json* mv = l ? l->get("moves") : nullptr)
        for (const Json& m : mv->items) {
            o << "\n  move " << m.str("move");
            if (const Json* am = m.get("amount")) o << " x" << f2(am->n, 2);
            if (const Json* c = m.get("count")) o << " count " << int(c->n);
            o << ": " << moveWhat(m.str("move"));
        }
    if (const Json* r = w->get("recognition"))
        if (const Json* c = r->get("criteria"))
            for (const Json& x : c->items) {
                o << "\n  criterion " << x.str("measure");
                if (const Json* v = x.get("min")) o << " >= " << v->n;
                if (const Json* v = x.get("max")) o << " <= " << v->n;
                o << ": " << x.str("what");
            }
    for (const std::string& s : strings(a->get("differs_from"))) o << "\n  " << s;
    for (const std::string& s : strings(a->get("references"))) o << "\n  reference: " << s;
    return o.str();
}

std::string languagesListText()
{
    std::ostringstream o;
    o << "Vehicle form languages (Vehicle Type=ID Language=ID; Language=moves lists the moves, Describe=ID one language):";
    for (const std::string& g : languageGroups()) {
        const auto ms = languageGroupMembers(g);
        if (ms.empty()) continue;
        o << "\n  " << g << ":";
        for (const std::string& id : ms) {
            const Json* a = layer(id, "about");
            o << "\n    " << id << " - " << (a ? a->str("name") + " " + a->str("name_zh") + " (" + a->str("period") + "): " + a->str("summary") : std::string());
        }
    }
    return o.str();
}

bool applyLanguage(const std::string& language, const Params& prm, const std::string& family, std::map<std::string, double>& num, LanguageRun& run,
                   std::string& why)
{
    const std::string id = languageOf(language);
    if (id.empty()) return why = "no form language \"" + language + "\" (Vehicle Language=List names them)", false;
    const auto applies = languageApplies(id);
    if (std::find(applies.begin(), applies.end(), prm.category) == applies.end()) {
        why = "the " + id + " language shapes ";
        for (size_t i = 0; i < applies.size(); ++i) why += (i ? (i + 1 == applies.size() ? " or " : ", ") : "") + applies[i];
        why += ", not a " + prm.category;
        return false;
    }
    run.id = id;
    ensureLanguageMoves();
    Json list = Json::array();
    if (const Json* l = layer(id, "language"))
        if (const Json* mv = l->get("moves"))
            for (const Json& m : mv->items) {
                Json o = m;
                o.set("op", Json::string(std::string(kMovePrefix) + m.str("move")));
                list.push(o);
            }
    auto st = std::make_shared<VehicleState>();
    st->num = num;
    st->family = family;
    st->prm = prm;
    if (const Json* pk = layer(prm.category, "package")) st->form = pk->str("form");
    dn::form::RunOptions ro;
    ro.carried = st;
    ro.stepSeconds = 0;  // the moves only change numbers: quick
    ro.totalSeconds = 0;
    static const std::shared_ptr<const ON_Brep> standIn = [] {
        const P c[8] = {P(0, 0, 0), P(1, 0, 0), P(1, 1, 0), P(0, 1, 0), P(0, 0, 1), P(1, 0, 1), P(1, 1, 1), P(0, 1, 1)};
        return std::shared_ptr<const ON_Brep>(ON_BrepBox(c));
    }();
    const dn::form::MovesRun r = dn::form::runMoves(*standIn, list, Json::object(), ro);
    auto fin = std::dynamic_pointer_cast<const VehicleState>(r.carried);
    if (!fin) fin = st;
    num = fin->num;
    run.partValues = fin->pv;
    run.moved = fin->moved;
    run.steps = fin->steps;
    run.notes = fin->notes;
    for (const auto& s : r.steps)
        if (s.status == "gap" || s.status == "failed" || s.status == "skipped") {
            const std::string mv = s.op.rfind(kMovePrefix, 0) == 0 ? s.op.substr(std::string(kMovePrefix).size()) : s.op;
            run.notes.push_back(mv + ": " + s.status + (s.why.empty() ? std::string() : " (" + s.why + ")"));
        }
    if (!r.error.empty()) return why = r.error, false;
    return true;
}

// ---------------------------------------------------------------- measures

namespace {

// Points sampled over a shell's surfaces that run most of its length (the body's own surface, not an arch's cylinder),
// untrimmed: the body as its sections make it.
struct Cloud {
    std::vector<P> pts;
    ON_BoundingBox box;
    void add(const ON_Brep& b, double minRun)
    {
        for (int i = 0; i < b.m_S.Count(); ++i) {
            const ON_Surface* s = b.m_S[i];
            if (!s) continue;
            const ON_BoundingBox sb = s->BoundingBox();
            if (sb.m_max.x - sb.m_min.x < minRun) continue;
            if (s->IsPlanar(nullptr, 1e-3)) continue;  // a cut's face (a convertible's cockpit, a bed): not the skin
            const ON_Interval du = s->Domain(0), dv = s->Domain(1);
            const int nu = 220, nv = 160;
            for (int a = 0; a <= nu; ++a)
                for (int c = 0; c < nv; ++c) {
                    const P q = s->PointAt(du.ParameterAt(double(a) / nu), dv.ParameterAt(double(c) / nv));
                    pts.push_back(q);
                    box.Set(q, true);
                }
        }
    }
    bool ok() const { return pts.size() > 100; }
    // Over x in [x0, x1]: the largest |y| (optionally only where z is in [zLo, zHi]), the top, the bottom.
    double maxY(double x0, double x1, double zLo = -1e9, double zHi = 1e9) const
    {
        double m = -1;
        for (const P& q : pts)
            if (q.x >= x0 && q.x <= x1 && q.z >= zLo && q.z <= zHi) m = std::max(m, std::fabs(q.y));
        return m;
    }
    double topZ(double x0, double x1, double yLo = 0, double yHi = 1e9) const
    {
        double m = -1e9;
        for (const P& q : pts)
            if (q.x >= x0 && q.x <= x1 && std::fabs(q.y) >= yLo && std::fabs(q.y) <= yHi) m = std::max(m, q.z);
        return m;
    }
    double botZ(double x0, double x1) const
    {
        double m = 1e9;
        for (const P& q : pts)
            if (q.x >= x0 && q.x <= x1) m = std::min(m, q.z);
        return m;
    }
};

const Part* partNamed(const Package& p, const std::string& role, const std::string& name)
{
    for (const Part& x : p.parts)
        if (x.role == role && x.name == name && x.geometry) return &x;
    return nullptr;
}

ON_BoundingBox boxOf(const Part* x) { return x && x->geometry ? x->geometry->BoundingBox() : ON_BoundingBox(); }

bool startsWith(const std::string& s, const std::string& p) { return s.rfind(p, 0) == 0; }

}  // namespace

void languageMeasures(const Package& p, std::map<std::string, double>& m)
{
    const bool car = p.family == "car", air = p.family == "aircraft", boat = p.family == "boat";
    if (!car && !air && !boat) return;
    // Trim lines (car strakes, a boat's planks): each side's.
    int trims = 0;
    double rise = 0;
    for (const Part& x : p.parts)
        if (x.role == "trim" && x.name.size() > 5 && x.name.compare(x.name.size() - 5, 5, " left") == 0 && x.name.find("pillar") == std::string::npos) {
            ++trims;
            // A strip (ruled between two lines along the body): its two ends' heights, the rear end's over the front's.
            const ON_Brep* b = ON_Brep::Cast(x.geometry.get());
            if (const ON_Surface* s = b && b->m_S.Count() ? b->m_S[0] : nullptr) {
                const ON_Interval du = s->Domain(0), dv = s->Domain(1);
                const P a = s->PointAt(du[0], dv.Mid()), c = s->PointAt(du[1], dv.Mid());
                rise += a.x < c.x ? a.z - c.z : c.z - a.z;
            }
        }
    if (car || boat) {
        m["strakes"] = trims;
        m["strake_rise"] = trims ? rise / trims : 0;
    }
    const char* shellName = car ? "body" : air ? "fuselage" : "hull";
    const Part* shell = partNamed(p, "shell", shellName);
    const ON_Brep* sb = shell ? ON_Brep::Cast(shell->geometry.get()) : nullptr;
    Cloud cl;
    if (sb) {
        const ON_BoundingBox b = sb->BoundingBox();
        cl.add(*sb, 0.4 * (b.m_max.x - b.m_min.x));
    }
    // Card 67F: a car's glasshouse is its own surface on the belt (the greenhouse): measured with the body.
    if (car)
        if (const Part* g = partNamed(p, "shell", "greenhouse"))
            if (const ON_Brep* gb = ON_Brep::Cast(g->geometry.get())) cl.add(*gb, 0.0);
    if (air) {
        int winglets = 0;
        for (const Part& x : p.parts) winglets += x.role == "shell" && startsWith(x.name, "winglet");
        m["winglets"] = winglets;
        if (cl.ok()) {
            const double L = cl.box.m_max.x - cl.box.m_min.x, R = cl.maxY(cl.box.m_min.x, cl.box.m_max.x);
            const double x = cl.box.m_max.x - L / 20;
            if (R > 0) m["nose_bluntness"] = cl.maxY(x - 0.01 * L, x + 0.01 * L) / R;
        }
        return;
    }
    if (boat) {
        if (!cl.ok()) return;
        const double L = cl.box.m_max.x - cl.box.m_min.x, fb = std::max(0.05, p.n("freeboard"));
        // The stem: its top's foremost point ahead of its foremost point at or under the waterline.
        double xTop = -1e9, xWl = -1e9;
        for (const P& q : cl.pts) {
            xTop = std::max(xTop, q.x);
            if (q.z <= 0.0) xWl = std::max(xWl, q.x);
        }
        if (L > 0 && xWl > -1e8) m["stem_rake"] = (xTop - xWl) / L;
        // The sheer (the deck's edge, outside 70 % of the half beam) near the bow over amidships.
        auto sheerAt = [&](double t) {
            const double x = cl.box.m_min.x + t * L, dx = 0.015 * L;
            const double hw = cl.maxY(x - dx, x + dx);
            return cl.topZ(x - dx, x + dx, 0.7 * hw, 1e9);
        };
        m["sheer_spring"] = (sheerAt(0.93) - sheerAt(0.5)) / fb;
        return;
    }
    // Cars.
    const double fa = p.n("wheelbase"), d = p.n("wheel_d");
    const Part* env = nullptr;
    for (const Part& x : p.parts)
        if (x.role == "body" && x.geometry) env = &x;
    const ON_BoundingBox eb = boxOf(env);
    const double W2 = eb.IsValid() ? (eb.m_max.y - eb.m_min.y) / 2 : p.n("width") / 2;
    if (cl.ok()) {
        const double x0 = cl.box.m_min.x, x1 = cl.box.m_max.x, L = x1 - x0, H = cl.box.m_max.z - cl.box.m_min.z, dx = 0.04;
        // The top's rise from a twelfth in from the nose to a twelfth in from the tail.
        const double xn = x1 - L / 12, xt = x0 + L / 12;
        const double zn = cl.topZ(xn - dx, xn + dx), zt = cl.topZ(xt - dx, xt + dx);
        m["wedge_angle"] = std::atan2(zt - zn, xn - xt) * 180 / kPi;
        const double belt = p.n("belt");
        // Widths at the axles and between them below the belt, against the envelope's half width.
        const double yMid = cl.maxY(fa / 2 - dx, fa / 2 + dx, -1e9, belt);
        m["waist_pinch"] = W2 - yMid;
        m["flare_front"] = cl.maxY(fa - dx, fa + dx, -1e9, belt) - W2;
        m["flare_rear"] = cl.maxY(-dx, dx, -1e9, belt) - W2;
        // The tail: its height 4 cm in over the height; its half width an eighth in over the half width.
        const double xf = x0 + 0.04, tTop = cl.topZ(xf - 0.02, xf + 0.02), tBot = cl.botZ(xf - 0.02, xf + 0.02);
        if (H > 0 && tTop > tBot) m["tail_face"] = (tTop - tBot) / H;
        const double xe = x0 + L / 16;
        m["tail_taper"] = W2 > 0 ? cl.maxY(xe - dx, xe + dx) / W2 : 0;
        // The nose's plan corners: the half width a 25th of the length in from the nose over the half width.
        const double xc = x1 - L / 25;
        m["plan_corner"] = W2 > 0 ? cl.maxY(xc - 0.02, xc + 0.02) / W2 : 0;
        // The bonnet's centre over it a third of the width out, midway along it.
        const double cowl = fa - p.n("cowl"), xh = (cowl + x1 - 0.2) / 2;
        if (xh < x1 - 0.1 && xh > cowl) m["hood_crown"] = cl.topZ(xh - dx, xh + dx, 0, 0.05) - cl.topZ(xh - dx, xh + dx, W2 * 0.62, W2 * 0.72);
        // Card 67E: the wings over the front wheels above the bonnet's centre (coachbuilt wings), the rear wings over the
        // rear wheels above the waist (a muscle car's hips).
        m["fender_peak"] = cl.topZ(fa - 0.25, fa + 0.25, 0.55 * W2, 0.95 * W2) - cl.topZ(fa - 0.25, fa + 0.25, 0, 0.05);
        m["rear_hip"] = cl.topZ(-0.25, 0.25, 0.55 * W2, 0.95 * W2) - cl.topZ(fa / 2 - 0.2, fa / 2 + 0.2, 0.55 * W2, 0.95 * W2);
        // The section across the bonnet, midway along it, bottom to top: its area over its box (half section, bins up
        // the side): a flat-sided, flat-topped section with tight corners is near 1, a round one lower.
        if (const double xm = (fa - p.n("cowl") + x1 - 0.2) / 2; xm > fa - p.n("cowl")) {
            const double zb = cl.botZ(xm - dx, xm + dx), zl = cl.topZ(xm - dx, xm + dx);
            const int bins = 16;
            std::vector<double> ys(bins, -1);
            for (int i = 0; i < bins; ++i) {
                const double za = zb + (zl - zb) * i / bins, zc = zb + (zl - zb) * (i + 1) / bins;
                ys[size_t(i)] = cl.maxY(xm - dx, xm + dx, za, zc);
            }
            // Bins no sample fell in: between their neighbours.
            for (int i = 0; i < bins; ++i) {
                if (ys[size_t(i)] >= 0) continue;
                int a = i - 1, b = i + 1;
                while (a >= 0 && ys[size_t(a)] < 0) --a;
                while (b < bins && ys[size_t(b)] < 0) ++b;
                const double ya = a >= 0 ? ys[size_t(a)] : 0, yb = b < bins ? ys[size_t(b)] : ya;
                ys[size_t(i)] = a >= 0 && b < bins ? ya + (yb - ya) * (i - a) / double(b - a) : (a >= 0 ? ya : yb);
            }
            double area = 0, widest = 0;
            for (double y : ys) area += std::max(0.0, y), widest = std::max(widest, y);
            if (widest > 0) m["section_fullness"] = area / (bins * widest);
        }
        // The roof's half width (where the top is within 5 cm of its highest) over the body's, amidships the cabin;
        // at the cabin's rear over its front.
        const double rf = fa - p.n("roof_front"), rr = fa - p.n("roof_rear");
        auto roofHalf = [&](double x) {
            const double top = cl.topZ(x - dx, x + dx);
            double y = 0;
            for (const P& q : cl.pts)
                if (q.x >= x - dx && q.x <= x + dx && q.z >= top - 0.05) y = std::max(y, std::fabs(q.y));
            return y;
        };
        if (rf - rr > 0.3 && p.n("roof") > belt + 0.05) {
            const double xc = (rf + rr) / 2, wc = cl.maxY(xc - dx, xc + dx);
            if (wc > 0) m["tumblehome_ratio"] = roofHalf(xc) / wc;
            const double front = roofHalf(rf - 0.12);
            if (front > 0) m["glass_taper"] = roofHalf(rr + 0.12) / front;
        }
        // Fins over the body beside them.
        double fin = 0;
        for (const Part& x : p.parts)
            if (x.role == "shell" && startsWith(x.name, "tailfin")) {
                const ON_BoundingBox fb = boxOf(&x);
                const double y = std::fabs(fb.Center().y);
                fin = std::max(fin, fb.m_max.z - cl.topZ(fb.m_min.x, fb.m_max.x, y - 0.12, y + 0.12));
            }
        m["fin_height"] = std::max(0.0, fin);
    }
    // The windscreen's rake; the rear pillar between the side glass and the rear glass.
    if (const Part* ws = partNamed(p, "window", "windscreen")) {
        const ON_BoundingBox b = boxOf(ws);
        if (b.m_max.x - b.m_min.x > 1e-3) m["screen_rake"] = std::atan2(b.m_max.z - b.m_min.z, b.m_max.x - b.m_min.x) * 180 / kPi;
        // Card 67F: a windscreen bowed forward in plan (its corners behind its middle): read along its middle.
        if (const ON_Brep* wb = ON_Brep::Cast(ws->geometry.get()); wb && wb->m_F.Count() == 1 && partNamed(p, "shell", "greenhouse"))
            if (const ON_Surface* s = wb->m_F[0].SurfaceOf()) {
                P lo(0, 0, 1e300), hi(0, 0, -1e300);
                for (int i = 0; i <= 40; ++i)
                    for (int j = 0; j <= 40; ++j) {
                        const P q = s->PointAt(s->Domain(0).ParameterAt(i / 40.0), s->Domain(1).ParameterAt(j / 40.0));
                        if (std::fabs(q.y) > 0.1) continue;
                        if (q.z < lo.z) lo = q;
                        if (q.z > hi.z) hi = q;
                    }
                if (hi.z > lo.z + 0.05 && lo.x > hi.x) m["screen_rake"] = std::atan2(hi.z - lo.z, lo.x - hi.x) * 180 / kPi;
            }
    }
    const Part* sg = partNamed(p, "window", "side glass left");
    // Card 67F: the side glass is in panes between the pillars: the rearmost one; a blacked-out rear pillar reads as
    // glass (a floating roof).
    double blackRear = 1e300;
    for (const Part& x : p.parts) {
        if (x.name.size() < 6 || x.name.compare(x.name.size() - 5, 5, " left") != 0 || !x.geometry) continue;
        if (x.role == "window" && x.name.find("glass") != std::string::npos && x.name != "rear glass" && x.name != "windscreen")
            if (!sg || boxOf(&x).m_min.x < boxOf(sg).m_min.x) sg = &x;
        if (x.role == "trim" && x.name.find("pillar black") != std::string::npos) blackRear = std::min(blackRear, boxOf(&x).m_min.x);
    }
    if (sg) {
        ON_BoundingBox s = boxOf(sg);
        if (blackRear < s.m_min.x) s.m_min.x = blackRear;
        const Part* rg = partNamed(p, "window", "rear glass");
        const double rearFoot = rg ? boxOf(rg).m_min.x : (cl.ok() ? cl.box.m_min.x : s.m_min.x);
        m["c_pillar"] = std::max(0.0, s.m_min.x - rearFoot);
    }
    // Wheels behind the body's side (skirts): rays from beside the car at the tyre's outer face. Casting meshes the body
    // (slow), so only a body made with skirts is looked at; without them every arch is cut (none skirted).
    if (p.n("spats", 0) <= 0.5) m["skirted_wheels"] = 0;
    else {
        int skirted = 0;
        for (const Part& w : p.parts) {
            if (w.role != "wheel" || !w.geometry) continue;
            const ON_BoundingBox wb = w.geometry->BoundingBox();
            const bool left = wb.Center().y > 0;
            const P target(wb.Center().x, left ? wb.m_max.y : wb.m_min.y, wb.Center().z);
            const V dir(0, left ? -1 : 1, 0);
            bool blocked = false;
            for (const Part& s : p.parts)
                if (s.role == "shell" && !s.hidden)
                    if (const ON_Brep* b = ON_Brep::Cast(s.geometry.get())) {
                        const double t = rayToBrep(*b, target - dir * 3.0, dir, 3.0);
                        if (t >= 0 && t < 3.0 - 0.01) blocked = true;
                    }
            skirted += blocked;
        }
        m["skirted_wheels"] = skirted;
    }
    // Card 67E: the wheels' spokes (a covered aero wheel: 0).
    if (auto ws = p.fittedShapes.find("wheels"); ws != p.fittedShapes.end())
        m["wheel_spokes"] = ws->second == "disc" ? 0.0 : (p.fittedValues.count("wheels.spokes") ? p.fittedValues.at("wheels.spokes") : 5.0);
    // Lamps, grille, handles (card 67C's parts).
    if (const Part* hl = partNamed(p, "fitting", "headlamps")) {
        // One lamp: the faces on the left side. Its run across (in plan: a lamp on a rounded corner runs aslant) over its
        // height; the gap between the two lamps' inner ends over the width (a light bar: none).
        if (const ON_Brep* br = ON_Brep::Cast(hl->geometry.get())) {
            ON_BoundingBox one;
            for (int i = 0; i < br->m_F.Count(); ++i) {
                const ON_BoundingBox fb = br->m_F[i].BoundingBox();
                if (fb.Center().y > 0.002) one.Union(fb);
            }
            if (one.IsValid() && W2 > 0) m["lamp_gap"] = std::max(0.0, one.m_min.y) / W2;
        }
        // A lamp (a round lamp's cell) as made: its width over its height (on a rounded corner its box runs aslant).
        auto fv = [&](const char* k) {
            auto it = p.fittedValues.find(std::string("headlamps.") + k);
            return it == p.fittedValues.end() ? 0.0 : it->second;
        };
        auto fs = p.fittedShapes.find("headlamps");
        const double w = fv("width"), h = fv("height"), cells = std::max(1.0, fv("cells"));
        if (h > 0 && fs != p.fittedShapes.end()) m["lamp_aspect"] = (fs->second == "round" ? w / cells : w) / h;
    }
    // Card 67F: an open grille's bars are their own part.
    if (const Part* g = partNamed(p, "fitting", "grille")) m["grille_open"] = dn::form::pieceCount(*g->geometry) > 7 || partNamed(p, "fitting", "grille bars") ? 1 : 0;
    if (const Part* h = partNamed(p, "fitting", "door handles left")) {
        const ON_BoundingBox b = boxOf(h);
        m["handle_depth"] = b.m_max.y - b.m_min.y;
    }
    (void)d;
}

}  // namespace dn::vehicle
