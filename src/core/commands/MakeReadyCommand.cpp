// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66E (docs/commands/batch66_jewelry_language.md, 66S's MakeReady): MakeReady, the selected objects made ready to
// be made, at any scale. Scale=Auto|Jewelry|Product|Sculpture|Architecture gives the defaults (data/scales.json,
// "make_ready"); Process=Auto does the scale's own steps:
//   Jewelry       the patterns on a resin print bed with supports, and a wax casting tree (check jewelry_ready first);
//   Product       a print bed with supports;
//   Sculpture     a casting cut into parts that fit the foundry, each hollowed with a drain, with a pour cup, runner,
//                 gates and vents;
//   Architecture  a 1:200 model on a print bed with supports, and its flat faces nested on boards for laser cutting.
// Process=Cast|Print|MetalPrint|Cut does one way at any scale. Every way checks the walls first (the jewelry check for
// jewelry pieces), repairs the meshes it makes, and answers with a report (Report=<file> writes it, Export=<file.stl>
// writes the meshes made). The originals are left as they were; what it makes is put beside them, grouped. The work is
// core/MakeReadyRun.cpp's makeReady (the node make.ready runs the same).
#include <algorithm>
#include <fstream>

#include "core/Export.h"
#include "core/MakeReady.h"
#include "core/commands/ScaleToolCommands.h"

namespace dn::scaletools {
namespace {

namespace pr = dn::production;

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }
Step done(std::string msg) { return {Step::State::Done, {}, std::move(msg)}; }
Step cancelled(std::string msg = {}) { return {Step::State::Cancelled, {}, std::move(msg)}; }

bool takes(const Object& o)
{
    const ON_Geometry* g = o.geometry.get();
    if (ON_Brep::Cast(g) || ON_Extrusion::Cast(g) || ON_Mesh::Cast(g) || ON_SubD::Cast(g)) return true;
    const auto* c = ON_Curve::Cast(g);
    return c && c->IsClosed() && c->IsPlanar();
}
std::string& readyScale()
{
    static std::string s = "Auto";
    return s;
}
std::string& readyProcess()
{
    static std::string s = "Auto";
    return s;
}

class MakeReadyCommand : public ScaleToolCommand {
public:
    MakeReadyCommand()
    {
        addNum("Copies", "Copies of each piece", 1, false, true);
        addNum("ModelScale", "Model scale (200: a 1:200 model; Auto: the scale's)", 1);
        addNum("Wall", "The thinnest wall, mm of the thing made (Auto: the scale's and process's)", 0, true);
    }
    const char* name() const override { return "MakeReady"; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        m_hollow = "Auto", m_supports = "Yes", m_report.clear(), m_export.clear();
        options(args);
        m_ids = selectedWhere(ctx.doc, takes);
        if (!m_ids.empty()) {
            ctx.doc.clearSelection();
            if (!ctx.optionsWaiting) return make(ctx);
            // Options typed with the name: given first, then Enter runs it (batch 27B).
            Prompt p = prompt();
            p.enterAfterOptions = true;
            return cont(p, m_why);
        }
        return cont(prompt(), m_why);
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        Step st;
        if (common(in, st, [this] { return prompt(); })) return st;
        if (in.kind != Input::Kind::Enter) return cont(prompt());
        if (m_ids.empty()) m_ids = selectedWhere(ctx.doc, takes);
        if (m_ids.empty()) return cancelled("Nothing selected to make ready (solids and meshes, or closed flat curves to cut).");
        ctx.doc.clearSelection();
        return make(ctx);
    }

private:
    std::vector<ObjectId> m_ids;
    std::string m_hollow = "Auto", m_supports = "Yes", m_report, m_export;

    std::string& scaleSetting() const override { return readyScale(); }
    std::vector<std::string> ownOptionNames() const override { return {"Process", "Hollow", "Supports", "Report", "Export"}; }
    bool ownOption(const std::string& name, const std::string& value) override
    {
        auto word = [&](const std::vector<std::string>& vals, std::string& into) {
            if (value.empty()) {
                if (vals.size() == 2 && vals[0] == "Yes") return into = into == "Yes" ? "No" : "Yes", true;
                return m_asking = name, true;
            }
            const std::string t = lowerWord(value);
            int n = 0;
            std::string hit;
            for (const auto& v : vals) {
                if (lowerWord(v) == t) return into = v, true;
                if (lowerWord(v).rfind(t, 0) == 0) hit = v, ++n;
            }
            if (n == 1) return into = hit, true;
            std::string all;
            for (size_t i = 0; i < vals.size(); ++i) all += (i ? ", " : "") + vals[i];
            return m_why = name + ": " + all + ".", true;
        };
        if (name == "Process") return word({"Auto", "Cast", "Print", "MetalPrint", "Cut"}, readyProcess());
        if (name == "Hollow") return word({"Auto", "Yes", "No"}, m_hollow);
        if (name == "Supports") return word({"Yes", "No"}, m_supports);
        if (name == "Report") return value.empty() ? (m_asking = name, true) : (m_report = value, true);
        if (name == "Export") return value.empty() ? (m_asking = name, true) : (m_export = value, true);
        return false;
    }
    std::vector<OptionState> ownOptions() const override
    {
        return {{"Process", readyProcess(), {"Auto", "Cast", "Print", "MetalPrint", "Cut"}},
                {"Hollow", m_hollow, {"Auto", "Yes", "No"}},
                {"Supports", m_supports, {"Yes", "No"}},
                {"Report", m_report.empty() ? std::string("none") : m_report},
                {"Export", m_export.empty() ? std::string("none") : m_export}};
    }
    Prompt prompt() const
    {
        Prompt p;
        if (!m_asking.empty()) {
            if (m_asking == "Process") return p.text = "Process (Auto, Cast, Print, MetalPrint, Cut)", p;
            if (m_asking == "Hollow") return p.text = "Hollow (Auto, Yes, No)", p;
            if (m_asking == "Report") return p.text = "Report file (.md or .txt)", p;
            if (m_asking == "Export") return p.text = "Export file (.stl or .obj)", p;
            return p.text = askingText(), p;
        }
        if (m_ids.empty()) {
            p.selectObjects = true;
            p.text = "Select what to make ready (solids and meshes; closed flat curves to cut). Press Enter when done";
        } else {
            p.text = "Press Enter to make the " + std::to_string(m_ids.size()) + (m_ids.size() == 1 ? " object" : " objects") + " ready";
        }
        p.options = promptOptions();
        return p;
    }

    Step make(CommandContext& ctx)
    {
        Document& doc = ctx.doc;
        std::vector<pr::ReadyInput> in;
        for (ObjectId id : m_ids)
            if (const Object* o = doc.find(id); o && o->geometry) in.push_back({o->geometry, o->name, o->userStrings, id});
        pr::ReadyRequest rq;
        rq.scale = readyScale(), rq.process = readyProcess(), rq.hollow = m_hollow, rq.supports = m_supports == "Yes";
        rq.copies = std::max(1, int(num("Copies", 1))), rq.modelScale = num("ModelScale", 0), rq.wall = num("Wall", 0);
        rq.units = doc.units(), rq.tol = std::max(doc.absoluteTolerance(), 1e-9);
        const pr::ReadyResult r = pr::makeReady(in, rq);
        if (!r.why.empty() && r.made.empty()) return cancelled(r.why);
        std::vector<ObjectId> made, meshes;
        for (const auto& m : r.made) {
            if (!m.geometry) continue;
            const ObjectId id = doc.add(*m.geometry);
            if (!id) continue;
            doc.setObjectName(id, "MakeReady / " + m.name);
            doc.setObjectColor(id, m.color);
            made.push_back(id);
            if (m.mesh) meshes.push_back(id);
        }
        if (made.size() > 1) {
            GroupRef g;
            g.id = doc.newGroupId();
            g.name = doc.newGroupName();
            for (ObjectId id : made) {
                auto groups = doc.find(id) ? doc.find(id)->groups : std::vector<GroupRef>{};
                groups.push_back(g);
                doc.setGroups(id, groups);
            }
        }
        doc.setSelection(made);
        std::string text = r.text();
        if (!m_export.empty()) {
            std::string why;
            if (meshes.empty()) text += "\nExport: no meshes made.";
            else if (exportFile(doc, meshes, m_export, 1, why)) text += "\nExport: " + why;
            else text += "\nExport failed: " + why;
        }
        if (!m_report.empty()) {
            std::ofstream f(m_report);
            if (f) {
                f << "# MakeReady\n\n";
                for (const auto& l : r.report) f << (l.rfind("  ", 0) == 0 ? "    - " + l.substr(2) : "- " + l) << "\n";
                text += "\nReport written to " + m_report + ".";
            } else {
                text += "\nThe report could not be written to " + m_report + ".";
            }
        }
        return done(text);
    }
};

}  // namespace
}  // namespace dn::scaletools

DN_COMMAND("MakeReady", dn::scaletools::MakeReadyCommand())
