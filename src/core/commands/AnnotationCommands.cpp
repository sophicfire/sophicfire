// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "AnnotationCommands.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "core/Annotation.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step cancelled() { return {Step::State::Cancelled, {}, {}}; }

Step added(CommandContext& ctx, const ON_Geometry& g)
{
    const ObjectId id = ctx.doc.add(g);
    if (!id) return {Step::State::Cancelled, {}, "Could not add it."};
    ctx.doc.clearSelection();
    ctx.doc.setSelection({id});
    return {Step::State::Done, {}, {}};
}

std::optional<ON_3dPoint> pointFrom(const CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Point) return in.point;
    if (in.kind == Input::Kind::Text) return parsePoint(in.text, ctx.cplane, ctx.lastPoint);
    return std::nullopt;
}

Prompt wordsPrompt(const char* what)
{
    Prompt p;
    p.text = what;
    return p;
}

}  // namespace

// ---------------------------------------------------------------- Text

Prompt TextCommand::prompt() const
{
    if (m_at) return wordsPrompt("Text (one line; Enter or Esc to cancel)");
    Prompt p;
    p.text = "Point for the text (its lower left corner)";
    // SingleLine=Yes: the text is typed on the command line, no window (修正 2026-11-19, batch 29A; -Text starts so).
    p.options = {{"SingleLine", m_singleLine ? "Yes" : "No"}};
    return p;
}

Step TextCommand::start(CommandContext&, const std::string& args)
{
    const std::string a = lower(args);
    if (a.find("single") != std::string::npos) m_singleLine = true;
    return cont(prompt());
}

Step TextCommand::make(CommandContext& ctx, const std::string& text, double height)
{
    auto t = makeText(text, m_plane, height);
    if (!t) return {Step::State::Cancelled, {}, "No text: nothing made."};
    return added(ctx, *t);
}

Step TextCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
    if (!m_at) {
        if (in.kind == Input::Kind::Text && lower(in.text) == "singleline") {
            m_singleLine = !m_singleLine;
            return cont(prompt());
        }
        const auto p = pointFrom(ctx, in);
        if (!p) return cont(prompt(), "Pick a point, or type one.");
        ctx.lastPoint = p;
        m_at = p;
        m_plane = ctx.cplane;
        m_plane.SetOrigin(*p);
        if (!m_singleLine && ctx.askAnnotation && ctx.windows()) {
            AnnotationRequest r;
            r.height = defaultDimStyle().TextHeight();
            const auto got = ctx.askAnnotation(r);
            if (!got) return cancelled();
            return make(ctx, got->text, got->height);
        }
        return cont(prompt());
    }
    if (in.kind != Input::Kind::Text) return cont(prompt(), "Type the text.");
    return make(ctx, in.text, 0);
}

Preview TextCommand::preview(const CommandContext&, const ON_3dPoint&) const
{
    Preview pv;
    if (m_at) pv.markers.push_back(*m_at);
    return pv;
}

// ---------------------------------------------------------------- Leader

Prompt LeaderCommand::prompt() const
{
    if (m_words) return wordsPrompt("Leader text (one line)");
    Prompt p;
    if (m_points.empty()) {
        p.text = "Point the arrow points to";
    } else {
        p.text = m_points.size() < 2 ? "Next point" : "Next point (Enter: done, then the text)";
        p.orthoFrom = m_points.back();
    }
    return p;
}

Step LeaderCommand::start(CommandContext&, const std::string&) { return cont(prompt()); }

Step LeaderCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape) return cancelled();
    if (!m_words) {
        if (in.kind == Input::Kind::Enter) {
            if (m_points.size() < 2) return cancelled();
            m_words = true;
            return cont(prompt());
        }
        const auto p = pointFrom(ctx, in);
        if (!p) return cont(prompt(), "Pick a point, or type one.");
        if (m_points.empty()) m_plane = ctx.cplane;
        const ON_3dPoint q = m_plane.ClosestPointTo(*p);
        if (!m_points.empty() && q.DistanceTo(m_points.back()) <= ctx.doc.absoluteTolerance())
            return cont(prompt(), "The point must differ from the last one.");
        ctx.lastPoint = p;
        m_points.push_back(q);
        return cont(prompt());
    }
    if (in.kind != Input::Kind::Text) return cancelled();
    auto l = makeLeader(m_points, m_plane, in.text);
    if (!l) return {Step::State::Cancelled, {}, "No text: nothing made."};
    return added(ctx, *l);
}

Preview LeaderCommand::preview(const CommandContext&, const ON_3dPoint& cursor) const
{
    Preview pv;
    pv.markers = m_points;
    if (m_points.empty()) return pv;
    PreviewPolyline line(m_points.begin(), m_points.end());
    if (!m_words && cursor.IsValid()) line.push_back(m_plane.ClosestPointTo(cursor));
    if (line.size() >= 2) {
        pv.shapes.push_back(line);
        // The arrow at the first point.
        ON_3dVector in = line[0] - line[1];
        if (in.Unitize()) {
            const double a = defaultDimStyle().LeaderArrowSize();
            const ON_3dVector across = ON_CrossProduct(m_plane.zaxis, in);
            const ON_3dPoint base = line[0] - in * a;
            pv.shapes.push_back({line[0], base + across * (a / 6), base - across * (a / 6), line[0]});
        }
    }
    return pv;
}

// ---------------------------------------------------------------- Dot

Prompt DotCommand::prompt() const
{
    if (m_at) return wordsPrompt("Dot text");
    Prompt p;
    p.text = "Point for the dot";
    return p;
}

Step DotCommand::start(CommandContext&, const std::string&) { return cont(prompt()); }

Step DotCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancelled();
    if (!m_at) {
        const auto p = pointFrom(ctx, in);
        if (!p) return cont(prompt(), "Pick a point, or type one.");
        ctx.lastPoint = p;
        m_at = p;
        return cont(prompt());
    }
    if (in.kind != Input::Kind::Text) return cont(prompt(), "Type the text.");
    auto d = makeDot(*m_at, in.text);
    if (!d) return {Step::State::Cancelled, {}, "No text: nothing made."};
    return added(ctx, *d);
}

Preview DotCommand::preview(const CommandContext&, const ON_3dPoint&) const
{
    Preview pv;
    if (m_at) pv.markers.push_back(*m_at);
    return pv;
}

// ---------------------------------------------------------------- EditText

Step EditTextCommand::start(CommandContext& ctx, const std::string& args)
{
    if (!args.empty()) {
        char* end = nullptr;
        const unsigned long long id = std::strtoull(args.c_str(), &end, 10);
        if (end && end != args.c_str()) m_id = ObjectId(id);
    }
    if (!m_id) {
        for (ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            if (o && isTextAnnotation(*o->geometry)) {
                m_id = id;
                break;
            }
        }
    }
    const Object* o = m_id ? ctx.doc.find(m_id) : nullptr;
    if (!o || !isTextAnnotation(*o->geometry)) return {Step::State::Cancelled, {}, "Select a text, leader or dot first."};
    const ON_Geometry& g = *o->geometry;
    if (ctx.askAnnotation && ctx.windows()) {
        AnnotationRequest r;
        r.text = annotationText(g);
        r.heightShown = ON_Text::Cast(&g) != nullptr;
        r.title = ON_TextDot::Cast(&g) ? "Dot" : ON_Leader::Cast(&g) ? "Leader" : "Text";
        if (const auto* a = ON_Annotation::Cast(&g)) r.height = textHeight(*a, ctx.doc.effectiveDimStyle(*a));
        const auto got = ctx.askAnnotation(r);
        if (!got) return cancelled();
        const bool sameHeight = !r.heightShown || std::abs(got->height - r.height) < 1e-12;
        if (got->text == r.text && sameHeight) return {Step::State::Cancelled, {}, "Nothing changed."};
        return change(ctx, got->text, sameHeight ? 0 : got->height);
    }
    return cont(wordsPrompt("New text"));
}

Step EditTextCommand::change(CommandContext& ctx, const std::string& text, double height)
{
    const Object* o = ctx.doc.find(m_id);
    if (!o) return cancelled();
    auto g = withText(*o->geometry, text, height);
    if (!g) return {Step::State::Cancelled, {}, "No text: left as it was."};
    if (!ctx.doc.replace(m_id, *g)) return {Step::State::Cancelled, {}, "Could not change it."};
    return {Step::State::Done, {}, {}};
}

Step EditTextCommand::input(CommandContext& ctx, const Input& in)
{
    if (in.kind != Input::Kind::Text) return cancelled();
    return change(ctx, in.text, 0);
}

}  // namespace dn
