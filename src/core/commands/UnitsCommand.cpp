// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Units (card 42D, docs/commands/units_status.md): the model's units from the command line and MCP, as the status bar's
// units button does: `Units Meters` scales the model so its real size stays (Scale=Yes, the default), `Units Scale=No
// Meters` keeps the numbers (100 mm becomes 100 m). One undo step. With no unit typed it says the units now.
// Card 77N: Tolerance= sets the model's absolute tolerance, in the (new) units, alone or with a unit: a metre model
// turned into millimetres keeps its real tolerance (1 mm), too coarse for jewelry.

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <utility>

#include "core/Command.h"
#include "core/Document.h"
#include "core/Tr.h"
#include "core/Units.h"

namespace dn {

namespace {

std::string lower(const std::string& s)
{
    std::string out;
    for (char c : s) out += char(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// A typed unit: its name, a unique beginning of it, or its short form (mm, cm, m, in, ft).
std::optional<ON::LengthUnitSystem> unitFor(const std::string& typed)
{
    std::string t = lower(typed);
    if (t.empty()) return std::nullopt;
    // Card 46A: British spellings (metres, millimetres) and the singular.
    for (size_t at; (at = t.find("metre")) != std::string::npos;) t.replace(at, 5, "meter");
    if (t == "meter" || t == "millimeter" || t == "centimeter" || t == "inch" || t == "foot") t = t == "inch" ? "inches" : t == "foot" ? "feet" : t + "s";
    for (ON::LengthUnitSystem u : offeredUnits())
        if (t == lower(unitsShort(u)) || t == lower(unitsName(u))) return u;
    std::optional<ON::LengthUnitSystem> found;
    for (ON::LengthUnitSystem u : offeredUnits())
        if (lower(unitsName(u)).rfind(t, 0) == 0) {
            if (found) return std::nullopt;  // not unique
            found = u;
        }
    return found;
}

class UnitsCommand : public Command {
public:
    const char* name() const override { return "Units"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        // Options typed on the line ("Units cm Scale=No") are given after start: the unit waits for them.
        if (!args.empty() && ctx.optionsWaiting) {
            m_pending = args;
            return {Step::State::Continue, prompt(ctx), {}};
        }
        if (!args.empty()) return words(ctx, args);
        return {Step::State::Continue, prompt(ctx), {}};
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Enter && !m_pending.empty()) {
            const std::string unit = std::exchange(m_pending, {});
            return words(ctx, unit);
        }
        if (in.kind == Input::Kind::Enter && m_tol) return setTolerance(ctx);
        if (in.kind == Input::Kind::Enter)
            return {Step::State::Done, {}, tr("The model's units stay %1, its tolerance %2.", unitsName(ctx.doc.units()), tolText(ctx.doc))};
        if (in.kind == Input::Kind::Text) {
            Step st = words(ctx, in.text);
            if (st.state == Step::State::Continue && !m_pending.empty() && !ctx.optionsWaiting && !m_refused) {
                const std::string unit = m_pending;
                m_pending.clear();
                return words(ctx, unit);
            }
            return st;
        }
        return {Step::State::Continue, prompt(ctx), {}};
    }

private:
    bool m_scale = true;
    std::string m_pending;  // the unit typed on the line, while its options are given
    std::optional<double> m_tol;  // card 77N: Tolerance=, in the units the model gets
    bool m_refused = false;       // the last word was not taken: nothing is changed by the words waiting

    static std::string tolText(const Document& doc) { return unitsNumber(doc.absoluteTolerance()) + " " + unitsShort(doc.units()); }

    // Card 77N: the tolerance alone (the units stay); one undo step with the command's.
    Step setTolerance(CommandContext& ctx)
    {
        const double was = ctx.doc.absoluteTolerance();
        if (std::abs(was - *m_tol) <= 1e-9 * was) return {Step::State::Done, {}, tr("The model's tolerance is %1 already.", tolText(ctx.doc))};
        const std::string from = tolText(ctx.doc);
        ctx.doc.changeUnits(ctx.doc.units(), *m_tol);
        return {Step::State::Done, {}, tr("The model's tolerance %1 to %2 (the units stay %3).", from, tolText(ctx.doc), unitsName(ctx.doc.units()))};
    }

    Prompt prompt(const CommandContext& ctx) const
    {
        Prompt p;
        p.text = tr("Model units (now %1)", unitsName(ctx.doc.units()));
        for (ON::LengthUnitSystem u : offeredUnits()) p.options.push_back({unitsName(u), ""});
        p.options.push_back({"Scale", m_scale ? "Yes" : "No"});
        p.options.push_back({"Tolerance", unitsNumber(m_tol.value_or(ctx.doc.absoluteTolerance())), {}, OptionState::Kind::Number});
        return p;
    }

    // One or more words: Scale options and a unit (the unit last does the change).
    Step words(CommandContext& ctx, const std::string& text)
    {
        std::string rest = text;
        std::optional<ON::LengthUnitSystem> unit;
        m_refused = false;
        while (!rest.empty()) {
            const size_t sp = rest.find(' ');
            const std::string w = rest.substr(0, sp);
            rest = sp == std::string::npos ? std::string() : rest.substr(sp + 1);
            if (w.empty()) continue;
            const std::string lw = lower(w);
            if (lw.rfind("scale", 0) == 0) {
                const size_t eq = lw.find('=');
                if (eq == std::string::npos) m_scale = !m_scale;
                else {
                    const std::string v = lw.substr(eq + 1);
                    m_scale = !(v == "no" || v == "n" || v == "false" || v == "0");
                }
                continue;
            }
            // Card 77N.
            if (lw.rfind("tol", 0) == 0 && std::string("tolerance").rfind(lw.substr(0, lw.find('=')), 0) == 0) {
                const size_t eq = lw.find('=');
                char* end = nullptr;
                const std::string v = eq == std::string::npos ? std::string() : lw.substr(eq + 1);
                const double t = std::strtod(v.c_str(), &end);
                if (v.empty() || !end || *end || !(t >= 1e-8 && t <= 100)) {
                    m_refused = true;
                    // More words on the line (Units Tolerance=abc Meters): not half of it done.
                    return {ctx.lineWordsLeft > 0 ? Step::State::Cancelled : Step::State::Continue, prompt(ctx),
                            tr("Tolerance is a length in the model's units, 0.00000001 to 100 (0.001 is usual in a millimetre model): not \"%1\".", v)};
                }
                m_tol = t;
                continue;
            }
            // Card 46A: "Units=Meters", "ModelUnits=Meters", "Unit=m" as well as the unit alone.
            std::string unitWord = w;
            if (const size_t eq = lw.find('='); eq != std::string::npos) {
                const std::string key = lw.substr(0, eq);
                if (key == "units" || key == "unit" || key == "modelunits" || key == "model") unitWord = w.substr(eq + 1);
            }
            const auto u = unitFor(unitWord);
            if (!u) m_refused = true;
            if (!u)
                return {Step::State::Continue, prompt(ctx),
                        tr("Unknown units: %1. Write it as: Units Meters (or Units m, Units=Meters): the model scaled so real sizes stay; "
                           "Units Scale=No Meters: the numbers kept (100 mm becomes 100 m); Units Tolerance=0.001: the model's tolerance alone. "
                           "Units are Millimeters (mm), Centimeters (cm), Meters (m), Inches (in) or Feet (ft).",
                           w)};
            unit = u;  // the change waits for the options after it on the line
        }
        // Options after the unit on the line (Units Meters Tolerance=0.002) come as words of their own: it waits for them.
        if (unit && ctx.lineWordsLeft > 0) {
            m_pending = unitsName(*unit);
            return {Step::State::Continue, prompt(ctx), {}};
        }
        if (unit) return change(ctx, *unit);
        // The tolerance alone: at once, unless a unit or more words are still to come on the line.
        if (m_tol && m_pending.empty() && !ctx.optionsWaiting && ctx.lineWordsLeft <= 0) return setTolerance(ctx);
        return {Step::State::Continue, prompt(ctx), {}};
    }

    Step change(CommandContext& ctx, ON::LengthUnitSystem to)
    {
        const ON::LengthUnitSystem from = ctx.doc.units();
        if (from == to) {
            if (m_tol) return setTolerance(ctx);
            return {Step::State::Done, {}, tr("The model is in %1 already.", unitsName(to)) + " " + toleranceWords(ctx)};
        }
        const double f = ON::UnitScale(from, to);
        if (m_scale) {
            ctx.doc.changeUnits(to, m_tol.value_or(ctx.doc.absoluteTolerance() * f));
            const int n = scaleAllObjects(ctx.doc, f);
            return {Step::State::Done, {}, tr("Units %1 to %2: %3 objects scaled, real sizes kept.", unitsName(from), unitsName(to), std::to_string(n)) +
                                               " " + toleranceWords(ctx)};
        }
        ctx.doc.changeUnits(to, m_tol.value_or(ctx.doc.absoluteTolerance()));
        return {Step::State::Done, {}, tr("Units %1 to %2, numbers kept (Scale=No): objects are now read in %2.", unitsName(from), unitsName(to)) + " " +
                                           toleranceWords(ctx)};
    }

    // Card 77N: the tolerance the model has now; with Scale=Yes it keeps its real size, so a metre model's is 1 mm.
    std::string toleranceWords(const CommandContext& ctx) const
    {
        if (m_tol) return tr("The tolerance is %1.", tolText(ctx.doc));
        return tr("The tolerance is %1; Units Tolerance=<length> changes it (fine work such as jewelry wants 0.001 mm).", tolText(ctx.doc));
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("Units", dn::UnitsCommand())
