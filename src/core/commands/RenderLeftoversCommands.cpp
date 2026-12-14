// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 20, render_leftovers card (docs/commands/render_leftovers.md):
//   ShowSafeFrame         the frame round the part of the view a picture of the chosen size takes (On, Off, Toggle;
//                         Width, Height, Aspect, PerspectiveOnly). One file setting, one undo step.
//   RenderMeshProperties  the selected surfaces' and polysurfaces' own display mesh precision (Mesh=UseDocument, Coarse,
//                         Smooth, Custom; MaxAngle, MaxDistance, MaxEdge, MinEdge for Custom). One undo step.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/DocSettings.h"
#include "core/Document.h"

namespace dn {

namespace {

std::string lowerOf(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::vector<std::string> wordsOf(const std::string& text)
{
    std::vector<std::string> out;
    std::istringstream in(text);
    std::string w;
    while (in >> w) out.push_back(w);
    return out;
}

std::optional<double> numberOf(const std::string& text)
{
    char* end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    if (text.empty() || !end || *end || !std::isfinite(v)) return std::nullopt;
    return v;
}

std::optional<bool> yesNo(const std::string& text)
{
    const std::string l = lowerOf(text);
    if (l == "yes" || l == "y" || l == "on" || l == "true" || l == "1") return true;
    if (l == "no" || l == "n" || l == "off" || l == "false" || l == "0") return false;
    return std::nullopt;
}

std::string numberText(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

// ---- ShowSafeFrame

class ShowSafeFrameCommand : public Command {
public:
    const char* name() const override { return "ShowSafeFrame"; }
    // Card 77G: Width=, Height=, Aspect=, PerspectiveOnly= on the line are read here (the generic Name=Value hold did not
    // reach a command that ends in start).
    bool takesArguments() const override { return true; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        SafeFrame f = ctx.doc.docExtras().safeFrame;
        bool switched = false;  // On, Off or Toggle typed
        bool sized = false;
        double aspect = 0;
        for (const std::string& word : wordsOf(args)) {
            const auto eq = word.find('=');
            const std::string key = lowerOf(eq == std::string::npos ? word : word.substr(0, eq));
            const std::string value = eq == std::string::npos ? std::string() : word.substr(eq + 1);
            if (eq == std::string::npos && (key == "on" || key == "off" || key == "toggle")) {
                f.on = key == "on" ? true : key == "off" ? false : !f.on;
                switched = true;
            } else if (key == "width" || key == "height") {
                const auto n = numberOf(value);
                if (!n || *n < 1 || *n > 10000) return {Step::State::Cancelled, {}, "The size must be 1 to 10000 pixels each way."};
                (key == "width" ? f.width : f.height) = int(std::lround(*n));
                sized = true;
            } else if (key == "aspect") {
                aspect = parseAspect(value);
                if (aspect <= 0) return {Step::State::Cancelled, {}, "Unknown aspect: " + value + " (for example 16:9)."};
                sized = true;
            } else if (key == "perspectiveonly") {
                const auto b = yesNo(value);
                if (!b) return {Step::State::Cancelled, {}, "PerspectiveOnly takes Yes or No."};
                f.perspectiveOnly = *b;
                sized = true;
            } else {
                return {Step::State::Cancelled, {}, "Unknown option: " + word + "."};
            }
        }
        if (aspect > 0) f.height = std::clamp(int(std::lround(f.width / aspect)), 1, 10000);
        // No words: toggled. Only a size given: shown too (setting its size means wanting to see it).
        if (!switched) f.on = sized ? true : !f.on;
        DocSettings s = ctx.doc.settings();
        s.extras.safeFrame = f;
        ctx.doc.changeSettings(s);
        const std::string size = std::to_string(f.width) + " x " + std::to_string(f.height);
        if (!f.on) return {Step::State::Done, {}, "Safe frame off (" + size + ")."};
        return {Step::State::Done, {},
                "Safe frame on: " + size + (f.perspectiveOnly ? ", Perspective views only." : ", every view.") +
                    " ViewCaptureToFile takes what is inside it."};
    }

    Step input(CommandContext&, const Input&) override { return {Step::State::Cancelled, {}, {}}; }
};

// ---- RenderMeshProperties

class RenderMeshPropertiesCommand : public Command {
public:
    const char* name() const override { return "RenderMeshProperties"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        // Starts from the first selected object's own settings (or the file's).
        m_precision = ctx.doc.docExtras().mesh;
        m_useDocument = true;
        for (const ObjectId id : ctx.doc.selected())
            if (const Object* o = ctx.doc.find(id); o && o->meshPrecision) {
                m_precision = *o->meshPrecision;
                m_useDocument = false;
                break;
            }
        if (m_precision.style != MeshPrecision::Custom && m_precision.maxAngle <= 0) m_precision.maxAngle = 10;
        if (!args.empty()) {
            std::string why;
            if (!take(args, why)) return {Step::State::Cancelled, {}, why};
            if (!ctx.doc.selected().empty()) return apply(ctx);
        }
        return {Step::State::Continue, prompt(ctx), {}};
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter) {
            if (ctx.doc.selected().empty()) return {Step::State::Cancelled, {}, "Nothing selected."};
            return apply(ctx);
        }
        if (in.kind == Input::Kind::Text) {
            std::string why;
            if (!take(in.text, why)) return {Step::State::Continue, prompt(ctx), why};
            return {Step::State::Continue, prompt(ctx), {}};
        }
        return {Step::State::Continue, prompt(ctx), {}};
    }

private:
    // Words typed: "Mesh=Coarse", "Coarse", "MaxAngle=5" ... False with `why` when one is not understood.
    bool take(const std::string& text, std::string& why)
    {
        for (const std::string& word : wordsOf(text)) {
            const auto eq = word.find('=');
            const std::string key = lowerOf(eq == std::string::npos ? word : word.substr(0, eq));
            const std::string value = eq == std::string::npos ? std::string() : word.substr(eq + 1);
            const std::string style = lowerOf(eq == std::string::npos ? word : key == "mesh" ? value : std::string());
            if (!style.empty()) {
                if (style == "usedocument" || style == "document") m_useDocument = true;
                else if (style == "coarse") m_useDocument = false, m_precision.style = MeshPrecision::Coarse;
                else if (style == "smooth") m_useDocument = false, m_precision.style = MeshPrecision::Smooth;
                else if (style == "custom") m_useDocument = false, m_precision.style = MeshPrecision::Custom;
                else return why = "Unknown mesh setting: " + word + " (UseDocument, Coarse, Smooth or Custom).", false;
                continue;
            }
            const auto n = numberOf(value);
            double* field = key == "maxangle"      ? &m_precision.maxAngle
                            : key == "maxdistance" ? &m_precision.maxDeviation
                            : key == "maxedge"     ? &m_precision.maxEdge
                            : key == "minedge"     ? &m_precision.minEdge
                                                   : nullptr;
            if (!field) return why = "Unknown option: " + word + ".", false;
            if (!n || *n < 0 || (field == &m_precision.maxAngle && (*n < 0.5 || *n > 90)))
                return why = field == &m_precision.maxAngle ? "MaxAngle must be 0.5 to 90 degrees." : key + " must be 0 or more.", false;
            *field = *n;
            // A number given makes the setting Custom.
            m_useDocument = false;
            m_precision.style = MeshPrecision::Custom;
        }
        return true;
    }

    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        p.text = ctx.doc.selected().empty() ? "Select surfaces or polysurfaces for their own display mesh. Press Enter when done"
                                            : "Display mesh for the selected objects. Press Enter to apply";
        p.selectObjects = true;
        p.options.push_back({"Mesh", m_useDocument ? std::string("UseDocument") : std::string(meshPrecisionName(m_precision.style))});
        if (!m_useDocument && m_precision.style == MeshPrecision::Custom) {
            p.options.push_back({"MaxAngle", numberText(m_precision.maxAngle)});
            p.options.push_back({"MaxDistance", numberText(m_precision.maxDeviation)});
            p.options.push_back({"MaxEdge", numberText(m_precision.maxEdge)});
            p.options.push_back({"MinEdge", numberText(m_precision.minEdge)});
        }
        return p;
    }

    Step apply(CommandContext& ctx)
    {
        int surfaces = 0, others = 0;
        std::optional<DisplayPrecision> p;
        if (!m_useDocument) p = m_precision;
        for (const ObjectId id : ctx.doc.selected()) {
            const Object* o = ctx.doc.find(id);
            if (!o) continue;
            // Meshes and SubDs show their own faces; a setting on them would do nothing.
            if (!o->geometry || !ON_Brep::Cast(o->geometry.get())) {
                ++others;
                continue;
            }
            ctx.doc.setObjectMeshPrecision(id, p);
            ++surfaces;
        }
        std::string msg;
        if (surfaces == 0) return {Step::State::Cancelled, {}, "No surfaces or polysurfaces selected: meshes and SubDs are drawn with their own faces."};
        msg = std::to_string(surfaces) + (surfaces == 1 ? " object" : " objects") + ": display mesh " +
              (m_useDocument ? std::string("as the file's") : std::string(meshPrecisionName(m_precision.style))) + ".";
        if (others) msg += " " + std::to_string(others) + " not a surface (left as they are).";
        return {Step::State::Done, {}, msg};
    }

    DisplayPrecision m_precision;
    bool m_useDocument = true;
};

}  // namespace

}  // namespace dn

DN_COMMAND("ShowSafeFrame", dn::ShowSafeFrameCommand())
DN_COMMAND("RenderMeshProperties", dn::RenderMeshPropertiesCommand())
