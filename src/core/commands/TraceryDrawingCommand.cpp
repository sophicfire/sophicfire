// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47F (docs/commands/tracery.md section 17): TraceryDrawing, the construction plate of a tracery graph, design,
// pattern or solid beside the finished tracery, shown in a window with a step slider that replays the construction (the
// givens, each step, each product, the bars, the pattern, the solid), or one stage written to a file (.svg, .png).
// Reads only: no undo step.
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <sstream>

#include "core/Command.h"
#include "core/Document.h"
#include "core/TraceryDesign.h"
#include "core/TraceryDoc.h"
#include "core/TraceryPattern.h"
#include "core/TraceryPlate.h"
#include "core/TracerySolid.h"
#include "core/Tr.h"

namespace dn {

namespace {

using namespace tracery;

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool isOption(const std::string& typed, const char* name) { return !typed.empty() && lower(typed) == lower(name); }
std::pair<std::string, std::string> splitOption(const std::string& text)
{
    const auto eq = text.find('=');
    if (eq == std::string::npos) return {text, {}};
    return {text.substr(0, eq), text.substr(eq + 1)};
}
std::optional<bool> yesNo(const std::string& v)
{
    const std::string l = lower(v);
    if (l == "yes" || l == "y" || l == "on" || l == "1" || l == "true") return true;
    if (l == "no" || l == "n" || l == "off" || l == "0" || l == "false") return false;
    return std::nullopt;
}
bool endsWith(const std::string& s, const char* e)
{
    const std::string x = e;
    return s.size() >= x.size() && lower(s.substr(s.size() - x.size())) == x;
}
Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

// What is remembered between runs (Stage, File and Target are this run's only).
struct DrawingSettings {
    bool letters = true, legend = true;
    std::string panels = "both";  // both, construction, finished
    int width = 1400;
};
DrawingSettings& drawingSettings()
{
    static DrawingSettings s;
    return s;
}

std::string lastTracery(const Document& doc)
{
    if (auto s = solidNames(doc); !s.empty()) return s.back();
    if (auto p = patternNames(doc); !p.empty()) return p.back();
    if (auto g = graphNames(doc); !g.empty()) return g.back();
    return {};
}

class TraceryDrawingCommand : public Command {
public:
    const char* name() const override { return "TraceryDrawing"; }
    bool recordsUndo() const override { return false; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        for (ObjectId id : ctx.doc.selected())
            if (std::string n = traceryNameOf(ctx.doc, id); !n.empty()) {
                m_target = n;
                break;
            }
        if (m_target.empty()) m_target = lastTracery(ctx.doc);
        std::istringstream words(args);
        std::string msg;
        for (std::string w; words >> w;)
            if (!option(ctx, w)) msg = trArgs("Unknown option \"%1\".", {w});
        if (!m_why.empty()) msg = m_why;
        if (!m_target.empty() && !ctx.optionsWaiting && msg.empty()) return run(ctx);
        Prompt p = prompt();
        p.enterAfterOptions = true;
        return cont(p, msg);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text && option(ctx, in.text)) return cont(prompt(), m_why);
        if (in.kind == Input::Kind::Enter) return run(ctx);
        if (in.kind == Input::Kind::Text) return cont(prompt(), "Unknown input: \"" + in.text + "\"");
        return cont(prompt(), tr("Press Enter to draw the plate."));
    }

private:
    DrawingSettings m_set = drawingSettings();  // this run's own options (two runs at once don't share them)
    std::string m_target, m_file, m_why;
    int m_stage = -1;  // -1: the whole plate

    Prompt prompt() const
    {
        Prompt p;
        p.text = m_target.empty() ? tr("No tracery graph, design, pattern or solid to draw (Escape)") : trArgs("Press Enter to draw the plate of %1", {m_target});
        p.options = {{"Target", m_target},
                     {"Stage", m_stage < 0 ? std::string("All") : std::to_string(m_stage)},
                     {"Panels", m_set.panels == "both" ? "Both" : m_set.panels == "construction" ? "Construction" : "Finished"},
                     {"Letters", m_set.letters ? "Yes" : "No"},
                     {"Legend", m_set.legend ? "Yes" : "No"},
                     {"Width", std::to_string(m_set.width)},
                     {"File", m_file.empty() ? std::string("None") : m_file}};
        return p;
    }

    bool option(CommandContext& ctx, const std::string& text)
    {
        m_why.clear();
        const auto [name, value] = splitOption(text);
        DrawingSettings next = m_set;
        auto flag = [&](const char* opt, bool& field) {
            if (value.empty()) return void(field = !field);
            auto b = yesNo(value);
            if (!b) m_why = std::string(opt) + ": Yes or No.";
            else field = *b;
        };
        if (isOption(name, "Target")) {
            std::string why;
            if (!plateSource(ctx.doc, value, why)) m_why = why + ".";
            else m_target = value;
            return true;
        }
        if (isOption(name, "Stage")) {
            if (lower(value) == "all" || value.empty()) m_stage = -1;
            else {
                char* end = nullptr;
                const long v = std::strtol(value.c_str(), &end, 10);
                if (!end || *end || v < 0) m_why = "Stage: a stage number from 0 (the givens), or All.";
                else m_stage = int(v);
            }
            return true;
        }
        if (isOption(name, "File")) {
            if (lower(value) == "none" || value.empty()) m_file.clear();
            else if (!endsWith(value, ".svg") && !endsWith(value, ".png")) m_why = "File: a path ending in .svg or .png (None).";
            else m_file = value;
            return true;
        }
        if (isOption(name, "Letters")) flag("Letters", next.letters);
        else if (isOption(name, "Legend")) flag("Legend", next.legend);
        else if (isOption(name, "Panels")) {
            const std::string l = lower(value);
            if (l.rfind("b", 0) == 0) next.panels = "both";
            else if (l.rfind("c", 0) == 0) next.panels = "construction";
            else if (l.rfind("f", 0) == 0) next.panels = "finished";
            else m_why = "Panels: Both, Construction or Finished.";
        } else if (isOption(name, "Width")) {
            char* end = nullptr;
            const long v = std::strtol(value.c_str(), &end, 10);
            if (!end || *end || v < 400 || v > 6000) m_why = "Width: 400 to 6000 pixels.";
            else next.width = int(v);
        } else
            return false;
        if (m_why.empty()) m_set = next, drawingSettings() = next;
        return true;
    }

    Step run(CommandContext& ctx)
    {
        if (m_target.empty()) return {Step::State::Done, {}, tr("No tracery graph, design, pattern or solid to draw.")};
        std::string why;
        auto src = plateSource(ctx.doc, m_target, why);
        if (!src) return {Step::State::Done, {}, why + "."};
        const std::vector<PlateStage> stages = plateStages(*src);
        if (m_stage >= int(stages.size()))
            return cont(prompt(), trArgs("Stage: %1 has stages 0 to %2.", {m_target, std::to_string(stages.size() - 1)}));
        PlateOptions o;
        o.letters = m_set.letters;
        o.legend = m_set.legend;
        o.width = m_set.width;
        o.construction = m_set.panels != "finished";
        o.finished = m_set.panels != "construction";
        std::vector<std::string> frames, captions;
        for (size_t i = 0; i < stages.size(); ++i) {
            PlateOptions f = o;
            f.stage = int(i);
            frames.push_back(plateSvg(*src, f));
            captions.push_back(stages[i].kind + ": " + (stages[i].label.empty() ? std::string() : stages[i].label + "  ") + stages[i].line);
        }
        frames.push_back(plateSvg(*src, o));  // the whole plate last
        captions.push_back(tr("the whole plate"));
        const int at = m_stage < 0 ? int(frames.size()) - 1 : m_stage;
        int steps = 0, products = 0;
        for (const PlateStage& s : stages) steps += s.kind == "step", products += s.kind == "product";
        std::ostringstream said;
        said << m_target << ": " << stages.size() << " stages (the givens, " << steps << " steps, " << products << " products";
        for (const PlateStage& s : stages)
            if (s.kind == "bars" || s.kind == "pattern" || s.kind == "solid") said << ", " << s.kind;
        said << "), " << plateLetters(*src).size() << " letters.";
        if (!m_file.empty()) {
            if (ctx.plateOut) {
                const std::string err = ctx.plateOut(frames, captions, at, m_target, m_file);
                if (!err.empty()) return {Step::State::Done, {}, trArgs("Could not write %1: %2", {m_file, err})};
            } else {
                if (!endsWith(m_file, ".svg")) return {Step::State::Done, {}, tr("Without a window only .svg can be written.")};
                FILE* fp = std::fopen(m_file.c_str(), "wb");
                if (!fp) return {Step::State::Done, {}, trArgs("Could not write %1.", {m_file})};
                std::fwrite(frames[size_t(at)].data(), 1, frames[size_t(at)].size(), fp);
                std::fclose(fp);
            }
            said << " " << trArgs("Written to %1.", {m_file});
        } else if (ctx.plateOut && ctx.windows()) {
            const std::string err = ctx.plateOut(frames, captions, at, m_target, "");
            if (!err.empty()) said << " " << err;
        } else
            said << " " << tr("Give File= to write it (.svg, .png); dn.tracery.plate reads every stage.");
        return {Step::State::Done, {}, said.str()};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("TraceryDrawing", dn::TraceryDrawingCommand())
