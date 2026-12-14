// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PanelizeCommand.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/Picking.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lower(typed), n = lower(name);
    return !t.empty() && n.rfind(t, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

std::string num(double v)
{
    char b[40];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}

struct Named {
    const char* name;
    int field;  // PanelizeCommand::Field
};
// Longer names first where one starts another.
const Named kNumbers[] = {{"UCount", 0}, {"VCount", 1}, {"Size", 2}, {"MinSize", 3}, {"MaxSize", 4}, {"Gap", 5}, {"TypeTolerance", 6}};

const char* unitOf(const Document& doc)
{
    switch (doc.units()) {
    case ON::LengthUnitSystem::Millimeters: return "mm";
    case ON::LengthUnitSystem::Centimeters: return "cm";
    case ON::LengthUnitSystem::Meters: return "m";
    case ON::LengthUnitSystem::Inches: return "in";
    default: return "";
    }
}

}  // namespace

double& PanelizeCommand::field(Field f)
{
    switch (f) {
    case Field::UCount: return m_uCount;
    case Field::VCount: return m_vCount;
    case Field::Size: return m_o.size;
    case Field::MinSize: return m_o.minSize;
    case Field::MaxSize: return m_o.maxSize;
    case Field::Gap: return m_o.gap;
    case Field::TypeTolerance: return m_o.typeTolerance;
    }
    return m_o.size;
}

Prompt PanelizeCommand::prompt() const
{
    Prompt p;
    if (m_stage == Stage::Select) {
        p.text = "Select surfaces to divide into panels. Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = SelectSurfaces | SelectPolysurfaces;
        return p;
    }
    if (m_stage == Stage::Value) {
        const char* n = kNumbers[int(m_field)].name;
        p.text = std::string(n) + " <" + num(const_cast<PanelizeCommand*>(this)->field(m_field)) + ">" +
                 (m_field == Field::UCount || m_field == Field::VCount ? " (0: from the sizes)" : "");
        return p;
    }
    p.text = "Press Enter to make the panels";
    p.options = {{"Mode", panelModeName(m_o.mode)}, {"UCount", num(m_uCount)},  {"VCount", num(m_vCount)},
                 {"Size", num(m_o.size)},           {"MinSize", num(m_o.minSize)}, {"MaxSize", num(m_o.maxSize)},
                 {"Gap", num(m_o.gap)},             {"TypeTolerance", num(m_o.typeTolerance)},
                 {"DeleteInput", m_deleteInput ? "Yes" : "No"}};
    return p;
}

Step PanelizeCommand::start(CommandContext& ctx, const std::string&)
{
    if (!ctx.doc.selected().empty()) {
        Step s = take(ctx);
        if (s.state == Step::State::Continue && ctx.optionsWaiting) s.prompt.enterAfterOptions = true;
        return s;
    }
    return cont(prompt());
}

Step PanelizeCommand::take(CommandContext& ctx)
{
    m_ids.clear();
    for (ObjectId id : ctx.doc.selected()) {
        const Object* o = ctx.doc.find(id);
        if (o && ON_Brep::Cast(o->geometry.get())) m_ids.push_back(id);
    }
    if (m_ids.empty()) return {Step::State::Cancelled, {}, "Panelize works on surfaces and polysurfaces."};
    m_stage = Stage::Settings;
    return cont(prompt());
}

Step PanelizeCommand::finish(CommandContext& ctx)
{
    PanelizeOptions o = m_o;
    o.uCount = int(m_uCount), o.vCount = int(m_vCount);
    if (o.uCount == 0 && o.vCount == 0 && o.size == 0 && o.minSize == 0 && o.maxSize == 0)
        return cont(prompt(), "Give the panel size (Size=), a range (MinSize= MaxSize=) or the counts (UCount= VCount=).");
    const double tol = ctx.doc.absoluteTolerance();
    std::vector<ObjectId> made;
    std::vector<std::string> lines;
    int faces = 0;
    for (ObjectId id : m_ids) {
        const Object* obj = ctx.doc.find(id);
        const auto* b = obj ? ON_Brep::Cast(obj->geometry.get()) : nullptr;
        if (!b) continue;
        for (int f = 0; f < b->m_F.Count(); ++f) {
            PanelizeResult r = panelize(b->m_F[f], o, tol);
            if (!r.error.empty()) return cont(prompt(), r.error);
            ++faces;
            const GroupRef g{ctx.doc.newGroupId(), ctx.doc.newGroupName()};
            for (auto& p : r.breps)
                if (ObjectId nid = ctx.doc.add(*p, obj->layer)) {
                    ctx.doc.setGroups(nid, {g});
                    made.push_back(nid);
                }
            const std::vector<std::string> sum = panelizeSummary(r, unitOf(ctx.doc));
            std::string line;
            for (const std::string& s : sum) line += (line.empty() ? "" : "; ") + s;
            line += ".";
            for (const std::string& n : r.notes) line += " Note: " + n;
            lines.push_back(line);
        }
        if (m_deleteInput) ctx.doc.remove(id);
    }
    ctx.doc.setSelection(made);
    std::string msg = std::string(panelModeName(o.mode)) + " panels on " + std::to_string(faces) + (faces == 1 ? " face" : " faces") + ". ";
    for (size_t i = 0; i < lines.size(); ++i) msg += (i ? " " : "") + (lines.size() > 1 ? "Face " + std::to_string(i + 1) + ": " : std::string()) + lines[i];
    return {Step::State::Done, {}, msg};
}

Step PanelizeCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) {
        if (m_stage == Stage::Value) {
            m_stage = Stage::Settings;
            return cont(prompt());
        }
        return {Step::State::Cancelled, {}, {}};
    }
    if (m_stage == Stage::Select) {
        if (in.kind == Input::Kind::Enter) return take(ctx);
        return cont(prompt(), "Select surfaces in a viewport, then press Enter.");
    }
    auto setNumber = [&](Field f, const std::string& text) -> std::string {
        const auto n = parseNumber(text);
        const bool count = f == Field::UCount || f == Field::VCount;
        if (!n || *n < 0 || (count && *n != std::floor(*n))) return count ? "Type a whole number (0: from the sizes)." : "Type a number, 0 or more.";
        field(f) = *n;
        return {};
    };
    if (m_stage == Stage::Value) {
        if (in.kind == Input::Kind::Enter) {
            m_stage = Stage::Settings;
            return cont(prompt());
        }
        if (in.kind != Input::Kind::Text) return cont(prompt());
        const std::string why = setNumber(m_field, in.text);
        if (!why.empty()) return cont(prompt(), why);
        m_stage = Stage::Settings;
        return cont(prompt());
    }
    if (in.kind == Input::Kind::Enter) return finish(ctx);
    if (in.kind != Input::Kind::Text) return cont(prompt());
    std::string name = in.text, value;
    if (const size_t eq = in.text.find('='); eq != std::string::npos) name = in.text.substr(0, eq), value = in.text.substr(eq + 1);
    if (isOption(name, "Mode") && name.size() >= 2) {
        const std::string v = lower(value);
        if (v.empty()) m_o.mode = m_o.mode == PanelMode::Quad ? PanelMode::PlanarQuad : m_o.mode == PanelMode::PlanarQuad ? PanelMode::Triangle : PanelMode::Quad;
        else if (v == "quad") m_o.mode = PanelMode::Quad;
        else if (v == "planarquad" || v == "planar" || v == "flat") m_o.mode = PanelMode::PlanarQuad;
        else if (v == "triangle" || v == "triangles") m_o.mode = PanelMode::Triangle;
        else return cont(prompt(), "Mode is Quad, PlanarQuad or Triangle.");
        return cont(prompt());
    }
    if (isOption(name, "DeleteInput") && name.size() >= 2) {
        const std::string v = lower(value);
        m_deleteInput = v.empty() ? !m_deleteInput : (v == "yes" || v == "true");
        return cont(prompt());
    }
    // Exact names first (Size is the start of nothing else; MinSize and MaxSize need their M and the next letter).
    for (const Named& nm : kNumbers)
        if (lower(name) == lower(nm.name) || (name.size() >= 2 && isOption(name, nm.name))) {
            if (value.empty()) {
                m_field = Field(nm.field);
                m_stage = Stage::Value;
                return cont(prompt());
            }
            const std::string why = setNumber(Field(nm.field), value);
            return cont(prompt(), why);
        }
    return cont(prompt(), "Unknown input: \"" + in.text + "\"");
}

Preview PanelizeCommand::preview(const CommandContext&, const ON_3dPoint&) const { return {}; }

}  // namespace dn
