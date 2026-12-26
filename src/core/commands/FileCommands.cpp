// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Import, Insert and -ExportAll (docs/commands/file_extras.md). The window asks for the file in a dialog and starts
// Import / Insert with its path; the "-" forms ask for the path on the command line (as -Export does).

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/Blocks.h"
#include "core/FullPath.h"
#include "core/Command.h"
#include "core/Export.h"
#include "core/File3dm.h"
#include "core/Import.h"
#include "core/Picking.h"
#include "core/PointInput.h"
#include "core/ReferenceOrient.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string unquoted(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    if (s.size() > 1 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    return s;
}

std::string number(double v)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

Step cont(Prompt p, std::string msg = {}) { return {Step::State::Continue, std::move(p), std::move(msg)}; }

class ImportCommand : public Command {
public:
    explicit ImportCommand(bool typed) : m_typed(typed) {}
    const char* name() const override { return m_typed ? "-Import" : "Import"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        const std::string rest = takeAsReference(args);
        if (!unquoted(rest).empty() && ctx.optionsWaiting) {  // card 39N: "Import <path> AsReference=Yes": the option first
            m_path = unquoted(rest);
            Prompt p = prompt();
            p.enterAfterOptions = true;
            return cont(p);
        }
        if (!unquoted(rest).empty()) return run(ctx, unquoted(rest));
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Enter && !m_path.empty()) return run(ctx, m_path);
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        if (in.kind != Input::Kind::Text) return cont(prompt());
        const std::string rest = takeAsReference(in.text);
        if (unquoted(rest).empty()) return cont(prompt());
        return run(ctx, unquoted(rest));
    }

private:
    bool m_typed;
    std::string m_path;          // card 39N: given with options typed with the name, run on Enter
    bool m_asReference = false;  // card 39N: AsReference=Yes marks what comes in as only a reference
    // Card 39Y: Orient=Yes puts a generated mesh right as it comes in (up +z, mirror plane onto x = 0, on the ground,
    // centred), sized by one of Level= (its biggest upward-facing area's height: a seat), Height=, Length=, Width=,
    // Longest=; Up= says which way is up when the file does not (an .obj: +y by default).
    std::map<std::string, std::string> m_orient;
    // Card I3D (docs/commands/image_to_3d_launcher.md): Layer=<name> (Layer="Image to 3D" for a name with spaces) puts
    // what comes in on that top-level layer, made when there is none, in the same undo step.
    std::string m_layer;
    // AsReference=Yes / No (or as_reference=true) before or after the path, card 39Y's options and Layer=; the rest is
    // returned.
    std::string takeAsReference(const std::string& text)
    {
        std::string rest = text;
        static const char* names[] = {"asreference=", "as_reference=", "orient=", "level=", "height=", "length=", "width=", "longest=", "up=", "mirror=", "layer="};
        for (;;) {
            const std::string l = lower(rest);
            size_t at = std::string::npos, len = 0;
            for (const char* n : names) {
                size_t from = 0;
                while ((from = l.find(n, from)) != std::string::npos) {
                    if (from == 0 || std::isspace(static_cast<unsigned char>(l[from - 1]))) break;
                    ++from;
                }
                if (from != std::string::npos && (at == std::string::npos || from < at)) at = from, len = std::strlen(n);
            }
            if (at == std::string::npos) return rest;
            size_t end = at + len;
            if (end < l.size() && l[end] == '"') {  // a quoted value: up to its closing quote
                end = l.find('"', end + 1);
                end = end == std::string::npos ? l.size() : end + 1;
            } else
                while (end < l.size() && !std::isspace(static_cast<unsigned char>(l[end]))) ++end;
            const std::string name = l.substr(at, len - 1), v = l.substr(at + len, end - at - len);
            if (name == "asreference" || name == "as_reference") m_asReference = v == "yes" || v == "true" || v == "on" || v == "y";
            else if (name == "layer") m_layer = unquoted(rest.substr(at + len, end - at - len));  // its case kept
            else m_orient[name] = v;
            rest = rest.substr(0, at) + rest.substr(end);
        }
    }
    Prompt prompt() const
    {
        Prompt p;
        p.text = "File to import (.3dm, .step / .stp, .igs / .iges, .skp, .dxf, .dwg, .stl, .obj, .glb / .gltf or a DONG BALLOON LAB .json)";
        p.options.push_back({"AsReference", m_asReference ? "Yes" : "No"});
        const auto o = m_orient.find("orient");
        p.options.push_back({"Orient", o != m_orient.end() ? o->second : "No"});
        return p;
    }
    // Card 39Y: the objects put right (Orient=Yes or a size given); the answer's sentence, or an error.
    bool orient(CommandContext& ctx, const std::string& path, const std::vector<ObjectId>& ids, std::string& text)
    {
        auto get = [&](const char* k) {
            const auto it = m_orient.find(k);
            return it == m_orient.end() ? std::string() : it->second;
        };
        const std::string on = get("orient");
        const bool sized = !get("level").empty() || !get("height").empty() || !get("length").empty() || !get("width").empty() || !get("longest").empty();
        if (!(on == "yes" || on == "true" || on == "y" || on == "on") && !sized) return true;
        OrientRequest o;
        std::string ext = lower(path.substr(path.find_last_of('.') == std::string::npos ? path.size() : path.find_last_of('.')));
        while (!ext.empty() && (ext.back() == '"' || std::isspace(static_cast<unsigned char>(ext.back())))) ext.pop_back();
        std::string up = get("up");
        std::string upNote;
        if (up.empty() || up == "auto") {
            up = ext == ".obj" ? "+y" : "+z";
            upNote = ext == ".obj" ? " (an .obj says nothing about up: taken as +y up, the usual for generated meshes; Up= if it lies wrong)"
                     : ext == ".glb" || ext == ".gltf" ? " (glTF's +Y up was turned +Z up as it came in)"
                                                       : "";
        }
        o.align.up = up;
        o.mirror = get("mirror").empty() ? "align" : get("mirror");
        int sizes = 0;
        for (const char* k : {"height", "length", "width", "longest"})
            if (!get(k).empty()) {
                ++sizes;
                o.align.sizeAlong = k;
                o.align.size = std::atof(get(k).c_str());
            }
        if (!get("level").empty()) ++sizes, o.level = std::atof(get("level").c_str());
        if (sizes > 1) return text = "Import: give one of Level=, Height=, Length=, Width= or Longest=.", false;
        const OrientResult r = orientReference(ctx.doc, ids, o, ctx.cplane.origin.z);
        if (!r.ok) return text = "Import: put right: " + r.error, false;
        text = " Put right (Orient): " + r.text + upNote;
        return true;
    }
    Step run(CommandContext& ctx, const std::string& path)
    {
        // Card USD-IN: the window is told of the import once, when it is all in, not once for each object added, named,
        // put on its layer and selected (20,000 block instances took more than 90 s in the window, 0.2 s here).
        struct Hold {
            Document& doc;
            explicit Hold(Document& d) : doc(d) { doc.holdNotify(true); }
            ~Hold() { doc.holdNotify(false); }
        } hold(ctx.doc);
        std::vector<ObjectId> ids;
        std::string report;
        if (!importFile(ctx.doc, path, ON_Xform::IdentityTransformation, ids, report)) return {Step::State::Cancelled, {}, report};
        std::string put;
        if (!orient(ctx, path, ids, put)) return {Step::State::Cancelled, {}, put};
        report += put;
        if (!m_layer.empty()) {  // card I3D
            int layer = -1;
            for (size_t k = 0; k < ctx.doc.layers().size() && layer < 0; ++k)
                if (ctx.doc.layers()[k].parent < 0 && ctx.doc.layers()[k].name == m_layer) layer = int(k);
            if (layer < 0) {
                Layer l = ctx.doc.newLayer();
                l.name = m_layer;
                layer = ctx.doc.addLayer(l);
            }
            for (ObjectId id : ids) ctx.doc.setObjectLayer(id, layer);
            report += " On layer \"" + m_layer + "\".";
        }
        if (m_asReference) {  // card 39N
            for (ObjectId id : ids) ctx.doc.setReference(id, true);
            report += " Marked as a reference (see-through and locked; left out of check, relations, ExportAll and scoring): "
                      "SetReference Reference=No turns it off.";
            return {Step::State::Done, {}, report};
        }
        std::vector<ObjectId> pick;
        for (ObjectId id : ids)
            if (const Object* o = ctx.doc.find(id); o && ctx.doc.isSelectable(*o)) pick.push_back(id);
        ctx.doc.setSelection(pick);
        return {Step::State::Done, {}, report};
    }
};

class InsertCommand : public Command {
public:
    explicit InsertCommand(bool typed) : m_typed(typed) {}
    const char* name() const override { return m_typed ? "-Insert" : "Insert"; }

    Step start(CommandContext& ctx, const std::string& args) override
    {
        // As=Block (docs/commands/blocks.md): the file comes in as one block instance.
        std::string rest = args;
        for (const char* opt : {"as=block", "as=objects"})
            if (lower(rest).rfind(opt, 0) == 0) {
                m_asBlock = opt[3] == 'b';
                rest = rest.substr(std::strlen(opt));
            }
        if (!unquoted(rest).empty()) return load(ctx, unquoted(rest));
        return cont(filePrompt());
    }

    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape) return {Step::State::Cancelled, {}, {}};
        if (!m_src && !m_block) {
            if (in.kind != Input::Kind::Text) return in.kind == Input::Kind::Enter ? Step{Step::State::Cancelled, {}, {}} : cont(filePrompt());
            return load(ctx, unquoted(in.text));
        }
        if (m_asking != Asking::Point) {  // a number for Scale or Rotation; Enter keeps it
            if (in.kind == Input::Kind::Text) {
                const auto v = parseNumber(in.text);
                if (!v || (m_asking == Asking::Scale && !(*v > 0)))
                    return cont(pointPrompt(), m_asking == Asking::Scale ? "The scale must be a number above 0." : "Type an angle in degrees.");
                (m_asking == Asking::Scale ? m_scale : m_degrees) = *v;
            }
            m_asking = Asking::Point;
            return cont(pointPrompt());
        }
        if (in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        std::optional<ON_3dPoint> at;
        if (in.kind == Input::Kind::Point) at = in.point;
        else if (in.kind == Input::Kind::Text) {
            const std::string t = lower(in.text);
            if (t == "scale") return m_asking = Asking::Scale, cont(pointPrompt());
            if (t == "rotation") return m_asking = Asking::Rotation, cont(pointPrompt());
            if (!m_block && (t == "as" || t == "as=block" || t == "as=objects")) {
                m_asBlock = t == "as" ? !m_asBlock : t == "as=block";
                return cont(pointPrompt());
            }
            for (const char* opt : {"scale=", "rotation="})
                if (t.rfind(opt, 0) == 0) {
                    const auto v = parseNumber(t.substr(std::strlen(opt)));
                    const bool scale = opt[0] == 's';
                    if (!v || (scale && !(*v > 0))) return cont(pointPrompt(), "Give a number.");
                    (scale ? m_scale : m_degrees) = *v;
                    return cont(pointPrompt());
                }
            at = parsePoint(in.text, ctx.cplane, ctx.lastPoint);
            if (!at) return cont(pointPrompt(), "Type a point (x,y,z), or Scale or Rotation.");
            ctx.lastPoint = *at;
        }
        if (!at) return cont(pointPrompt());
        if (m_block || m_asBlock) {
            ON_UUID block = m_block ? *m_block : ON_nil_uuid;
            if (!m_block) {
                std::string stem = m_path;
                stem = stem.substr(fileNameStart(stem));
                if (const size_t dot = stem.find_last_of('.'); dot != std::string::npos) stem = stem.substr(0, dot);
                block = blockFromDocument(ctx.doc, *m_src, stem, unitScale(m_src->units(), ctx.doc.units()));
                if (ON_UuidIsNil(block)) return {Step::State::Cancelled, {}, "The file has nothing to make a block of."};
            }
            const ObjectId id = addInstance(ctx.doc, block, insertTransform(*at, m_scale, m_degrees, ctx.cplane));
            if (!id) return {Step::State::Cancelled, {}, "Could not place the block."};
            ctx.doc.setSelection({id});
            const BlockDefinition* b = ctx.doc.block(block);
            return {Step::State::Done, {}, "Block \"" + (b ? b->name : std::string()) + "\" inserted."};
        }
        std::vector<ObjectId> ids;
        std::string report;
        if (!importFile(ctx.doc, m_path, insertTransform(*at, m_scale, m_degrees, ctx.cplane), ids, report, true))
            return {Step::State::Cancelled, {}, report};
        std::vector<ObjectId> pick;
        for (ObjectId id : ids)
            if (const Object* o = ctx.doc.find(id); o && ctx.doc.isSelectable(*o)) pick.push_back(id);
        ctx.doc.setSelection(pick);
        return {Step::State::Done, {}, report};
    }

    Preview preview(const CommandContext& ctx, const ON_3dPoint& cursor) const override
    {
        Preview pv;
        if (m_block && m_asking == Asking::Point && cursor.IsValid()) {
            Object probe;
            auto ref = std::make_shared<ON_InstanceRef>();
            ref->m_instance_definition_uuid = *m_block;
            ref->m_xform = insertTransform(cursor, m_scale, m_degrees, ctx.cplane);
            probe.geometry = ref;
            size_t n = 0;
            for (const BlockPiece& piece : blockPieces(ctx.doc, probe)) {
                if (++n > 400) break;
                for (auto& w : wireframe(*piece.geometry)) {
                    for (auto& p : w) p.Transform(piece.xf);
                    pv.shapes.push_back(std::move(w));
                }
            }
            pv.highlight = true;
            return pv;
        }
        if (!m_src || m_asking != Asking::Point || !cursor.IsValid()) return pv;
        const ON_Xform xf = insertTransform(cursor, m_scale, m_degrees, ctx.cplane) *
                            ON_Xform::DiagonalTransformation(unitScale(m_src->units(), ctx.doc.units()));
        size_t n = 0;
        for (const Object& o : m_src->objects()) {
            if (++n > 400) break;  // a sketch of where it goes, not the whole of a large file
            for (auto& w : wireframe(*o.geometry)) {
                for (auto& p : w) p.Transform(xf);
                pv.shapes.push_back(std::move(w));
            }
        }
        pv.highlight = true;
        return pv;
    }

private:
    enum class Asking { Point, Scale, Rotation };
    bool m_typed;
    std::string m_path;
    std::shared_ptr<Document> m_src;  // the file as read, for the preview
    std::optional<ON_UUID> m_block;   // inserting a block of this model, named instead of a file
    bool m_asBlock = false;           // As=Block: the file as one block instance
    double m_scale = 1, m_degrees = 0;
    Asking m_asking = Asking::Point;

    static Prompt filePrompt()
    {
        Prompt p;
        p.text = "File to insert (.3dm), or the name of a block";
        return p;
    }
    Prompt pointPrompt() const
    {
        Prompt p;
        if (m_asking == Asking::Scale) p.text = "Scale <" + number(m_scale) + ">";
        else if (m_asking == Asking::Rotation) p.text = "Rotation angle in degrees <" + number(m_degrees) + ">";
        else {
            p.text = "Insertion point";
            p.options = {{"Scale", number(m_scale)}, {"Rotation", number(m_degrees)}};
            if (!m_block) p.options.push_back({"As", m_asBlock ? "Block" : "Objects"});
        }
        return p;
    }
    Step load(CommandContext& ctx, const std::string& path)
    {
        // A block of this model, by name (docs/commands/blocks.md).
        if (const BlockDefinition* b = ctx.doc.blockNamed(path)) {
            m_block = b->id;
            return cont(pointPrompt());
        }
        auto src = std::make_shared<Document>();
        std::string error;
        if (lower(path).size() < 4 || lower(path).compare(lower(path).size() - 4, 4, ".3dm") != 0)
            return {Step::State::Cancelled, {}, "Insert reads .3dm files."};
        if (!read3dm(*src, path, &error)) return {Step::State::Cancelled, {}, "Could not read " + path + ": " + error};
        m_path = path;
        m_src = std::move(src);
        return cont(pointPrompt());
    }
};

// ExportAll here: every shown object to the file named on the command line (the window's ExportAll asks in a dialog
// first; -ExportAll always asks here).
class ExportAllCommand : public Command {
public:
    const char* name() const override { return "ExportAll"; }
    bool recordsUndo() const override { return false; }
    Step start(CommandContext& ctx, const std::string& args) override
    {
        if (!unquoted(args).empty()) return run(ctx, unquoted(args));
        return cont(prompt());
    }
    Step input(CommandContext& ctx, const Input& in) override
    {
        if (in.kind == Input::Kind::Escape || in.kind == Input::Kind::Enter) return {Step::State::Cancelled, {}, {}};
        if (in.kind != Input::Kind::Text) return cont(prompt());
        return run(ctx, unquoted(in.text));
    }

private:
    static Prompt prompt()
    {
        Prompt p;
        p.text = "File name to export everything shown to (.step, .igs, .ifc, .stl, .obj, .skp, .glb, .gltf, .usda or .usdz)";
        return p;
    }
    static Step run(CommandContext& ctx, const std::string& path)
    {
        std::string report;
        const bool ok = exportFile(ctx.doc, shownObjects(ctx.doc), path, 1, report);
        return {ok ? Step::State::Done : Step::State::Cancelled, {}, report};
    }
};

}  // namespace

}  // namespace dn

DN_COMMAND("Import", dn::ImportCommand(false))
DN_COMMAND("-Import", dn::ImportCommand(true))
DN_COMMAND("Insert", dn::InsertCommand(false))
DN_COMMAND("-Insert", dn::InsertCommand(true))
DN_COMMAND("ExportAll", dn::ExportAllCommand())
DN_COMMAND("-ExportAll", dn::ExportAllCommand())
