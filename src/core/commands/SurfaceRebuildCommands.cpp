// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// RebuildUV, MakeUniformUV, ConvertToSingleSpans, FitSrf (docs/commands/surface_rebuild_family.md): pick surfaces and
// polysurfaces; settings on the command line; the result replaces the original (DeleteInput) in one undo step.
// RebuildUV and FitSrf show the new control points and the deviation before Enter.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

#include "core/Command.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/SurfaceRebuild.h"

namespace dn {

namespace {

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

bool isOption(const std::string& typed, const char* name)
{
    const std::string t = lower(typed);
    return !t.empty() && lower(name).rfind(t, 0) == 0;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

const char* const kDirections[3] = {"U", "V", "Both"};

class SurfaceRefitCommand : public Command {
public:
    enum class Kind { RebuildUV, MakeUniformUV, SingleSpans, FitSrf };
    explicit SurfaceRefitCommand(Kind k) : m_kind(k), m_direction(k == Kind::RebuildUV ? 0 : 2) {}

    const char* name() const override
    {
        switch (m_kind) {
        case Kind::RebuildUV: return "RebuildUV";
        case Kind::MakeUniformUV: return "MakeUniformUV";
        case Kind::SingleSpans: return "ConvertToSingleSpans";
        case Kind::FitSrf: return "FitSrf";
        }
        return "";
    }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_tolerance = ctx.doc.absoluteTolerance();
        if (!targets(ctx).empty()) return take(ctx, args);
        return cont(prompt(ctx));
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            if (m_stage == Stage::Value) {
                m_stage = Stage::Settings;
                return cont(prompt(ctx));
            }
            return {Step::State::Cancelled, {}, {}};
        }
        if (m_stage == Stage::Select) {
            if (in.kind == Input::Kind::Enter) {
                if (targets(ctx).empty()) return {Step::State::Cancelled, {}, "No surfaces selected."};
                return take(ctx, {});
            }
            return cont(prompt(ctx), "Select surfaces or polysurfaces in a viewport, then press Enter.");
        }
        if (m_stage == Stage::Value) {
            if (in.kind == Input::Kind::Enter) {
                m_stage = Stage::Settings;
                return cont(prompt(ctx));
            }
            if (in.kind != Input::Kind::Text) return cont(prompt(ctx));
            std::string msg = setValue(in.text);
            if (!msg.empty()) return cont(prompt(ctx), msg);
            m_stage = Stage::Settings;
            return cont(prompt(ctx), recompute(ctx));
        }
        // Settings.
        if (in.kind == Input::Kind::Enter) return finish(ctx);
        if (in.kind != Input::Kind::Text) return cont(prompt(ctx));
        return setting(ctx, in.text);
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        if (m_stage == Stage::Select || (m_kind != Kind::RebuildUV && m_kind != Kind::FitSrf)) return pv;
        for (const auto& [id, change] : m_results)
            for (const auto& b : change.breps) {
                for (auto& piece : wireframe(*b)) pv.shapes.push_back(std::move(piece));
                for (int fi = 0; fi < b->m_F.Count(); ++fi)
                    if (const auto* s = ON_NurbsSurface::Cast(b->m_F[fi].SurfaceOf()))
                        for (int i = 0; i < s->CVCount(0); ++i)
                            for (int j = 0; j < s->CVCount(1); ++j) {
                                ON_3dPoint p;
                                s->GetCV(i, j, p);
                                pv.markers.push_back(p);
                            }
            }
        if (m_problem.empty()) pv.readout = "deviation " + lengthText(ctx.doc, m_deviation, 4);
        return pv;
    }

private:
    enum class Stage { Select, Settings, Value };
    enum class Field { PointCount, Tolerance, UDegree, VDegree };

    std::vector<ObjectId> targets(const CommandContext& ctx) const
    {
        std::vector<ObjectId> ids;
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id))
                if (const auto* b = ON_Brep::Cast(o->geometry.get()); b && b->m_F.Count() > 0) ids.push_back(id);
        return ids;
    }

    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        if (m_stage == Stage::Select) {
            p.text = "Select surfaces or polysurfaces. Press Enter when done";
            p.selectObjects = true;
            return p;
        }
        if (m_stage == Stage::Value) {
            switch (m_field) {
            case Field::PointCount: p.text = "Point count (a number, or +n / -n to add or take away) <" + m_count.text() + ">"; break;
            case Field::Tolerance: p.text = "Fitting tolerance <" + lengthText(ctx.doc, m_fitTol, 4) + ">"; break;
            case Field::UDegree: p.text = "U degree <" + std::to_string(m_uDegree) + ">"; break;
            case Field::VDegree: p.text = "V degree <" + std::to_string(m_vDegree) + ">"; break;
            }
            return p;
        }
        switch (m_kind) {
        case Kind::RebuildUV:
            p.text = "Press Enter to rebuild";
            p.options.push_back({"Direction", kDirections[m_direction]});
            p.options.push_back({"PointCount", m_count.text()});
            break;
        case Kind::MakeUniformUV:
            p.text = "Press Enter to make uniform";
            p.options.push_back({"Direction", kDirections[m_direction]});
            break;
        case Kind::FitSrf: {
            p.text = "Press Enter to fit";
            char buf[32];
            std::snprintf(buf, sizeof buf, "%g", m_fitTol);
            p.options.push_back({"Tolerance", buf});
            p.options.push_back({"UDegree", std::to_string(m_uDegree)});
            p.options.push_back({"VDegree", std::to_string(m_vDegree)});
            break;
        }
        case Kind::SingleSpans: break;
        }
        p.options.push_back({"DeleteInput", m_deleteInput ? "Yes" : "No"});
        return p;
    }

    Step take(CommandContext& ctx, const std::string& args)
    {
        m_ids = targets(ctx);
        if (m_ids.empty()) return {Step::State::Cancelled, {}, "No surfaces selected."};
        if (m_kind == Kind::RebuildUV) {
            // Start from the first surface's own count in the direction.
            ON_NurbsSurface n;
            const auto* b = ON_Brep::Cast(ctx.doc.find(m_ids[0])->geometry.get());
            if (b->m_F[0].SurfaceOf() && b->m_F[0].SurfaceOf()->GetNurbForm(n)) m_count = {freePoints(n, m_direction == 1 ? 1 : 0), false};
        }
        if (m_kind == Kind::FitSrf) m_fitTol = ctx.doc.absoluteTolerance();
        ctx.doc.clearSelection();
        m_stage = Stage::Settings;
        if (m_kind == Kind::SingleSpans) {
            recompute(ctx);
            return finish(ctx);
        }
        // Options typed after the command name (a macro): "U 4", "Both +2".
        std::string msg = recompute(ctx);
        if (!args.empty()) {
            size_t at = 0;
            while (at < args.size()) {
                const size_t sp = args.find(' ', at);
                const std::string word = args.substr(at, sp == std::string::npos ? std::string::npos : sp - at);
                at = sp == std::string::npos ? args.size() : sp + 1;
                if (word.empty()) continue;
                Step s = setting(ctx, word);
                if (s.state != Step::State::Continue) return s;
                if (m_stage == Stage::Value) {
                    m_stage = Stage::Settings;
                }
                msg = s.message;
            }
        }
        return cont(prompt(ctx), msg);
    }

    std::string setValue(const std::string& text)
    {
        if (m_field == Field::PointCount) {
            PointCount c;
            if (!parsePointCount(text, c)) return "Type a whole number, or +n / -n.";
            m_count = c;
            return {};
        }
        const auto n = parseNumber(text);
        if (m_field == Field::Tolerance) {
            if (!n || !(*n > 0)) return "Type a number more than 0.";
            m_fitTol = *n;
            return {};
        }
        if (!n || *n < 1 || *n > 11 || *n != std::floor(*n)) return "Type a degree from 1 to 11.";
        (m_field == Field::UDegree ? m_uDegree : m_vDegree) = int(*n);
        return {};
    }

    Step setting(CommandContext& ctx, const std::string& text)
    {
        if (m_kind == Kind::RebuildUV || m_kind == Kind::MakeUniformUV) {
            for (int d = 0; d < 3; ++d)
                if (lower(text) == lower(kDirections[d])) {
                    m_direction = d;
                    return cont(prompt(ctx), recompute(ctx));
                }
            if (isOption(text, "Direction")) {
                m_direction = (m_direction + 1) % 3;
                return cont(prompt(ctx), recompute(ctx));
            }
        }
        if (m_kind == Kind::RebuildUV) {
            PointCount c;
            if (parsePointCount(text, c)) {  // a count typed alone
                m_count = c;
                return cont(prompt(ctx), recompute(ctx));
            }
            if (isOption(text, "PointCount")) return ask(ctx, Field::PointCount);
        }
        if (m_kind == Kind::FitSrf) {
            if (isOption(text, "Tolerance")) return ask(ctx, Field::Tolerance);
            if (isOption(text, "UDegree")) return ask(ctx, Field::UDegree);
            if (isOption(text, "VDegree")) return ask(ctx, Field::VDegree);
            if (const auto n = parseNumber(text); n && *n > 0) {  // a number alone: the tolerance
                m_fitTol = *n;
                return cont(prompt(ctx), recompute(ctx));
            }
        }
        if (isOption(text, "DeleteInput")) {
            m_deleteInput = !m_deleteInput;
            return cont(prompt(ctx));
        }
        return cont(prompt(ctx), "Unknown input: \"" + text + "\"");
    }

    Step ask(const CommandContext& ctx, Field f)
    {
        m_field = f;
        m_stage = Stage::Value;
        return cont(prompt(ctx));
    }

    // Every chosen object changed with the current settings (kept for the preview and for Enter); the line to say.
    std::string recompute(const CommandContext& ctx)
    {
        m_results.clear();
        m_problem.clear();
        m_deviation = 0;
        const double tol = ctx.doc.absoluteTolerance();
        for (ObjectId id : m_ids) {
            const auto* b = ON_Brep::Cast(ctx.doc.find(id)->geometry.get());
            SurfaceChange r;
            switch (m_kind) {
            case Kind::RebuildUV: {
                const int dir = m_direction;
                const PointCount count = m_count;
                r = changeEachFace(*b, [&](const ON_Brep& f, double& dev, std::string& why) {
                    return rebuildFaceUV(f, dir, count, tol, dev, why);
                }, tol);
                break;
            }
            case Kind::MakeUniformUV: {
                const int dir = m_direction;
                r = changeEachFace(*b, [&](const ON_Brep& f, double& dev, std::string& why) {
                    return makeUniformFaceUV(f, dir, tol, dev, why);
                }, tol);
                break;
            }
            case Kind::SingleSpans: r = convertToSingleSpans(*b, tol); break;
            case Kind::FitSrf: {
                const double fitTol = m_fitTol;
                const int ud = m_uDegree, vd = m_vDegree;
                r = changeEachFace(*b, [&](const ON_Brep& f, double& dev, std::string& why) {
                    return fitFace(f, fitTol, ud, vd, tol, dev, why);
                }, tol);
                break;
            }
            }
            if (r.breps.empty()) {
                m_problem = r.why.empty() ? "Nothing could be made." : r.why;
                m_results.clear();
                return m_problem;
            }
            m_deviation = std::max(m_deviation, r.deviation);
            m_results.emplace_back(id, std::move(r));
        }
        return summary(ctx, false);
    }

    std::string summary(const CommandContext& ctx, bool done) const
    {
        std::string s;
        if (done) {
            const size_t n = m_results.size();
            switch (m_kind) {
            case Kind::RebuildUV: s = " rebuilt."; break;
            case Kind::MakeUniformUV: s = " made uniform."; break;
            case Kind::SingleSpans: s = " converted to single spans."; break;
            case Kind::FitSrf: s = " fitted."; break;
            }
            s = std::to_string(n) + (n == 1 ? " object" : " objects") + s;
        }
        if (m_kind == Kind::SingleSpans) {
            size_t faces = 0;
            for (const auto& r : m_results)
                for (const auto& b : r.second.breps) faces += size_t(b->m_F.Count());
            return s + " " + std::to_string(faces) + (faces == 1 ? " face." : " faces.");
        }
        if (!m_results.empty() && (m_kind == Kind::FitSrf || m_kind == Kind::RebuildUV)) {
            const auto& r = m_results.front().second;
            s += (s.empty() ? "" : " ") + std::to_string(r.uPoints) + " x " + std::to_string(r.vPoints) + " points.";
        }
        return s + (s.empty() ? "" : " ") + "Maximum deviation " + lengthText(ctx.doc, m_deviation, 4) + ".";
    }

    Step finish(CommandContext& ctx)
    {
        if (m_results.empty()) {
            if (m_kind == Kind::SingleSpans) return {Step::State::Cancelled, {}, m_problem};
            return cont(prompt(ctx), m_problem.empty() ? "Nothing to change." : m_problem);
        }
        std::vector<ObjectId> made;
        for (auto& [id, r] : m_results) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            const int layer = o->layer;
            const ON_Plane frame = o->frame;
            size_t first = 0;
            if (m_deleteInput && ctx.doc.replace(id, *r.breps[0])) {
                made.push_back(id);
                first = 1;
            }
            for (size_t i = first; i < r.breps.size(); ++i)
                if (ObjectId nid = ctx.doc.add(*r.breps[i], layer, &frame)) made.push_back(nid);
        }
        ctx.doc.setSelection(made);
        return {Step::State::Done, {}, summary(ctx, true)};
    }

    Kind m_kind;
    Stage m_stage = Stage::Select;
    Field m_field = Field::PointCount;
    int m_direction;
    PointCount m_count{10, false};
    double m_fitTol = 0.001, m_tolerance = 0.001;
    int m_uDegree = 3, m_vDegree = 3;
    bool m_deleteInput = true;
    std::vector<ObjectId> m_ids;
    std::vector<std::pair<ObjectId, SurfaceChange>> m_results;
    double m_deviation = 0;
    std::string m_problem;
};

}  // namespace

}  // namespace dn

DN_COMMAND("RebuildUV", dn::SurfaceRefitCommand(dn::SurfaceRefitCommand::Kind::RebuildUV))
DN_COMMAND("MakeUniformUV", dn::SurfaceRefitCommand(dn::SurfaceRefitCommand::Kind::MakeUniformUV))
DN_COMMAND("ConvertToSingleSpans", dn::SurfaceRefitCommand(dn::SurfaceRefitCommand::Kind::SingleSpans))
DN_COMMAND("FitSrf", dn::SurfaceRefitCommand(dn::SurfaceRefitCommand::Kind::FitSrf))
