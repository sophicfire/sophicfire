// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "BoundingBoxCommand.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "core/BoundingBox.h"
#include "core/Document.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

// Kept while the program runs, one set for each button (docs/commands/bounding_box.md, items 1 and 6).
struct Settings {
    bool cplane;
    bool each = false;
    bool curves = false;  // Output=Curves: the box as a frame of curves
};
Settings& settings(bool rightButton)
{
    static Settings left{false}, right{true};
    return rightButton ? right : left;
}

std::string number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.4g", v);
    return buf;
}

}  // namespace

Prompt BoundingBoxCommand::prompt() const
{
    Prompt p;
    p.text = "Select objects to box. Press Enter when done";
    p.selectObjects = true;
    p.options = {{"CoordinateSystem", m_cplane ? "CPlane" : "World"},
                 {"EachObject", m_each ? "Yes" : "No"},
                 {"Output", m_curves ? "Curves" : "Solid"}};
    return p;
}

Step BoundingBoxCommand::start(CommandContext& ctx, const std::string& args)
{
    m_rightButton = lower(args).find("cplane") != std::string::npos;
    m_cplane = settings(m_rightButton).cplane;
    m_each = settings(m_rightButton).each;
    m_curves = settings(m_rightButton).curves;
    if (!ctx.doc.selected().empty()) {
        // Batch 27B (docs/commands/mcp_ai_modeling.md): options typed with the name are given first.
        if (!ctx.optionsWaiting) return make(ctx);
        Prompt p = prompt();
        p.enterAfterOptions = true;
        return {Step::State::Continue, p, {}};
    }
    return {Step::State::Continue, prompt(), {}};
}

Step BoundingBoxCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (in.kind == Input::Kind::Enter) return ctx.doc.selected().empty() ? Step{Step::State::Cancelled, {}, {}} : make(ctx);
    if (in.kind == Input::Kind::Text) {
        const std::string w = lower(in.text);
        if (w == "coordinatesystem") m_cplane = !m_cplane;
        else if (w == "world") m_cplane = false;
        else if (w == "cplane") m_cplane = true;
        else if (w == "eachobject") m_each = !m_each;
        else if (w == "output") m_curves = !m_curves;
        else if (w == "solid") m_curves = false;
        else if (w == "curves") m_curves = true;
        else return {Step::State::Continue, prompt(), "Select objects, then press Enter."};
    }
    return {Step::State::Continue, prompt(), {}};
}

Step BoundingBoxCommand::make(CommandContext& ctx)
{
    Document& doc = ctx.doc;
    ON_Plane frame = m_cplane ? ctx.cplane : ON_xy_plane;
    frame.SetOrigin(ON_3dPoint::Origin);  // measured along its axes; the origin only shifts the numbers
    std::vector<std::vector<const ON_Geometry*>> groups;
    for (ObjectId id : doc.selected())
        if (const Object* o = doc.find(id)) {
            if (m_each || groups.empty()) groups.emplace_back();
            groups.back().push_back(o->geometry.get());
        }
    if (groups.empty()) return {Step::State::Cancelled, {}, {}};
    const double tol = doc.absoluteTolerance();
    std::vector<ObjectId> made;
    size_t boxes = 0;
    std::string why;
    ON_3dVector size;
    for (const auto& g : groups) {
        BoxShape s = boxShape(tightBoxIn(g, frame), frame, tol, m_curves);
        if (s.shapes.empty()) {
            why = s.why;
            continue;
        }
        std::vector<ObjectId> pieces;
        for (const auto& shape : s.shapes) pieces.push_back(doc.add(*shape));
        if (pieces.size() > 1) {  // a box's frame of curves: one group, picked as one
            const GroupRef group{doc.newGroupId(), doc.newGroupName()};
            for (ObjectId id : pieces) doc.setGroups(id, {group});
        }
        made.insert(made.end(), pieces.begin(), pieces.end());
        size = s.size;
        ++boxes;
    }
    if (made.empty()) return {Step::State::Continue, prompt(), why.empty() ? std::string("Nothing to box.") : why};
    settings(m_rightButton) = {m_cplane, m_each, m_curves};
    doc.setSelection(made);
    // The unit's name as lengthText writes it ("1.00 mm" -> "mm"; none for a unitless document).
    const std::string one = lengthText(doc, 1.0);
    const size_t at = one.find(' ');
    const std::string unit = at == std::string::npos ? std::string() : one.substr(at);
    std::string msg;
    if (boxes == 1)
        msg = "Bounding box: " + number(size.x) + " x " + number(size.y) + " x " + number(size.z) + unit + " (" +
              (m_cplane ? "CPlane" : "World") + ").";
    else msg = std::to_string(boxes) + " bounding boxes made (" + (m_cplane ? "CPlane" : "World") + ").";
    if (!why.empty()) msg += " " + why;
    return {Step::State::Done, {}, msg};
}

}  // namespace dn
