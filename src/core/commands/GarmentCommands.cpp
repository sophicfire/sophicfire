// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 68A (docs/commands/batch68_garments.md, "68A"):
// - Mannequin: a parametric body to drape garments on (core/Mannequin.h): Body=Woman|Man|Child, System=GB|EU|US and Size= from
//   data/garment/sizes.json (the body's test size when none is given), or the measures typed (Height= Bust= Waist= Hip=
//   Shoulder= Arm= Leg=, cm), Pose=Stand|Walk|Sit|ArmsUp; then where it stands (Enter: the origin). One SubD on the 人台
//   layer with its measuring lines (bust, waist, hip, shoulders, side seams, centre front and back), named <body>.bust ...
// - Fabric: the fabric preset of the selected pattern pieces (data/garment/fabrics.json): Preset=denim (typed alone too),
//   Preset=None clears it; Fabric List says the presets. The grain line of each piece sets its warp.
// Options are not remembered: each run starts from the woman's test size, standing, and no preset.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/Document.h"
#include "core/Fabric.h"
#include "core/Mannequin.h"
#include "core/Pattern.h"
#include "core/PointInput.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
std::pair<std::string, std::string> splitEq(const std::string& text)
{
    const auto eq = text.find('=');
    if (eq == std::string::npos) return {text, {}};
    return {text.substr(0, eq), text.substr(eq + 1)};
}
std::vector<std::string> words(const std::string& text)
{
    std::vector<std::string> out;
    std::string w;
    for (char c : text) {
        if (std::isspace((unsigned char)c)) {
            if (!w.empty()) out.push_back(w), w.clear();
        } else w += c;
    }
    if (!w.empty()) out.push_back(w);
    return out;
}
std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%g", std::round(v * 10) / 10);
    return b;
}
std::string capital(std::string s)
{
    if (!s.empty()) s[0] = char(std::toupper((unsigned char)s[0]));
    return s;
}

// ---- Mannequin ------------------------------------------------------------------------------------------------------------

class MannequinCommand : public Command {
public:
    const char* name() const override { return "Mannequin"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_s = {};
        if (const garment::SizeRow* r = garment::findSize("GB", "woman", "")) m_s = garment::specOf(*r);
        m_s.unitsPerCm = ON::UnitScale(ON::LengthUnitSystem::Centimeters, ctx.doc.units());
        std::string said;
        for (const std::string& w : words(args)) {
            const std::string s = apply(w);
            if (!s.empty()) said = s;
        }
        if (!said.empty() && said.rfind("Unknown", 0) == 0 && !ctx.optionsWaiting) return {Step::State::Cancelled, {}, said};
        return cont(prompt(), said);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            // A point typed ("0,0,0") is where it stands; anything else options.
            if (auto p = parsePoint(in.text); p && in.text.find('=') == std::string::npos) return make(ctx, *p);
            std::string said;
            for (const std::string& w : words(in.text)) {
                const std::string s = apply(w);
                if (!s.empty()) said = s;
            }
            return cont(prompt(), said);
        }
        if (in.kind == Input::Kind::Point) return make(ctx, in.point);
        if (in.kind == Input::Kind::Enter) return make(ctx, ON_3dPoint::Origin);
        return cont(prompt());
    }

    std::vector<OptionState> valuesUsed() const override { return options(); }

private:
    static std::optional<ON_3dPoint> parsePoint(const std::string& t)
    {
        std::vector<double> v;
        std::string cur;
        for (char c : t + ",") {
            if (c == ',') {
                auto n = parseNumber(cur);
                if (!n) return std::nullopt;
                v.push_back(*n), cur.clear();
            } else cur += c;
        }
        if (v.size() == 2) return ON_3dPoint(v[0], v[1], 0);
        if (v.size() == 3) return ON_3dPoint(v[0], v[1], v[2]);
        return std::nullopt;
    }

    std::vector<OptionState> options() const
    {
        return {{"Body", capital(m_s.body), {"Woman", "Man", "Child"}},
                {"System", m_s.system, {"GB", "EU", "US"}},
                {"Size", m_s.size.empty() ? "Custom" : m_s.size},
                {"Pose", garment::poseName(m_s.pose), {"Stand", "Walk", "Sit", "ArmsUp"}},
                {"Height", num(m_s.m.height)},
                {"Bust", num(m_s.m.bust)},
                {"Waist", num(m_s.m.waist)},
                {"Hip", num(m_s.m.hip)},
                {"Shoulder", num(m_s.m.shoulder)},
                {"Arm", num(m_s.m.arm)},
                {"Leg", num(m_s.m.leg)}};
    }

    Prompt prompt() const
    {
        Prompt p;
        p.text = "Where the mannequin stands (Enter: the origin)";
        p.options = options();
        return p;
    }

    // Applies "Name=value"; returns what to say (empty when fine).
    std::string apply(const std::string& w)
    {
        const auto [typed, value] = splitEq(w);
        const std::string n = lower(typed);
        if (n == "body") {
            const std::string b = garment::parseBody(value);
            if (b.empty()) return "Body is Woman, Man or Child.";
            m_s.body = b;
            return loadSize("");
        }
        if (n == "system") {
            std::string s = value;
            std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::toupper(c)); });
            if (s != "GB" && s != "EU" && s != "US") return "System is GB, EU or US.";
            m_s.system = s;
            return loadSize("");
        }
        if (n == "size") return loadSize(value);
        if (n == "pose") {
            auto p = garment::parsePose(value);
            if (!p) return "Pose is Stand, Walk, Sit or ArmsUp.";
            m_s.pose = *p;
            return {};
        }
        double* field = n == "height" ? &m_s.m.height : n == "bust" || n == "chest" ? &m_s.m.bust : n == "waist" ? &m_s.m.waist : n == "hip" ? &m_s.m.hip
                      : n == "shoulder" ? &m_s.m.shoulder : n == "arm" ? &m_s.m.arm : n == "leg" ? &m_s.m.leg : nullptr;
        if (field) {
            const auto v = parseNumber(value);
            if (!v || !(*v > 0)) return capital(n) + " is a length in cm.";
            *field = *v;
            m_s.size.clear();  // custom measures
            return {};
        }
        // A body or pose typed alone.
        if (value.empty()) {
            if (const std::string b = garment::parseBody(typed); !b.empty()) {
                m_s.body = b;
                return loadSize("");
            }
            if (auto p = garment::parsePose(typed)) {
                m_s.pose = *p;
                return {};
            }
        }
        return "Unknown input: \"" + w + "\" (options: Body, System, Size, Pose, Height, Bust, Waist, Hip, Shoulder, Arm, Leg)";
    }

    std::string loadSize(const std::string& size)
    {
        const garment::SizeRow* r = garment::findSize(m_s.system, m_s.body, size);
        if (!r) return "No size " + size + " for " + m_s.body + " in " + m_s.system + " (sizes: " + garment::sizeNames(m_s.system, m_s.body) + ").";
        const garment::Pose pose = m_s.pose;
        const double u = m_s.unitsPerCm;
        m_s = garment::specOf(*r);
        m_s.pose = pose, m_s.unitsPerCm = u;
        return {};
    }

    Step make(CommandContext& ctx, const ON_3dPoint& at)
    {
        m_s.at = at;
        std::string why;
        const auto made = garment::addMannequin(ctx.doc, m_s, &why);
        if (!made) return {Step::State::Cancelled, {}, "Mannequin: " + why};
        return {Step::State::Done, {}, "Mannequin " + made->name + ": " + garment::measuresLine(m_s, made->m)};
    }

    garment::MannequinSpec m_s;
};

// ---- Fabric ----------------------------------------------------------------------------------------------------------------

class FabricCommand : public Command {
public:
    const char* name() const override { return "Fabric"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_preset.clear();
        m_set = false;
        m_pieces.clear();
        for (const std::string& w : words(args)) {
            const auto [typed, value] = splitEq(w);
            if (lower(typed) == "list") return {Step::State::Cancelled, {}, listText()};
            const std::string s = apply(w);
            if (!s.empty()) return {Step::State::Cancelled, {}, s};
        }
        for (ObjectId id : ctx.doc.selected()) take(ctx.doc, id);
        if (m_set && !m_pieces.empty() && !ctx.optionsWaiting) return finish(ctx);
        return cont(prompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            for (const std::string& w : words(in.text)) {
                if (lower(w) == "list") return cont(prompt(), listText());
                const std::string s = apply(w);
                if (!s.empty()) return cont(prompt(), s);
            }
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Enter) {
            m_pieces.clear();
            for (ObjectId id : ctx.doc.selected()) take(ctx.doc, id);
            if (m_pieces.empty()) return cont(prompt(), "Select pattern pieces (or their 3D placements) first.");
            if (!m_set) return cont(prompt(), "Give a preset: " + garment::fabricIds() + ", or None.");
            return finish(ctx);
        }
        return cont(prompt());
    }

    std::vector<OptionState> valuesUsed() const override { return {{"Preset", m_set ? (m_preset.empty() ? "None" : m_preset) : "None"}}; }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Pattern pieces to give the fabric (Enter when done)";
        p.selectObjects = true;
        p.selectKinds = SelectCurves;
        std::vector<std::string> choices = {"None"};
        for (const garment::Fabric& f : garment::fabrics()) choices.push_back(f.id);
        p.options = {{"Preset", m_set ? (m_preset.empty() ? "None" : m_preset) : "None", choices}, {"List", {}}};
        return p;
    }

    static std::string listText()
    {
        std::string s = "Fabric presets (warp/weft/bias stiffness, bending length cm, g/m2, mm):";
        for (const garment::Fabric& f : garment::fabrics()) {
            char b[256];
            std::snprintf(b, sizeof b, " %s %s %.2f/%.2f/%.2f, %.1f cm, %.0f g/m2, %.2f mm;", f.id.c_str(), f.nameZh.c_str(), f.warp, f.weft, f.bias,
                          f.bendingLength, f.weight, f.thickness);
            s += b;
        }
        return s;
    }

    std::string apply(const std::string& w)
    {
        const auto [typed, value] = splitEq(w);
        const std::string v = lower(typed) == "preset" ? value : value.empty() ? typed : std::string();
        if (lower(typed) != "preset" && !value.empty()) return "Unknown option: " + typed + " (Preset, List)";
        if (lower(v) == "none" || lower(v) == "clear") {
            m_preset.clear(), m_set = true;
            return {};
        }
        const garment::Fabric* f = garment::findFabric(v);
        if (!f) return "No fabric preset \"" + v + "\" (presets: " + garment::fabricIds() + ", or None).";
        m_preset = f->id, m_set = true;
        return {};
    }

    void take(const Document& doc, ObjectId id)
    {
        const Object* o = doc.find(id);
        if (!o) return;
        if (!o->pattern) o = pieceOfProxy(doc, *o);
        if (o && o->pattern && std::find(m_pieces.begin(), m_pieces.end(), o->id) == m_pieces.end()) m_pieces.push_back(o->id);
    }

    Step finish(CommandContext& ctx)
    {
        int n = 0;
        std::string names;
        for (ObjectId id : m_pieces) {
            std::string why;
            if (setPieceProperties(ctx.doc, id, [&](PatternPiece& p) { p.fabric = m_preset; }, &why)) {
                ++n;
                names += (names.empty() ? "" : ", ") + ctx.doc.find(id)->pattern->name;
            }
        }
        if (n == 0) return {Step::State::Cancelled, {}, "No pattern piece was changed."};
        return {Step::State::Done, {}, (m_preset.empty() ? "Fabric cleared on " : "Fabric " + m_preset + " on ") + names};
    }

    std::string m_preset;
    bool m_set = false;
    std::vector<ObjectId> m_pieces;
};

}  // namespace

}  // namespace dn

DN_COMMAND("Mannequin", dn::MannequinCommand())
DN_COMMAND("Fabric", dn::FabricCommand())
