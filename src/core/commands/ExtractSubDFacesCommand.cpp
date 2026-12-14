// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card CMDFIX2 (10): ExtractSubDFaces. The picked SubD faces become a SubD object of their own
// (one per SubD they came from, or one per connected group with Separate=Yes), on the original's layer with its name,
// colour, linetype and user text. Delete=Yes (the default, as ExtractSrf) takes them out of the original (an original
// left with no faces is removed); Delete=No leaves it whole. Faces picked before it starts (face mode, select_parts,
// SelSubDRegion) are taken at once; otherwise it asks for them (Enter when done).
//   ExtractSubDFaces [Delete=Yes|No] [Separate=No|Yes]
#include <algorithm>
#include <cctype>
#include <set>
#include <sstream>

#include "core/Command.h"
#include "core/Document.h"
#include "core/SubDEdit.h"
#include "core/SubDNet.h"
#include "core/SubDPicking.h"
#include "core/SubDSymmetry.h"
#include "core/Tr.h"

namespace dn {

namespace {

std::string lowerOf(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::optional<bool> yesNoOf(const std::string& v)
{
    const std::string l = lowerOf(v);
    if (l == "yes" || l == "y" || l == "true" || l == "1") return true;
    if (l == "no" || l == "n" || l == "false" || l == "0") return false;
    return std::nullopt;
}

class ExtractSubDFacesCommand : public Command {
public:
    const char* name() const override { return "ExtractSubDFaces"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        std::stringstream ss(args);
        for (std::string w; ss >> w;)
            if (!option(w)) return {Step::State::Cancelled, {}, tr("ExtractSubDFaces: unknown word \"%1\" (Delete=Yes|No, Separate=No|Yes).", w)};
        // Options typed with the name reach the first prompt (CommandRunner holds them): wait for them before running.
        if (!partsByObject(ctx.doc, SubDPickFaces).empty() && !ctx.optionsWaiting) return run(ctx);
        m_ready = !partsByObject(ctx.doc, SubDPickFaces).empty();
        return cont();
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (in.kind == Input::Kind::Text) {
            const std::string t = lowerOf(in.text);
            if (t == "delete") {
                m_delete = !m_delete;
                return cont();
            }
            if (t == "separate") {
                m_separate = !m_separate;
                return cont();
            }
            if (!option(in.text)) return cont(tr("Unknown input: \"%1\"", in.text));
            return cont();
        }
        if (in.kind == Input::Kind::Enter) {
            if (partsByObject(ctx.doc, SubDPickFaces).empty()) return {Step::State::Cancelled, {}, tr("No SubD faces picked.")};
            return run(ctx);
        }
        return cont();
    }

private:
    bool m_delete = true;
    bool m_separate = false;
    bool m_ready = false;  // faces were picked before it started: Enter runs

    bool option(const std::string& w)
    {
        const auto eq = w.find('=');
        if (eq == std::string::npos) return false;
        const std::string k = lowerOf(w.substr(0, eq));
        const auto v = yesNoOf(w.substr(eq + 1));
        if (!v) return false;
        if (k == "delete") m_delete = *v;
        else if (k == "separate") m_separate = *v;
        else return false;
        return true;
    }

    Prompt prompt() const
    {
        Prompt p;
        p.text = m_ready ? tr("Press Enter to extract the picked SubD faces") : tr("Pick SubD faces to extract. Press Enter when done");
        p.selectObjects = true;
        p.subdParts = SubDPickFaces;
        p.enterAfterOptions = m_ready;
        p.options = {{"Delete", m_delete ? "Yes" : "No"}, {"Separate", m_separate ? "Yes" : "No"}};
        return p;
    }
    Step cont(std::string msg = {}) const { return {Step::State::Continue, prompt(), std::move(msg)}; }

    Step run(CommandContext& ctx)
    {
        int faces = 0, emptied = 0;
        std::vector<ObjectId> made;
        std::string why;
        for (const auto& [id, parts] : partsByObject(ctx.doc, SubDPickFaces)) {
            const Object* o = ctx.doc.find(id);
            const ON_SubD* s = o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
            if (!s) continue;
            // What the original carries over to its pieces (read before it changes).
            const int layer = o->layer, linetype = o->linetype;
            const std::string nm = o->name;
            const ON_Color color = o->color;
            const auto strings = o->userStrings;
            const ON_SubD like(*s);
            const SubDNet net = subdNet(*s);
            // The faces that leave, with their symmetric copies when the SubD has a symmetry (as Delete takes them).
            const NetParts np = withSymmetricCopies(*s, net, netParts(*s, parts));
            std::set<int> picked(np.faces.begin(), np.faces.end());
            if (picked.empty()) continue;
            std::vector<std::vector<int>> groups;
            if (m_separate) groups = faceRegions(net, {picked.begin(), picked.end()});
            else groups.push_back({picked.begin(), picked.end()});
            for (const auto& g : groups) {
                const std::set<int> keep(g.begin(), g.end());
                std::vector<int> others;
                for (int f = 0; f < int(net.faces.size()); ++f)
                    if (!keep.count(f)) others.push_back(f);
                SubDNet piece = net;
                deleteFaces(piece, others);
                if (piece.faces.empty()) continue;
                std::string w;
                auto sub = subdOfNet(piece, &like, &w);
                if (!sub) {
                    why = w;
                    continue;
                }
                setSubDSymmetry(*sub, ON_Symmetry::Unset);  // a part of a symmetric whole is no longer symmetric about the same plane
                if (const ObjectId c = ctx.doc.add(*sub, layer)) {
                    ctx.doc.copyAttributes(c, linetype, nm, color);
                    if (!strings.empty()) ctx.doc.setObjectUserStrings(c, strings);
                    made.push_back(c);
                    faces += int(g.size());
                }
            }
            if (m_delete) {
                SubDNet rest = net;
                deleteFaces(rest, {picked.begin(), picked.end()});
                if (rest.faces.empty()) {
                    ctx.doc.remove(id);
                    ++emptied;
                } else {
                    std::string w;
                    if (!replaceWithNet(ctx.doc, id, rest, w) && why.empty()) why = w;
                }
            }
        }
        ctx.doc.clearPointSelection();
        if (made.empty()) {
            return {Step::State::Cancelled, {},
                    why.empty() ? tr("No SubD faces picked: pick faces in face mode (or SelSubDRegion Kind=Faces), then ExtractSubDFaces.")
                                : tr("ExtractSubDFaces: the faces could not be made into a SubD: %1", why)};
        }
        ctx.doc.setSelection(made);  // what was extracted is what is worked on next
        std::string msg = made.size() == 1 ? tr("%1 SubD faces extracted into 1 SubD.", faces)
                                           : tr("%1 SubD faces extracted into %2 SubDs.", faces, made.size());
        if (m_delete) msg += " " + (emptied ? tr("The originals left with no faces were removed.") : tr("They were taken out of the original."));
        else msg += " " + tr("The original is unchanged (Delete=No).");
        if (!why.empty()) msg += " " + why;
        return {Step::State::Done, {}, msg};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("ExtractSubDFaces", dn::ExtractSubDFacesCommand())
