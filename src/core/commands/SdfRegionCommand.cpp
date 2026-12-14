// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 54B: SDFRegion. Puts an SdfRegion modifier layer (core/SdfRegion.h) on the selected objects: an SDF object's shape
// worked into each of them only where a field object (the region) says, the rest left exactly as it was.
//
//   SDFRegion [Op=Union Blend=1 Mode=Auto MaxDepth=0 Resolution=64]
//     1. the objects to change (surfaces, polysurfaces, SubD, meshes; selected first or picked)
//     2. the SDF object, and a field object for the region (none: everywhere); Part=#id and Mask=#id may be typed instead
//
// The layer stays live: moving or editing the SDF object or the field works it out again (modifiers op=set changes it).
//
// Card SDFR-2 (docs/commands/batch54_plan.md, "SDFR-2 完成"):
//   - the options are marked (OptionState::kind), so clicking one on the command line asks for its value (Op and Mode
//     from their lists, Blend, MaxDepth and Resolution as numbers) and the typed value goes to it; Name=Value, a bare
//     choice word (Subtract, Replace) and the panel's "~Name=Value" (a slider moving) work too;
//   - once the objects and the SDF object are known, the result shows as a preview (worked out in the background, at
//     the layer's coarse resolution, the same path as the layer itself), the objects it replaces hidden meanwhile; every
//     option change works it out again; Enter makes it.

#include <algorithm>
#include <cctype>
#include <chrono>
#include <future>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/Document.h"
#include "core/Fields.h"
#include "core/Meshing.h"
#include "core/Modifiers.h"
#include "core/Sdf.h"
#include "core/Tr.h"

namespace dn {

namespace {

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

std::string lowerText(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

const char* const kOps[] = {"Union", "Subtract", "Intersect"};
const char* const kModes[] = {"Auto", "Displace", "Replace"};

// The preview's work: each object's layer applied coarse (applyModifier, fine false: half the resolution), in the
// background.
struct PreviewJob {
    struct One {
        ObjectId id = 0;
        std::shared_ptr<const ON_Geometry> input;
        Modifier layer;
    };
    std::vector<One> objects;
    double tol = 0.001;
};
struct PreviewOutcome {
    std::vector<std::shared_ptr<const ON_Geometry>> results;
    std::vector<std::string> notes;  // per object: the layer's note, or why nothing came out
    double seconds = 0;
    bool ok = false;
};

PreviewOutcome runPreview(const PreviewJob& job)
{
    const auto t0 = std::chrono::steady_clock::now();
    PreviewOutcome o;
    o.ok = !job.objects.empty();
    for (const auto& one : job.objects) {
        std::string why;
        const ModifierStack none;
        auto g = applyModifier(one.layer, *one.input, none, job.tol, false, why);
        if (g) o.results.push_back(std::shared_ptr<const ON_Geometry>(std::move(g)));
        else o.ok = false;
        o.notes.push_back(why);
    }
    o.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return o;
}

class SdfRegionCommand : public Command {
public:
    ~SdfRegionCommand() override
    {
        if (m_running) m_running->wait();  // the background work holds nothing of ours, but ends before we do
        unhide();
    }
    const char* name() const override { return "SDFRegion"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_doc = &ctx.doc;
        std::istringstream words(args);
        for (std::string w; words >> w;)
            if (!option(ctx, w)) return cancelled(m_said.empty() ? tr("Unknown input: \"%1\"", w) : m_said);
        m_bases = bases(ctx.doc);
        // An SDF object (and a field) selected with them: the shape (and the region).
        for (ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && o->geometry) {
                if (isSdf(*o->geometry) && m_part.empty()) m_part = "#" + std::to_string(id);
                else if (isField(*o->geometry) && m_mask.empty()) m_mask = "#" + std::to_string(id);
            }
        if (!m_bases.empty()) {
            ctx.doc.setSelection({});
            if (!m_part.empty()) return cont(partPrompt(), tr("Press Enter to work the SDF object in."));
            return cont(partPrompt());
        }
        return cont(basePrompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) {
            unhide();
            return cancelled();
        }
        if (in.kind == Input::Kind::Text) {
            m_said.clear();
            const bool ok = option(ctx, in.text);
            const Prompt p = m_bases.empty() ? basePrompt() : partPrompt();
            if (!ok) return cont(p, m_said.empty() ? tr("Unknown input: \"%1\". Options are typed Name=Value (Blend=10), or click one.", in.text) : m_said);
            return cont(p, m_said);
        }
        if (in.kind != Input::Kind::Enter) return cont(m_bases.empty() ? basePrompt() : partPrompt());
        if (m_bases.empty()) {
            m_bases = bases(ctx.doc);
            if (m_bases.empty()) return cancelled(tr("Nothing selected to change."));
            // The SDF object (and a field) picked with them, as at the start.
            for (ObjectId id : ctx.doc.selected())
                if (const Object* o = ctx.doc.find(id); o && o->geometry) {
                    if (isSdf(*o->geometry) && m_part.empty()) m_part = "#" + std::to_string(id);
                    else if (isField(*o->geometry) && m_mask.empty()) m_mask = "#" + std::to_string(id);
                }
            ctx.doc.setSelection({});
            if (!m_part.empty()) return cont(partPrompt(), tr("Press Enter to work the SDF object in."));
            return cont(partPrompt());
        }
        takePicked(ctx.doc);
        if (m_part.empty() && m_previewPart) m_part = "#" + std::to_string(m_previewPart);
        if (m_part.empty()) return cont(partPrompt(), tr("Select an SDF object (SDFNew, SDFFromObjects) for the shape."));
        return finish(ctx);
    }
    Preview preview(const CommandContext& ctx, const ON_3dPoint&) const override
    {
        Preview pv;
        if (m_bases.empty() || m_finishing) return pv;
        // The SDF object picked at this prompt (not yet taken with Enter); once previewed, that one (it is hidden then).
        std::string part = m_part.empty() && m_previewPart ? "#" + std::to_string(m_previewPart) : m_part, mask = m_mask;
        pickedNow(ctx.doc, part, mask);
        if (part.empty()) return pv;
        std::string key = part + "|" + mask;
        for (ObjectId id : m_bases)
            if (const Object* o = ctx.doc.find(id)) key += "|" + std::to_string(id) + "@" + std::to_string(reinterpret_cast<std::uintptr_t>(o->geometry.get()));
        if (const Object* p = ctx.doc.find(ObjectId(std::strtoull(part.c_str() + 1, nullptr, 10))))
            key += "|p@" + std::to_string(reinterpret_cast<std::uintptr_t>(p->geometry.get()));
        if (const Object* p = mask.empty() ? nullptr : ctx.doc.find(ObjectId(std::strtoull(mask.c_str() + 1, nullptr, 10))))
            key += "|m@" + std::to_string(reinterpret_cast<std::uintptr_t>(p->geometry.get()));
        for (const auto& [k, v] : m_params) key += "|" + k + "=" + v;
        if (key != m_previewKey) {
            m_previewKey = key;
            if (auto job = previewJob(ctx.doc, part, mask)) {
                if (m_running) m_pending = std::move(*job);
                else m_running = std::async(std::launch::async, runPreview, std::move(*job));
                m_previewPart = ObjectId(std::strtoull(part.c_str() + 1, nullptr, 10));
            }
        }
        for (const auto& m : m_previewMeshes) pv.meshes.push_back({m, ON_Color(120, 170, 220)});
        pv.readout = m_previewText;
        return pv;
    }
    bool poll(std::string&) override
    {
        if (!m_running || m_running->wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        PreviewOutcome o = m_running->get();
        m_running.reset();
        if (m_pending) {
            m_running = std::async(std::launch::async, runPreview, std::move(*m_pending));
            m_pending.reset();
        }
        adopt(o);
        return true;
    }

private:
    Document* m_doc = nullptr;
    std::vector<ObjectId> m_bases;
    std::string m_part, m_mask, m_said;
    std::vector<std::pair<std::string, std::string>> m_params;  // Op, Blend, Mode, MaxDepth, Resolution as typed
    // The preview (card SDFR-2).
    mutable std::string m_previewKey;
    mutable std::optional<std::future<PreviewOutcome>> m_running;
    mutable std::optional<PreviewJob> m_pending;
    mutable ObjectId m_previewPart = 0;
    std::vector<std::shared_ptr<const DisplayMesh>> m_previewMeshes;
    std::vector<std::shared_ptr<const ON_Geometry>> m_previewResults;
    std::string m_previewText;
    bool m_hiding = false;
    bool m_finishing = false;  // the layers are being put on: no new preview

    static unsigned baseKinds() { return SelectMeshes | SelectSubD | SelectSurfaces | SelectPolysurfaces; }
    static std::vector<ObjectId> bases(const Document& doc)
    {
        std::vector<ObjectId> ids;
        for (ObjectId id : doc.selected())
            if (const Object* o = doc.find(id); o && o->geometry && selectKindAllows(baseKinds(), *o->geometry) && !isSdf(*o->geometry))
                ids.push_back(id);
        return ids;
    }
    // The SDF object and field picked at the second prompt (not yet taken with Enter).
    static void pickedNow(const Document& doc, std::string& part, std::string& mask)
    {
        for (ObjectId id : doc.selected())
            if (const Object* o = doc.find(id); o && o->geometry) {
                if (isSdf(*o->geometry) && part.empty()) part = "#" + std::to_string(id);
                else if (isField(*o->geometry) && mask.empty()) mask = "#" + std::to_string(id);
            }
    }
    void takePicked(const Document& doc) { pickedNow(doc, m_part, m_mask); }
    std::string value(const char* n, const char* fallback) const
    {
        for (const auto& [k, v] : m_params)
            if (lowerText(k) == lowerText(n)) return v;
        return fallback;
    }
    std::vector<OptionState> options() const
    {
        using K = OptionState::Kind;
        std::vector<OptionState> o = {{"Op", value("Op", "Union"), {"Union", "Subtract", "Intersect"}},
                                      {"Blend", value("Blend", "0")},
                                      {"Mode", value("Mode", "Auto"), {"Auto", "Displace", "Replace"}},
                                      {"MaxDepth", value("MaxDepth", "0")},
                                      {"Resolution", value("Resolution", "64")}};
        o[0].kind = K::Choice, o[1].kind = K::Number, o[2].kind = K::Choice, o[3].kind = K::Number, o[4].kind = K::Number;
        return o;
    }
    Prompt basePrompt() const
    {
        Prompt p;
        p.selectObjects = true;
        p.selectKinds = baseKinds();
        p.text = tr("Select surfaces, polysurfaces, SubD or meshes to work an SDF shape into. Press Enter when done");
        p.options = options();
        p.valueOptions = true;
        return p;
    }
    Prompt partPrompt() const
    {
        Prompt p;
        p.selectObjects = true;
        p.selectKinds = SelectMeshes | SelectPoints;
        p.text = m_part.empty() ? tr("Select the SDF object, and a field object for the region (none: everywhere). Press Enter")
                                : tr("Press Enter to make it, or change the options (the preview follows them)");
        p.options = options();
        p.valueOptions = true;
        return p;
    }
    bool option(CommandContext& ctx, std::string text)
    {
        if (!text.empty() && text.front() == '~') text = text.substr(1);  // the panel's slider while it moves: the same here
        const auto eq = text.find('=');
        std::string name = eq == std::string::npos ? text : text.substr(0, eq);
        std::string value = eq == std::string::npos ? std::string() : text.substr(eq + 1);
        std::string n = lowerText(name);
        // A bare choice word: Subtract is Op=Subtract, Replace is Mode=Replace.
        if (eq == std::string::npos) {
            for (const char* c : kOps)
                if (n == lowerText(c)) name = "Op", value = c, n = "op";
            for (const char* c : kModes)
                if (n == lowerText(c)) name = "Mode", value = c, n = "mode";
        }
        if (n == "part" || n == "mask") {
            std::string v = value;
            if (!v.empty() && v.front() == '#') v = v.substr(1);
            const Object* o = v.empty() ? nullptr : ctx.doc.find(ObjectId(std::strtoull(v.c_str(), nullptr, 10)));
            if (n == "part" && !(o && o->geometry && isSdf(*o->geometry))) return m_said = tr("Part takes an SDF object as #id."), false;
            if (n == "mask" && !(o && o->geometry && isField(*o->geometry))) return m_said = tr("Mask takes a field object as #id."), false;
            (n == "part" ? m_part : m_mask) = "#" + std::to_string(o->id);
            return true;
        }
        static const char* const names[] = {"Op", "Blend", "Mode", "MaxDepth", "Resolution"};
        for (const char* k : names)
            if (n == lowerText(k)) {
                if (value.empty()) return m_said = tr("%1 takes a value: click it and type one, or type %1=<value>.", k), false;
                // Checked on a scratch layer, so a bad value is said now.
                Modifier probe = defaultModifier(ModKind::SdfRegion, ON_Mesh(), ON_Plane::World_xy);
                std::string why;
                if (!setParam(probe, k, value, nullptr, why)) return m_said = why, false;
                // Kept as the layer holds it (Op=sub is Op=Subtract).
                if (const ModParam* p = probe.param(k); p && (n == "op" || n == "mode")) value = p->text;
                m_params.erase(std::remove_if(m_params.begin(), m_params.end(), [&](const auto& p) { return lowerText(p.first) == n; }),
                               m_params.end());
                m_params.emplace_back(k, value);
                return true;
            }
        return false;
    }
    // The layer as it will be put on object `id` (with its input), or nothing with `why`.
    std::optional<PreviewJob::One> layerFor(const Document& doc, ObjectId id, const std::string& part, const std::string& mask, std::string& why) const
    {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) return std::nullopt;
        auto s = stackOf(doc, *o);
        auto input = layerInput(*s, s->layers.size(), doc.absoluteTolerance());
        if (!input) input = o->geometry;
        PreviewJob::One one;
        one.id = id;
        one.input = input;
        one.layer = defaultModifier(ModKind::SdfRegion, *input, ON_Plane::World_xy);
        bool ok = setParam(one.layer, "Part", part, &doc, why);
        if (ok && !mask.empty()) ok = setParam(one.layer, "Mask", mask, &doc, why);
        for (const auto& [k, v] : m_params)
            if (ok) ok = setParam(one.layer, k, v, &doc, why);
        if (!ok) return std::nullopt;
        return one;
    }
    std::optional<PreviewJob> previewJob(const Document& doc, const std::string& part, const std::string& mask) const
    {
        PreviewJob job;
        job.tol = doc.absoluteTolerance();
        for (ObjectId id : m_bases) {
            std::string why;
            if (auto one = layerFor(doc, id, part, mask, why)) job.objects.push_back(std::move(*one));
        }
        if (job.objects.empty()) return std::nullopt;
        return job;
    }
    void adopt(const PreviewOutcome& o)
    {
        m_previewMeshes.clear();
        m_previewResults = o.results;
        for (const auto& g : o.results) {
            if (const auto* m = ON_Mesh::Cast(g.get())) m_previewMeshes.push_back(std::make_shared<const DisplayMesh>(displayOfMeshObject(*m)));
            else if (auto dm = cachedMesh(g)) m_previewMeshes.push_back(dm);
        }
        std::string line;
        for (const std::string& n : o.notes)
            if (!n.empty()) line += (line.empty() ? "" : "; ") + n;
        char buf[64];
        std::snprintf(buf, sizeof buf, "%.2f s", o.seconds);
        m_previewText = o.ok ? tr("Preview (coarse, %1): %2", std::string(buf), line) : tr("No preview: %1", line);
        // The objects it replaces (and the SDF object, which the result holds) hidden while the preview shows.
        if (m_doc && !m_previewMeshes.empty()) {
            std::set<ObjectId> hide(m_bases.begin(), m_bases.end());
            if (m_previewPart) hide.insert(m_previewPart);
            m_doc->setStepView(std::move(hide), {});
            m_hiding = true;
        } else {
            unhide();
        }
    }
    void unhide()
    {
        if (m_doc && m_hiding) m_doc->setStepView({}, {});
        m_hiding = false;
    }
    Step finish(CommandContext& ctx)
    {
        m_finishing = true;
        if (m_running) m_running->wait();  // its result is not wanted now
        m_pending.reset();
        unhide();
        std::string report;
        std::vector<ObjectId> changed;
        for (ObjectId id : m_bases) {
            const Object* o = ctx.doc.find(id);
            if (!o || !o->geometry) continue;
            auto s = stackOf(ctx.doc, *o);
            auto n = editedCopy(*s, s->layers.size());
            const auto input = layerInput(*n, n->layers.size(), ctx.doc.absoluteTolerance());
            Modifier m = defaultModifier(ModKind::SdfRegion, input ? *input : *o->geometry, ON_Plane::World_xy);
            m.id = "m" + std::to_string(n->nextId++);
            std::string why;
            bool ok = setParam(m, "Part", m_part, &ctx.doc, why);
            if (ok && !m_mask.empty()) ok = setParam(m, "Mask", m_mask, &ctx.doc, why);
            for (const auto& [k, v] : m_params)
                if (ok) ok = setParam(m, k, v, &ctx.doc, why);
            if (!ok) return cancelled(why);
            n->layers.push_back(std::move(m));
            std::vector<std::string> problems;
            if (!applyStack(ctx.doc, id, n, &why, &problems)) return cancelled(why);
            const Object* after = ctx.doc.find(id);
            std::string line = problems.empty() ? std::string() : problems.front();
            if (after && after->modifiers && !after->modifiers->cache.empty() && !after->modifiers->cache.back().note.empty())
                line = after->modifiers->cache.back().note;
            report += "\n#" + std::to_string(id) + ": " + line;
            changed.push_back(id);
        }
        ctx.doc.setSelection(changed);
        return done(tr("SdfRegion layer put on %1 object(s).", changed.size()) + report);
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("SDFRegion", dn::SdfRegionCommand())
