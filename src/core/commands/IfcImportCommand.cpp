// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ImportIfc: an IFC file's building elements come in as meshes, scaled from the file's units to the model's.

#include <cctype>
#include <string>

#include "core/Command.h"
#include "core/IfcImport.h"

namespace dn {

namespace {

std::string unquoted(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    if (s.size() > 1 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    return s;
}

Step cont(Prompt p) { return {Step::State::Continue, std::move(p), {}}; }

class IfcImportCommand : public Command {
public:
    const char* name() const override { return "ImportIfc"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        const std::string path = unquoted(args);
        if (!path.empty()) return run(ctx, path);
        Prompt p;
        p.text = "IFC file to import (its whole path, ending .ifc)";
        return cont(p);
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        if (in.kind != Input::Kind::Text) {
            Prompt p;
            p.text = "IFC file to import (its whole path, ending .ifc)";
            return cont(p);
        }
        return run(ctx, unquoted(in.text));
    }

private:
    Step run(CommandContext& ctx, const std::string& path)
    {
        std::string lower = path;
        for (char& c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (lower.size() < 4 || lower.compare(lower.size() - 4, 4, ".ifc") != 0)
            return {Step::State::Cancelled, {}, "ImportIfc reads .ifc files: give the path with that ending."};
        std::vector<ObjectId> ids;
        std::string report;
        if (!importIfc(ctx.doc, path, ON_Xform::IdentityTransformation, ids, report))
            return {Step::State::Cancelled, {}, report};
        ctx.doc.setSelection(ids);
        return {Step::State::Done, {}, report};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("ImportIfc", dn::IfcImportCommand())
