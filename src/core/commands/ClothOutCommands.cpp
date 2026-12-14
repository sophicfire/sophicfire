// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 63C (docs/commands/batch63_pattern_cloth.md, "63C 结果"): the cloth's results (core/ClothOut.h).
// - ClothBake: the shape set as one SubD (seams creased), or NURBS, thickened by each piece's thickness; linked to its pieces
//   and seams and made again in place. Pieces whose curves changed are draped again from their last cloth first.
// - ClothStretchMap: the cloth results coloured by how much each triangle is stretched (on, or off again).
// - PatternsOut: a surface or the cloth cut along its seams, each piece flattened (Squish) with seam allowance, notches, its
//   name and seam numbers, laid out on the 裁片 layer; typed File=<path.dxf> also writes them as DXF.
// Output, Thickness, Allowance and Notches are remembered: each run works on its own copy and writes it back when done.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <string>
#include <vector>

#include "core/ClothOut.h"
#include "core/Command.h"
#include "core/PointInput.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
std::string resolve(const std::string& typed, std::initializer_list<const char*> names)
{
    const std::string t = lower(typed);
    std::string best;
    for (const char* n : names) {
        const std::string l = lower(n);
        if (t == l) return n;
        if (t.size() >= 3 && l.rfind(t, 0) == 0 && (best.empty() || std::string(n).size() < best.size())) best = n;
    }
    return best;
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
bool yesWord(const std::string& v)
{
    const std::string l = lower(v);
    return l == "yes" || l == "y" || l == "true" || l == "on" || l == "1";
}
bool noWord(const std::string& v)
{
    const std::string l = lower(v);
    return l == "no" || l == "n" || l == "false" || l == "off" || l == "0";
}
std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}

struct BakeRemembered {
    bool nurbs = false;
    bool thickness = false;
};
BakeRemembered& bakeRemembered()
{
    static BakeRemembered r;
    return r;
}

struct PatternsRemembered {
    double allowance = 10;
    bool notches = true;
};
PatternsRemembered& patternsRemembered()
{
    static PatternsRemembered r;
    return r;
}

}  // namespace

// ---- ClothBake --------------------------------------------------------------------------------------------------------------

class ClothBakeCommand : public Command {
public:
    const char* name() const override { return "ClothBake"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (pieceObjects(ctx.doc).empty())
            return {Step::State::Cancelled, {}, "There are no pattern pieces: Pattern makes one from a closed planar curve, Seam sews two, ClothSim drapes them."};
        m_r = bakeRemembered();
        std::string said;
        for (const std::string& w : words(args)) {
            const std::string s = apply(w);
            if (!s.empty()) said = s;
        }
        return cont(prompt(), said);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            std::string said;
            for (const std::string& w : words(in.text)) {
                const std::string s = apply(w);
                if (!s.empty()) said = s;
            }
            return cont(prompt(), said);
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        ClothBakeOptions o;
        o.nurbs = m_r.nurbs, o.thickness = m_r.thickness, o.redrape = m_redrape;
        o.run.params = clothParams(ctx.doc);
        const ClothBakeResult r = bakeCloth(ctx.doc, o);
        if (!r.ok) return {Step::State::Cancelled, {}, "The shape could not be set: " + r.why};
        bakeRemembered() = m_r;
        ctx.doc.setSelection({r.object});
        return {Step::State::Done, {}, r.words};
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        p.text = "Set the cloth's shape as one piece (seams creased). Press Enter";
        p.options = {{"Output", m_r.nurbs ? "NURBS" : "SubD"}, {"Thickness", m_r.thickness ? "Yes" : "No"}, {"Redrape", m_redrape ? "Yes" : "No"}};
        return p;
    }

    std::string apply(const std::string& text)
    {
        const auto [typed, value] = splitEq(text);
        const std::string n = resolve(typed, {"Output", "Thickness", "Redrape", "SubD", "NURBS"});
        if (n.empty()) return "Unknown input: \"" + text + "\"";
        if (n == "SubD" || n == "NURBS") {
            m_r.nurbs = n == "NURBS";
            return {};
        }
        if (n == "Output") {
            if (value.empty()) m_r.nurbs = !m_r.nurbs;
            else if (lower(value) == "nurbs") m_r.nurbs = true;
            else if (lower(value) == "subd") m_r.nurbs = false;
            else return "Output is SubD or NURBS.";
            return {};
        }
        bool& flag = n == "Thickness" ? m_r.thickness : m_redrape;
        if (value.empty()) flag = !flag;
        else if (yesWord(value)) flag = true;
        else if (noWord(value)) flag = false;
        else return n + " is Yes or No.";
        return {};
    }

    BakeRemembered m_r;
    bool m_redrape = false;  // this run only
};

// ---- ClothStretchMap ---------------------------------------------------------------------------------------------------------

class ClothStretchMapCommand : public Command {
public:
    const char* name() const override { return "ClothStretchMap"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::vector<ObjectId> chosen;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && isClothResult(*o)) chosen.push_back(id);
        std::optional<bool> on;
        for (const std::string& w : words(args)) {
            const auto [typed, value] = splitEq(w);
            if (lower(typed) == "show" || lower(typed) == "on") on = value.empty() || yesWord(value);
            else if (lower(typed) == "off" || lower(typed) == "hide") on = false;
        }
        const ClothStretchRun r = setClothStretchMap(ctx.doc, chosen, on);
        if (r.shown + r.hidden == 0) return {Step::State::Cancelled, {}, r.words};
        return {Step::State::Done, {}, r.words};
    }

    Step input(CommandContext&, const Input&) override { return {Step::State::Cancelled, {}, {}}; }
};

// ---- PatternsOut -------------------------------------------------------------------------------------------------------------

class PatternsOutCommand : public Command {
public:
    const char* name() const override { return "PatternsOut"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_r = patternsRemembered();
        std::string said;
        for (const std::string& w : words(args)) {
            const std::string s = apply(w);
            if (!s.empty()) said = s;
        }
        for (ObjectId id : ctx.doc.selected())
            if (takes(ctx.doc, id)) m_from.push_back(id);
        m_chose = !m_from.empty();
        if (m_from.empty() && !hasCloth(ctx.doc)) {
            m_asking = true;
            return cont(prompt(), said);
        }
        return cont(prompt(), said);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (m_askAllowance) {
            m_askAllowance = false;
            if (in.kind == Input::Kind::Text) return cont(prompt(), apply("Allowance=" + in.text));
            return cont(prompt());
        }
        if (in.kind == Input::Kind::Text) {
            std::string said;
            for (const std::string& w : words(in.text)) {
                const std::string s = apply(w);
                if (!s.empty()) said = s;
            }
            return cont(prompt(), said);
        }
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        if (m_asking) {
            for (ObjectId id : ctx.doc.selected())
                if (takes(ctx.doc, id)) m_from.push_back(id);
            if (m_from.empty()) return {Step::State::Cancelled, {}, "Nothing to cut: choose a surface, a polysurface or a mesh, or drape the cloth first."};
        }
        PatternsOutOptions o;
        o.allowance = m_r.allowance, o.notches = m_r.notches;
        const PatternsOutResult r = patternsOut(ctx.doc, m_from, o, true);
        if (!r.ok) return {Step::State::Cancelled, {}, "No patterns: " + r.why};
        std::string msg = r.words;
        if (!m_file.empty()) {
            std::string why;
            if (writePatternsDxf(r, m_file, ctx.doc.units(), &why)) msg += " Written to " + m_file + ".";
            else msg += " " + why;
        }
        patternsRemembered() = m_r;
        ctx.doc.setSelection(r.made);
        return {Step::State::Done, {}, msg};
    }

private:
    static bool takes(const Document& doc, ObjectId id)
    {
        const Object* o = doc.find(id);
        return o && !o->pattern && (ON_Brep::Cast(o->geometry.get()) || ON_Mesh::Cast(o->geometry.get()) || isClothBake(*o));
    }
    static bool hasCloth(const Document& doc)
    {
        for (const Object& o : doc.objects())
            if (isClothResult(o)) return true;
        return false;
    }

    Prompt prompt() const
    {
        Prompt p;
        if (m_askAllowance) {
            p.text = "Seam allowance <" + num(m_r.allowance) + ">";
            return p;
        }
        if (m_asking) {
            p.selectObjects = true;
            p.selectKinds = SelectSurfaces | SelectPolysurfaces | SelectMeshes | SelectSubD;
            p.text = "Select a surface, polysurface or mesh to cut into patterns. Press Enter when done";
        } else {
            p.text = m_chose ? "Patterns out of the chosen objects (cut along their seams, flattened). Press Enter"
                             : "Patterns out of the cloth (each piece flattened). Press Enter";
        }
        p.options = {{"Allowance", num(m_r.allowance)}, {"Notches", m_r.notches ? "Yes" : "No"}};
        return p;
    }

    std::string apply(const std::string& text)
    {
        const auto [typed, value] = splitEq(text);
        // File=<path> (typed only): the patterns written as DXF too.
        if (lower(typed) == "file") {
            m_file = value;
            return m_file.empty() ? "File=<path.dxf> writes the patterns as DXF." : std::string();
        }
        const std::string n = resolve(typed, {"Allowance", "Notches"});
        if (n.empty()) {
            // A number alone is the allowance.
            if (const auto v = parseNumber(text); v && *v >= 0) {
                m_r.allowance = *v;
                return {};
            }
            return "Unknown input: \"" + text + "\"";
        }
        if (n == "Notches") {
            if (value.empty()) m_r.notches = !m_r.notches;
            else if (yesWord(value)) m_r.notches = true;
            else if (noWord(value)) m_r.notches = false;
            else return "Notches is Yes or No.";
            return {};
        }
        if (value.empty()) {
            m_askAllowance = true;
            return {};
        }
        const auto v = parseNumber(value);
        if (!v || !std::isfinite(*v) || *v < 0) return "Allowance is a distance, 0 or more.";
        m_r.allowance = *v;
        return {};
    }

    PatternsRemembered m_r;
    std::vector<ObjectId> m_from;
    bool m_chose = false, m_asking = false, m_askAllowance = false;
    std::string m_file;
};

}  // namespace dn

DN_COMMAND("ClothBake", dn::ClothBakeCommand())
DN_COMMAND("ClothStretchMap", dn::ClothStretchMapCommand())
DN_COMMAND("PatternsOut", dn::PatternsOutCommand())
