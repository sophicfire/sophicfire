// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Annotation styles and drafting odds and ends (docs/commands/annotation_styles.md): Annotationstyles,
// EditAnnotationStyles, DupAnnotationStyle, ImportAnnotationStyles, SetCurrentAnnotationStyle, ScaleTextHeight,
// Arrowhead, DimVolume, FindText, DrawOrder, HatchBase, HatchScale, Togglehatchscaling, ConvertDots, SetDimensionLayer,
// SelAnnotationStyle, SelFontUse.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <map>
#include <string>

#include "core/Annotation.h"
#include "core/AnnotationStyles.h"
#include "core/Command.h"
#include "core/Dimension.h"
#include "core/Document.h"
#include "core/DrawOrder.h"
#include "core/PointInput.h"

namespace dn {

namespace {

std::string norm(const std::string& s)
{
    std::string out;
    for (unsigned char c : s)
        if (!std::isspace(c) && c != '_' && c != '-' && c != ',') out.push_back(char(std::tolower(c)));
    return out;
}

// A name as an option: no spaces (typed or clicked, it is matched by norm()).
std::string optionName(const std::string& s)
{
    std::string out;
    for (char c : s) out.push_back(c == ' ' ? '_' : c);
    return out;
}

std::optional<double> number(const std::string& text)
{
    if (text.empty()) return std::nullopt;
    char* end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || !std::isfinite(v)) return std::nullopt;
    while (*end && std::isspace(static_cast<unsigned char>(*end))) ++end;
    if (*end) return std::nullopt;
    return v;
}

Step done(const std::string& m) { return {Step::State::Done, {}, m}; }
Step cancel(const std::string& m = {}) { return {Step::State::Cancelled, {}, m}; }
Step more(Prompt p, const std::string& m = {}) { return {Step::State::Continue, std::move(p), m}; }
std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

bool isHatch(const Object& o) { return ON_Hatch::Cast(o.geometry.get()) != nullptr; }
bool isAnnotation(const Object& o) { return ON_Annotation::Cast(o.geometry.get()) != nullptr; }
bool isDot(const Object& o) { return ON_TextDot::Cast(o.geometry.get()) != nullptr; }

// The style an annotation's own settings sit over (the document's, or DNURBS's own).
const ON_DimStyle& parentStyle(const Document& doc, const ON_Annotation& a) { return doc.dimStyle(a.DimensionStyleId()); }

// The selected objects passing `keep`, or a prompt for them first. A base for the commands that work on a selection.
class SelectionCommand : public Command {
public:
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_args = args;
        if (!picked(ctx).empty()) return chosen(ctx);
        return more(selectPrompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (m_selecting) {
            if (in.kind == Input::Kind::Escape) return cancel();
            if (in.kind == Input::Kind::Enter) {
                if (picked(ctx).empty()) return cancel("Nothing selected.");
                return chosen(ctx);
            }
            return more(selectPrompt());
        }
        return next(ctx, in);
    }

protected:
    virtual bool keep(const Object& o) const = 0;
    virtual const char* what() const = 0;  // "text or dimensions"
    virtual unsigned kinds() const { return SelectAnnotations; }
    // The objects are chosen: go on (asking more, or done).
    virtual Step chosen(CommandContext& ctx) = 0;
    virtual Step next(CommandContext&, const Input&) { return cancel(); }
    std::vector<ObjectId> picked(const CommandContext& ctx) const
    {
        std::vector<ObjectId> out;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && o->geometry && keep(*o)) out.push_back(id);
        return out;
    }
    Prompt selectPrompt()
    {
        m_selecting = true;
        Prompt p;
        p.text = std::string("Select ") + what() + ". Press Enter when done";
        p.selectObjects = true;
        p.selectKinds = kinds();
        return p;
    }
    void stopSelecting() { m_selecting = false; }
    bool m_selecting = false;
    std::string m_args;
};

// ---------------------------------------------------------------- the panel

class AnnotationStylesPanelCommand : public Command {
public:
    explicit AnnotationStylesPanelCommand(const char* name) : m_name(name) {}
    const char* name() const override { return m_name; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string&) override
    {
        if (!ctx.viewAction || !ctx.viewAction("panel:annotationstyles", 0)) return done("Annotation styles: " + std::to_string(annotationStyles(ctx.doc).size()) + ".");
        return done({});
    }
    Step input(CommandContext&, const Input&) override { return done({}); }

private:
    const char* m_name;
};

// ---------------------------------------------------------------- choosing a style by name

// A style chosen from the list (Enter: the current one), then something done with it.
class StyleChoiceCommand : public Command {
public:
    enum class Kind { Duplicate, SetCurrent, Select };
    StyleChoiceCommand(const char* name, Kind kind) : m_name(name), m_kind(kind) {}
    const char* name() const override { return m_name; }
    bool recordsUndo() const override { return m_kind == Kind::Duplicate; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!args.empty()) return input(ctx, Input::typed(args));
        return more(prompt(ctx));
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancel();
        std::shared_ptr<const ON_DimStyle> style;
        const auto list = annotationStyles(ctx.doc);
        if (in.kind == Input::Kind::Enter) {
            for (const auto& s : list)
                if (s->Id() == ctx.doc.currentDimStyleId()) style = s;
            if (!style) style = list.front();
        } else if (in.kind == Input::Kind::Text) {
            for (const auto& s : list)
                if (norm(styleName(*s)) == norm(in.text)) style = s;
        }
        if (!style) return more(prompt(ctx), "No style named so.");
        switch (m_kind) {
        case Kind::Duplicate: {
            const ON_UUID id = duplicateAnnotationStyle(ctx.doc, *style);
            return done("Annotation style \"" + styleName(ctx.doc.dimStyle(id)) + "\" made.");
        }
        case Kind::SetCurrent:
            ctx.doc.setCurrentDimStyle(style->Id());
            return done("New annotations use \"" + styleName(*style) + "\".");
        case Kind::Select: {
            const auto ids = annotationsUsingStyle(ctx.doc, style->Id());
            ctx.doc.setSelection(ids);
            return done(count(ids.size(), "annotation", "annotations") + " use \"" + styleName(*style) + "\".");
        }
        }
        return done({});
    }

private:
    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        std::string current;
        for (const auto& s : annotationStyles(ctx.doc)) {
            p.options.push_back({optionName(styleName(*s)), {}});
            if (s->Id() == ctx.doc.currentDimStyleId()) current = styleName(*s);
        }
        p.text = std::string(m_kind == Kind::Duplicate ? "Style to copy" : m_kind == Kind::SetCurrent ? "Style for new annotations"
                                                                                                    : "Style whose annotations to select") +
                 " <" + current + ">";
        return p;
    }
    const char* m_name;
    Kind m_kind;
};

// ---------------------------------------------------------------- ImportAnnotationStyles

class ImportAnnotationStylesCommand : public Command {
public:
    const char* name() const override { return "ImportAnnotationStyles"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!args.empty()) return input(ctx, Input::typed(args));
        return more(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancel();
        if (m_styles.empty()) {
            if (in.kind != Input::Kind::Text) return more(prompt(), "Type the path of a 3dm file.");
            std::string path = in.text;
            if (path.size() > 1 && path.front() == '"' && path.back() == '"') path = path.substr(1, path.size() - 2);
            std::string why;
            m_styles = readAnnotationStyles(path, &why);
            if (m_styles.empty()) return cancel(why);
            m_take.assign(m_styles.size(), true);
            return more(prompt(), count(m_styles.size(), "style", "styles") + " in the file.");
        }
        if (in.kind == Input::Kind::Enter) {
            std::vector<ON_DimStyle> chosen;
            for (size_t i = 0; i < m_styles.size(); ++i)
                if (m_take[i]) chosen.push_back(m_styles[i]);
            if (chosen.empty()) return cancel("No style chosen.");
            const int n = importAnnotationStyles(ctx.doc, chosen);
            return done(count(size_t(n), "annotation style", "annotation styles") + " imported.");
        }
        if (in.kind == Input::Kind::Text) {
            const std::string k = norm(in.text);
            if (k == "all" || k == "none") std::fill(m_take.begin(), m_take.end(), k == "all");
            for (size_t i = 0; i < m_styles.size(); ++i)
                if (norm(styleName(m_styles[i])) == k) m_take[i] = !m_take[i];
        }
        return more(prompt());
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (m_styles.empty()) {
            p.text = "3dm file to import annotation styles from";
            return p;
        }
        p.text = "Styles to import (a name switches it). Press Enter to import";
        p.options.push_back({"All", {}});
        p.options.push_back({"None", {}});
        for (size_t i = 0; i < m_styles.size(); ++i) p.options.push_back({optionName(styleName(m_styles[i])), m_take[i] ? "Yes" : "No"});
        return p;
    }
    std::vector<ON_DimStyle> m_styles;
    std::vector<bool> m_take;
};

// ---------------------------------------------------------------- ScaleTextHeight, Arrowhead

class ScaleTextHeightCommand : public SelectionCommand {
public:
    const char* name() const override { return "ScaleTextHeight"; }

protected:
    bool keep(const Object& o) const override { return isAnnotation(o) || isDot(o); }
    const char* what() const override { return "text, dimensions or dots"; }
    Step chosen(CommandContext& ctx) override
    {
        stopSelecting();
        m_ids = picked(ctx);
        if (!m_args.empty()) return next(ctx, Input::typed(m_args));
        Prompt p;
        p.text = "Scale factor for the text height <" + std::to_string(m_factor).substr(0, 4) + ">";
        return more(p);
    }
    Step next(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancel();
        if (in.kind == Input::Kind::Text) {
            const auto v = number(in.text);
            if (!v || !(*v > 0)) return chosen(ctx);
            m_factor = *v;
        } else if (in.kind != Input::Kind::Enter) return chosen(ctx);
        int n = 0;
        for (ObjectId id : m_ids) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            std::unique_ptr<ON_Geometry> g(static_cast<ON_Geometry*>(o->geometry->Duplicate()));
            if (auto* a = ON_Annotation::Cast(g.get())) {
                // Its own setting over its style's (docs/commands/annotation_styles.md: the panel can reset it).
                const double h = textHeight(*ON_Annotation::Cast(o->geometry.get()), ctx.doc.effectiveDimStyle(*ON_Annotation::Cast(o->geometry.get())));
                a->SetTextHeight(&parentStyle(ctx.doc, *a), h * m_factor);
            } else if (auto* d = ON_TextDot::Cast(g.get())) {
                d->SetHeightInPoints(std::max(ON_TextDot::MinimumHeightInPoints, int(std::lround(d->HeightInPoints() * m_factor))));
            }
            n += ctx.doc.replace(id, *g) ? 1 : 0;
        }
        return done("Text height scaled on " + count(size_t(n), "object", "objects") + ".");
    }

private:
    std::vector<ObjectId> m_ids;
    double m_factor = 2;
};

struct ArrowName {
    const char* name;
    ON_Arrowhead::arrow_type type;
};
const ArrowName kArrows[] = {{"Solid", ON_Arrowhead::arrow_type::SolidTriangle}, {"Open", ON_Arrowhead::arrow_type::OpenArrow},
                             {"Dot", ON_Arrowhead::arrow_type::Dot},             {"Tick", ON_Arrowhead::arrow_type::Tick},
                             {"Short", ON_Arrowhead::arrow_type::ShortTriangle}, {"Long", ON_Arrowhead::arrow_type::LongTriangle},
                             {"Rectangle", ON_Arrowhead::arrow_type::Rectangle}, {"None", ON_Arrowhead::arrow_type::None}};

class ArrowheadCommand : public SelectionCommand {
public:
    const char* name() const override { return "Arrowhead"; }

protected:
    bool keep(const Object& o) const override
    {
        const auto* a = ON_Annotation::Cast(o.geometry.get());
        return a && !ON_Text::Cast(a) && !ON_Centermark::Cast(a);
    }
    const char* what() const override { return "dimensions or leaders"; }
    Step chosen(CommandContext& ctx) override
    {
        stopSelecting();
        m_ids = picked(ctx);
        if (!m_args.empty()) return next(ctx, Input::typed(m_args));
        Prompt p;
        p.text = "Arrowhead";
        for (const ArrowName& a : kArrows) p.options.push_back({a.name, {}});
        p.options.push_back({"End", m_end == 0 ? "Both" : m_end == 1 ? "First" : "Second"});
        return more(p);
    }
    Step next(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancel();
        if (in.kind != Input::Kind::Text) return chosen(ctx);
        const std::string k = norm(in.text);
        if (k == "end") return m_end = (m_end + 1) % 3, chosen(ctx);
        for (const ArrowName& an : kArrows)
            if (norm(an.name) == k) {
                int n = 0;
                for (ObjectId id : m_ids) {
                    const Object* o = ctx.doc.find(id);
                    if (!o) continue;
                    std::unique_ptr<ON_Geometry> g(static_cast<ON_Geometry*>(o->geometry->Duplicate()));
                    auto* a = ON_Annotation::Cast(g.get());
                    const ON_DimStyle& parent = parentStyle(ctx.doc, *a);
                    if (ON_Leader::Cast(a)) a->SetLeaderArrowType(&parent, an.type);
                    else if (m_end == 0) a->SetArrowType1And2(&parent, an.type);
                    else if (m_end == 1) a->SetArrowType1(&parent, an.type);
                    else a->SetArrowType2(&parent, an.type);
                    n += ctx.doc.replace(id, *g) ? 1 : 0;
                }
                return done(std::string("Arrowheads: ") + an.name + " on " + count(size_t(n), "object", "objects") + ".");
            }
        return chosen(ctx);
    }

private:
    std::vector<ObjectId> m_ids;
    int m_end = 0;  // both, first, second
};

// ---------------------------------------------------------------- DimVolume

class DimVolumeCommand : public SelectionCommand {
public:
    const char* name() const override { return "DimVolume"; }
    Preview preview(const CommandContext&, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_tip.IsValid() && cursor.IsValid()) pv.shapes.push_back({m_tip, cursor});
        return pv;
    }

protected:
    bool keep(const Object& o) const override
    {
        double v = 0;
        return objectVolume(*o.geometry, v);
    }
    const char* what() const override { return "a closed object"; }
    unsigned kinds() const override { return SelectPolysurfaces | SelectSurfaces | SelectMeshes | SelectOthers; }
    Step chosen(CommandContext& ctx) override
    {
        stopSelecting();
        const auto ids = picked(ctx);
        m_object = ids.front();
        Prompt p;
        p.text = m_tip.IsValid() ? "Where the number goes" : "Point for the leader's arrow";
        return more(p);
    }
    Step next(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancel();
        // Card 39M2b: points typed as x,y,z (MCP, macros) as well as clicked.
        if (in.kind == Input::Kind::Text)
            if (const auto p = parsePoint(in.text, ctx.cplane, ctx.lastPoint)) return next(ctx, Input::picked(*p));
        if (in.kind != Input::Kind::Point || !in.point.IsValid()) return chosen(ctx);
        if (!m_tip.IsValid()) {
            m_tip = in.point;
            return chosen(ctx);
        }
        const Object* o = ctx.doc.find(m_object);
        if (!o) return cancel("The object is gone.");
        const std::string field = volumeField(o->uuid);  // taken now: adding the leader may move the objects
        auto leader = makeLeader({m_tip, in.point}, ON_Plane(m_tip, ctx.cplane.xaxis, ctx.cplane.yaxis), field);
        if (!leader) return chosen(ctx);
        ctx.doc.add(*leader);
        return done("Volume shown: " + expandTextFields(ctx.doc, field) + ".");
    }

private:
    ObjectId m_object = 0;
    ON_3dPoint m_tip = ON_3dPoint::UnsetPoint;
};

// ---------------------------------------------------------------- FindText

class FindTextCommand : public Command {
public:
    const char* name() const override { return "FindText"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!args.empty() && norm(args) != "replace") return input(ctx, Input::typed(args));
        if (norm(args) == "replace") m_replace = true;
        return more(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancel();
        if (in.kind == Input::Kind::Enter) return cancel();
        if (in.kind != Input::Kind::Text) return more(prompt());
        if (!m_asking && norm(in.text) == "replace") return m_replace = !m_replace, more(prompt());
        if (!m_asking) {
            m_find = in.text;
            if (m_replace) {
                m_asking = true;
                return more(prompt());
            }
            return find(ctx, nullptr);
        }
        return find(ctx, &in.text);
    }

private:
    Prompt prompt() const
    {
        Prompt p;
        if (m_asking) p.text = "Replace \"" + m_find + "\" with";
        else {
            p.text = "Text to find";
            p.options.push_back({"Replace", m_replace ? "Yes" : "No"});
        }
        return p;
    }
    static std::string lowerText(std::string s)
    {
        for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }
    Step find(CommandContext& ctx, const std::string* with)
    {
        std::vector<ObjectId> found;
        ON_BoundingBox box;
        const std::string want = lowerText(m_find);
        if (want.empty()) return cancel();
        std::vector<std::pair<ObjectId, std::string>> hits;
        for (const Object& o : ctx.doc.objects()) {
            if (!o.geometry || !ctx.doc.isVisible(o)) continue;
            std::string words = annotationText(*o.geometry);
            if (words.empty()) continue;
            if (lowerText(words).find(want) == std::string::npos) continue;
            hits.emplace_back(o.id, words);
        }
        for (const auto& [id, words] : hits) {
            ObjectId keep = id;
            if (with) {
                // Every match, in any case, replaced.
                std::string out, lw = lowerText(words);
                size_t from = 0, at;
                while ((at = lw.find(want, from)) != std::string::npos) {
                    out += words.substr(from, at - from) + *with;
                    from = at + want.size();
                }
                out += words.substr(from);
                if (const Object* o = ctx.doc.find(id)) {
                    if (auto g = withText(*o->geometry, out)) ctx.doc.replace(id, *g);
                }
            }
            found.push_back(keep);
            if (const Object* o = ctx.doc.find(keep)) box.Union(o->geometry->BoundingBox());
        }
        if (found.empty()) return done("No text found with \"" + m_find + "\".");
        ctx.doc.setSelection(found);
        if (ctx.zoomTo && box.IsValid()) {
            // A little room round them, and some size for one short word.
            box.m_min -= ON_3dVector(1, 1, 1) * std::max(1.0, 0.2 * box.Diagonal().Length());
            box.m_max += ON_3dVector(1, 1, 1) * std::max(1.0, 0.2 * box.Diagonal().Length());
            ctx.zoomTo(box);
        }
        return done(count(found.size(), "object", "objects") + (with ? " changed." : " found."));
    }
    std::string m_find;
    bool m_replace = false, m_asking = false;
};

// ---------------------------------------------------------------- DrawOrder

class DrawOrderChoiceCommand : public SelectionCommand {
public:
    const char* name() const override { return "DrawOrder"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_args = args;
        if (!args.empty()) return pickOption(ctx, args);
        Prompt p;
        p.text = "Draw order";
        for (const char* o : {"BringToFront", "SendToBack", "BringForward", "SendBackward", "Clear"}) p.options.push_back({o, {}});
        return more(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (m_op < 0) {
            if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancel();
            if (in.kind == Input::Kind::Text) return pickOption(ctx, in.text);
            return start(ctx, {});
        }
        return SelectionCommand::input(ctx, in);
    }

protected:
    bool keep(const Object&) const override { return true; }
    const char* what() const override { return "objects"; }
    unsigned kinds() const override { return SelectAnyKind; }
    Step pickOption(CommandContext& ctx, const std::string& text)
    {
        const std::string k = norm(text);
        m_op = k == "bringtofront" || k == "front" ? 0 : k == "sendtoback" || k == "back" ? 1 : k == "bringforward" || k == "forward" ? 2
               : k == "sendbackward" || k == "backward" ? 3 : k == "clear" ? 4 : -1;
        if (m_op < 0) return start(ctx, {});
        m_args.clear();
        if (!picked(ctx).empty()) return chosen(ctx);
        return more(selectPrompt());
    }
    Step chosen(CommandContext& ctx) override
    {
        const auto ids = picked(ctx);
        const size_t total = ids.size();
        switch (m_op) {
        case 0: return done(count(size_t(bringToFront(ctx.doc, ids)), "object", "objects") + " brought to the front.");
        case 1: return done(count(size_t(sendToBack(ctx.doc, ids)), "object", "objects") + " sent to the back.");
        case 2: return done(count(size_t(bringForward(ctx.doc, ids, ctx.cplane)), "object", "objects") + " brought forward.");
        case 3: return done(count(size_t(sendBackward(ctx.doc, ids, ctx.cplane)), "object", "objects") + " sent backward.");
        default: clearDrawOrder(ctx.doc, ids); return done("Draw order cleared for " + count(total, "object", "objects") + ".");
        }
    }
    int m_op = -1;
};

// ---------------------------------------------------------------- HatchBase, HatchScale, Togglehatchscaling

class HatchBaseCommand : public SelectionCommand {
public:
    const char* name() const override { return "HatchBase"; }

protected:
    bool keep(const Object& o) const override { return isHatch(o); }
    const char* what() const override { return "hatches"; }
    Step chosen(CommandContext& ctx) override
    {
        stopSelecting();
        m_ids = picked(ctx);
        Prompt p;
        p.text = "New base point for the pattern";
        return more(p);
    }
    Step next(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancel();
        if (in.kind != Input::Kind::Point || !in.point.IsValid()) return chosen(ctx);
        int n = 0;
        for (ObjectId id : m_ids) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            ON_Hatch h(*ON_Hatch::Cast(o->geometry.get()));
            h.SetBasePoint(in.point);  // onto the hatch's plane
            n += ctx.doc.replace(id, h) ? 1 : 0;
        }
        return done("Pattern base moved on " + count(size_t(n), "hatch", "hatches") + ".");
    }

private:
    std::vector<ObjectId> m_ids;
};

class HatchScaleCommand : public SelectionCommand {
public:
    const char* name() const override { return "HatchScale"; }

protected:
    bool keep(const Object& o) const override { return isHatch(o); }
    const char* what() const override { return "hatches"; }
    Step chosen(CommandContext& ctx) override
    {
        stopSelecting();
        m_ids = picked(ctx);
        if (!m_args.empty()) return next(ctx, Input::typed(std::exchange(m_args, {})));
        const Object* o = ctx.doc.find(m_ids.front());
        const double now = o ? ON_Hatch::Cast(o->geometry.get())->PatternScale() : 1;
        char buf[48];
        std::snprintf(buf, sizeof buf, "%g", now);
        Prompt p;
        p.text = std::string("Pattern scale <") + buf + ">";
        return more(p);
    }
    Step next(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return cancel();
        if (in.kind == Input::Kind::Enter) return done({});
        const auto v = in.kind == Input::Kind::Text ? number(in.text) : std::nullopt;
        if (!v || !(*v > 0)) return chosen(ctx);
        int n = 0;
        for (ObjectId id : m_ids) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            ON_Hatch h(*ON_Hatch::Cast(o->geometry.get()));
            h.SetPatternScale(*v);
            n += ctx.doc.replace(id, h) ? 1 : 0;
        }
        return done("Pattern scale set on " + count(size_t(n), "hatch", "hatches") + ".");
    }

private:
    std::vector<ObjectId> m_ids;
};

class ToggleHatchScalingCommand : public Command {
public:
    const char* name() const override { return "Togglehatchscaling"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        const std::string k = norm(args);
        const bool on = k == "on" ? true : k == "off" ? false : !ctx.doc.hatchScaledByView();
        ctx.doc.setHatchScaledByView(on);
        return done(on ? "Hatch patterns keep their size on the screen (scaled by the view)." : "Hatch patterns are sized in the model.");
    }
    Step input(CommandContext&, const Input&) override { return done({}); }
};

// ---------------------------------------------------------------- ConvertDots

class ConvertDotsCommand : public SelectionCommand {
public:
    const char* name() const override { return "ConvertDots"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        const std::string k = norm(args);
        if (k == "dot" || k == "todot" || k == "reverse") m_toDots = true;
        m_args.clear();
        if (!picked(ctx).empty()) return chosen(ctx);
        return more(selectPromptWithOption());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (m_selecting && in.kind == Input::Kind::Text && norm(in.text) == "output") {
            m_toDots = !m_toDots;
            return more(selectPromptWithOption());
        }
        return SelectionCommand::input(ctx, in);
    }

protected:
    Prompt selectPromptWithOption()
    {
        Prompt p = selectPrompt();
        p.options.push_back({"Output", m_toDots ? "Dot" : "Text"});
        return p;
    }
    bool keep(const Object& o) const override { return m_toDots ? ON_Text::Cast(o.geometry.get()) != nullptr : isDot(o); }
    const char* what() const override { return m_toDots ? "text to make dots of" : "dots to make text of"; }
    Step chosen(CommandContext& ctx) override
    {
        int n = 0;
        std::vector<ObjectId> made;
        for (ObjectId id : picked(ctx)) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            const std::string words = annotationText(*o->geometry);
            std::unique_ptr<ON_Geometry> g;
            if (const auto* d = ON_TextDot::Cast(o->geometry.get())) {
                // Lying in the construction plane at the dot's point, the style's height.
                g = makeText(words, ON_Plane(d->CenterPoint(), ctx.cplane.xaxis, ctx.cplane.yaxis));
            } else if (const auto* t = ON_Text::Cast(o->geometry.get())) {
                g = makeDot(t->Plane().origin, words);
            }
            if (!g) continue;
            const int layer = o->layer;
            ctx.doc.remove(id);
            made.push_back(ctx.doc.add(*g, layer));
            ++n;
        }
        ctx.doc.setSelection(made);
        return done(count(size_t(n), m_toDots ? "text made a dot" : "dot made text", m_toDots ? "texts made dots" : "dots made text") + ".");
    }
    bool m_toDots = false;
};

// ---------------------------------------------------------------- SetDimensionLayer, SelFontUse

class SetDimensionLayerCommand : public Command {
public:
    const char* name() const override { return "SetDimensionLayer"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!args.empty()) return input(ctx, Input::typed(args));
        Prompt p;
        const int now = ctx.doc.dimensionLayer();
        p.text = "Layer for new annotations <" + (now >= 0 ? ctx.doc.layers()[size_t(now)].name : std::string("the current layer")) + ">";
        p.options.push_back({"None", {}});
        for (const auto& l : ctx.doc.layers()) p.options.push_back({optionName(l.name), {}});
        return more(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancel();
        if (in.kind != Input::Kind::Text) return start(ctx, {});
        const std::string k = norm(in.text);
        if (k == "none" || k == "current") {
            ctx.doc.setDimensionLayer(-1);
            return done("New annotations go on the current layer.");
        }
        const auto& layers = ctx.doc.layers();
        for (size_t i = 0; i < layers.size(); ++i)
            if (norm(layers[i].name) == k) {
                ctx.doc.setDimensionLayer(int(i));
                return done("New annotations go on layer \"" + layers[i].name + "\".");
            }
        return more(Prompt{"Layer for new annotations", {{"None", {}}}}, "No layer named \"" + in.text + "\".");
    }
};

class SelFontUseCommand : public Command {
public:
    const char* name() const override { return "SelFontUse"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!args.empty()) return input(ctx, Input::typed(args));
        const auto fonts = fontsInUse(ctx.doc);
        if (fonts.empty()) return done("No text or dimensions in the model.");
        Prompt p;
        p.text = "Font whose text to select";
        for (const auto& f : fonts) p.options.push_back({optionName(f), {}});
        return more(p);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return cancel();
        if (in.kind != Input::Kind::Text) return start(ctx, {});
        std::vector<ObjectId> ids;
        for (const Object& o : ctx.doc.objects())
            if (o.geometry && ctx.doc.isVisible(o) && norm(annotationFontFamily(ctx.doc, o)) == norm(in.text)) ids.push_back(o.id);
        ctx.doc.setSelection(ids);
        return done(count(ids.size(), "object uses", "objects use") + " " + in.text + ".");
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("Annotationstyles", dn::AnnotationStylesPanelCommand("Annotationstyles"))
DN_COMMAND("EditAnnotationStyles", dn::AnnotationStylesPanelCommand("EditAnnotationStyles"))
DN_COMMAND("DupAnnotationStyle", dn::StyleChoiceCommand("DupAnnotationStyle", dn::StyleChoiceCommand::Kind::Duplicate))
DN_COMMAND("SetCurrentAnnotationStyle", dn::StyleChoiceCommand("SetCurrentAnnotationStyle", dn::StyleChoiceCommand::Kind::SetCurrent))
DN_COMMAND("SelAnnotationStyle", dn::StyleChoiceCommand("SelAnnotationStyle", dn::StyleChoiceCommand::Kind::Select))
DN_COMMAND("ImportAnnotationStyles", dn::ImportAnnotationStylesCommand())
DN_COMMAND("ScaleTextHeight", dn::ScaleTextHeightCommand())
DN_COMMAND("Arrowhead", dn::ArrowheadCommand())
DN_COMMAND("DimVolume", dn::DimVolumeCommand())
DN_COMMAND("FindText", dn::FindTextCommand())
DN_COMMAND("DrawOrder", dn::DrawOrderChoiceCommand())
DN_COMMAND("HatchBase", dn::HatchBaseCommand())
DN_COMMAND("HatchScale", dn::HatchScaleCommand())
DN_COMMAND("Togglehatchscaling", dn::ToggleHatchScalingCommand())
DN_COMMAND("ConvertDots", dn::ConvertDotsCommand())
DN_COMMAND("SetDimensionLayer", dn::SetDimensionLayerCommand())
DN_COMMAND("SelFontUse", dn::SelFontUseCommand())
