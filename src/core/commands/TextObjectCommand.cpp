// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "TextObjectCommand.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "core/PointInput.h"

namespace dn {

namespace {

std::string lowered(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::optional<bool> yesNo(const std::string& v)
{
    const std::string l = lowered(v);
    if (l == "yes" || l == "y" || l == "true" || l == "on" || l == "1") return true;
    if (l == "no" || l == "n" || l == "false" || l == "off" || l == "0") return false;
    return std::nullopt;
}

std::optional<double> number(const std::string& v)
{
    if (v.empty()) return std::nullopt;
    char* end = nullptr;
    const double d = std::strtod(v.c_str(), &end);
    if (!end || *end != '\0' || !(d > 0)) return std::nullopt;
    return d;
}

std::string numberText(double d)
{
    std::string s = std::to_string(d);
    s.erase(s.find_last_not_of('0') + 1);
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}

const char* const kOutputs[] = {"Curves", "Surfaces", "Solids"};
const char* const kAligns[] = {"Left", "Center", "Right"};

constexpr const char* kTypedHelp =
    "Options: Text=\"words\" (quoted when it has spaces), Font=\"family\", Height=10 (a capital letter's), "
    "Output=Curves|Surfaces|Solids, Thickness=1 (Solids), Align=Left|Center|Right, Bold=Yes, Italic=Yes; then the point "
    "to place it. Example: TextObject Text=\"ABC 123\" Height=10 Output=Solids Thickness=2 0,0,0";

}  // namespace

Prompt TextObjectCommand::prompt() const
{
    Prompt p;
    if (!m_typed) {
        p.text = "Point to place the text";
        return p;
    }
    p.text = m_given.text.empty() ? "Text to make (type it, or Text=\"...\")" : "Point to place the text";
    p.options.push_back({"Text", m_given.text.empty() ? std::string("None") : m_given.text});
    p.options.push_back({"Font", m_given.font.empty() ? std::string("Last") : m_given.font});
    p.options.push_back({"Height", m_given.height ? numberText(*m_given.height) : std::string("Last")});
    p.options.push_back({"Output", m_given.output ? kOutputs[int(*m_given.output)] : "Last"});
    p.options.push_back({"Thickness", m_given.thickness ? numberText(*m_given.thickness) : std::string("Last")});
    p.options.push_back({"Align", m_given.align ? kAligns[*m_given.align] : "Last"});
    p.options.push_back({"Bold", m_given.bold ? (*m_given.bold ? "Yes" : "No") : "Last"});
    p.options.push_back({"Italic", m_given.italic ? (*m_given.italic ? "Yes" : "No") : "Last"});
    return p;
}

Step TextObjectCommand::start(CommandContext& ctx, const std::string&)
{
    // Card 39M2c: options typed with the name, or an AI client / a script driving it: the settings come as options, not
    // from the window (which would wait for a person, and an MCP call with it).
    if (ctx.optionsWaiting || !ctx.windows()) {
        if (!ctx.makeText) return {Step::State::Cancelled, {}, "TextObject needs the window's fonts to make letters."};
        m_typed = true;
        return {Step::State::Continue, prompt(), ctx.optionsWaiting ? std::string() : std::string(kTypedHelp)};
    }
    if (!ctx.askText) return {Step::State::Cancelled, {}, "TextObject needs the text window."};
    m_text = ctx.askText();
    if (!m_text) return {Step::State::Cancelled, {}, {}};
    if (m_text->loops.empty()) return {Step::State::Done, {}, "No letters to make (the text is empty or only spaces)."};
    return {Step::State::Continue, prompt(), {}};
}

std::string TextObjectCommand::remake(CommandContext& ctx)
{
    m_text.reset();
    if (m_given.text.empty()) return {};
    m_text = ctx.makeText(m_given);
    if (!m_text) return "The text could not be made (font \"" + m_given.font + "\"?).";
    return {};
}

std::optional<Step> TextObjectCommand::typedSetting(CommandContext& ctx, const std::string& typed)
{
    const size_t eq = typed.find('=');
    if (eq == std::string::npos) {
        // The text itself, typed at the text prompt (not a point: that is the place, and the text is not given yet).
        if (!m_given.text.empty() || parsePoint(typed, ctx.cplane, ctx.lastPoint)) return std::nullopt;
        m_given.text = typed;
    } else {
        const std::string name = lowered(typed.substr(0, eq)), value = typed.substr(eq + 1);
        auto refuse = [&](const std::string& why) { return Step{Step::State::Continue, prompt(), why}; };
        if (name == "text") {
            m_given.text = value;
        } else if (name == "font") {
            m_given.font = value;
        } else if (name == "height" || name == "thickness") {
            const auto d = number(value);
            if (!d) return refuse("TextObject: " + typed.substr(0, eq) + " is a number above 0.");
            (name == "height" ? m_given.height : m_given.thickness) = *d;
        } else if (name == "output") {
            const std::string l = lowered(value);
            int i = -1;
            for (int k = 0; k < 3; ++k)
                if (lowered(kOutputs[k]).rfind(l, 0) == 0 && !l.empty()) i = k;
            if (i < 0) return refuse("TextObject: Output is Curves, Surfaces or Solids.");
            m_given.output = TextOutput(i);
        } else if (name == "align") {
            const std::string l = lowered(value);
            int i = -1;
            for (int k = 0; k < 3; ++k)
                if (lowered(kAligns[k]).rfind(l, 0) == 0 && !l.empty()) i = k;
            if (l == "centre" || l == "middle") i = 1;
            if (i < 0) return refuse("TextObject: Align is Left, Center or Right.");
            m_given.align = i;
        } else if (name == "bold" || name == "italic") {
            const auto b = yesNo(value);
            if (!b) return refuse("TextObject: " + typed.substr(0, eq) + " is Yes or No.");
            (name == "bold" ? m_given.bold : m_given.italic) = *b;
        } else {
            return refuse("Unknown option: " + typed.substr(0, eq) + ". " + kTypedHelp);
        }
    }
    if (std::string why = remake(ctx); !why.empty()) return Step{Step::State::Continue, prompt(), why};
    return Step{Step::State::Continue, prompt(), {}};
}

ON_Xform TextObjectCommand::placeAt(const ON_Plane& cplane, const ON_3dPoint& p) const
{
    ON_Plane at = cplane;
    at.SetOrigin(p);
    ON_Xform xf;
    xf.Rotation(ON_xy_plane, at);
    return xf;
}

Step TextObjectCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
    if (m_typed) {
        if (in.kind == Input::Kind::Text)
            if (auto s = typedSetting(ctx, in.text)) return *s;
        if (m_given.text.empty()) {
            if (in.kind == Input::Kind::Enter)
                return {Step::State::Cancelled, {}, std::string("TextObject: no text given, nothing made. ") + kTypedHelp};
            if (in.kind == Input::Kind::Point || in.kind == Input::Kind::Text)
                return {Step::State::Continue, prompt(), std::string("Give the text first (Text=\"...\"). ") + kTypedHelp};
        }
        if (m_text && m_text->loops.empty()) return {Step::State::Done, {}, "No letters to make (the text is empty or only spaces)."};
    }
    if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
    if (!m_text) return {Step::State::Continue, prompt(), "The text could not be made."};
    std::optional<ON_3dPoint> p;
    if (in.kind == Input::Kind::Point) p = in.point;
    else if (in.kind == Input::Kind::Text) p = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    if (!p) return {Step::State::Continue, prompt(), "Pick a point, or type one."};
    ctx.lastPoint = p;
    std::string why;
    auto made = textGeometry(*m_text, ctx.doc.absoluteTolerance(), why);
    const ON_Xform xf = placeAt(ctx.cplane, *p);
    std::vector<ObjectId> ids;
    for (auto& g : made) {
        if (!g->Transform(xf)) continue;
        if (ObjectId id = ctx.doc.add(*g)) ids.push_back(id);
    }
    // One group for the whole text (docs/commands/text_object.md, item 5).
    if (ids.size() > 1) {
        const GroupRef group{ctx.doc.newGroupId(), ctx.doc.newGroupName()};
        for (ObjectId id : ids) ctx.doc.setGroups(id, {group});
    }
    ctx.doc.clearSelection();
    if (!ids.empty()) ctx.doc.setSelection(ids);
    std::string msg = std::to_string(ids.size()) + (ids.size() == 1 ? " object" : " objects") + " made.";
    if (!why.empty()) msg += " " + why;
    return {Step::State::Done, {}, msg};
}

Preview TextObjectCommand::preview(const CommandContext& ctx, const ON_3dPoint& cursor) const
{
    Preview pv;
    if (!m_text || !cursor.IsValid()) return pv;
    const ON_Xform xf = placeAt(ctx.cplane, cursor);
    for (const auto& c : m_text->loops) {
        std::shared_ptr<ON_Curve> d(c->DuplicateCurve());
        if (d && d->Transform(xf)) pv.curves.push_back(d);
    }
    return pv;
}

}  // namespace dn
