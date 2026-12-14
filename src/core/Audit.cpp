// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Audit and Audit3dmFile (docs/commands/analysis_annotation.md).
#include "core/Audit.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <functional>
#include <map>
#include <set>
#include <sstream>

#include "core/Check.h"

namespace dn {

namespace {

struct UuidLess {
    bool operator()(const ON_UUID& a, const ON_UUID& b) const { return ON_UuidCompare(a, b) < 0; }
};
using UuidSet = std::set<ON_UUID, UuidLess>;

std::string plural(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

std::string uuidText(const ON_UUID& id)
{
    char s[40];
    ON_UuidToString(id, s);
    return s;
}

std::string kindName(const ON_Geometry* g)
{
    if (!g) return "nothing";
    if (const auto* b = ON_Brep::Cast(g)) return b->m_F.Count() == 1 ? "Surface" : "Polysurface";
    if (ON_Curve::Cast(g)) return "Curve";
    if (ON_Mesh::Cast(g)) return "Mesh";
    if (ON_SubD::Cast(g)) return "SubD";
    if (ON_Point::Cast(g)) return "Point";
    if (ON_PointCloud::Cast(g)) return "Point cloud";
    if (ON_TextDot::Cast(g)) return "Dot";
    if (ON_Hatch::Cast(g)) return "Hatch";
    if (ON_Text::Cast(g)) return "Text";
    if (ON_Leader::Cast(g)) return "Leader";
    if (ON_Dimension::Cast(g)) return "Dimension";
    if (ON_InstanceRef::Cast(g)) return "Block instance";
    return g->ClassId()->ClassName();
}

std::string objectName(const Object& o, size_t index)
{
    std::string s = "object " + std::to_string(index + 1) + " (" + kindName(o.geometry.get());
    if (!o.name.empty()) s += " \"" + o.name + "\"";
    return s + ")";
}

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Collects the lines of one heading; the heading is written only when something was found under it.
struct Section {
    std::string heading;
    std::vector<std::string> lines;
    void problem(AuditReport& r, const std::string& s)
    {
        ++r.problems;
        lines.push_back("  ✗ " + s);
    }
    void warning(AuditReport& r, const std::string& s)
    {
        ++r.warnings;
        lines.push_back("  ! " + s);
    }
    void flush(AuditReport& r)
    {
        if (lines.empty()) return;
        r.lines.push_back(heading);
        r.lines.insert(r.lines.end(), lines.begin(), lines.end());
    }
};

}  // namespace

std::string AuditReport::text() const
{
    std::string t = summary;
    for (const std::string& l : lines) t += "\n" + l;
    return t;
}

AuditReport auditDocument(const Document& doc)
{
    AuditReport r;
    const auto& objects = doc.objects();
    const auto& layers = doc.layers();
    const int nLayers = int(layers.size()), nLinetypes = int(doc.linetypes().size());
    const double tol = doc.absoluteTolerance();

    UuidSet blockIds;
    for (const BlockDefinition& b : doc.blocks()) blockIds.insert(b.id);
    UuidSet pageIds;
    for (const Page& p : doc.pages()) pageIds.insert(p.id);

    // ---- objects
    Section obj{"Objects:", {}};
    std::map<ON_UUID, size_t, UuidLess> seen;
    for (size_t i = 0; i < objects.size(); ++i) {
        const Object& o = objects[i];
        const std::string name = objectName(o, i);
        if (!o.geometry) {
            obj.problem(r, name + ": has no geometry");
            continue;
        }
        if (o.broken) obj.problem(r, name + ": was not valid when read from the file (kept as it is)");
        else if (const CheckResult c = checkGeometry(*o.geometry, tol); !c.valid) {
            obj.problem(r, name + ": " + c.summary);
            for (size_t k = 0; k < c.details.size() && k < 3; ++k) obj.lines.push_back("      " + c.details[k]);
        }
        if (o.layer < 0 || o.layer >= nLayers) obj.problem(r, name + ": its layer (" + std::to_string(o.layer) + ") does not exist");
        if (o.linetype < -1 || o.linetype >= nLinetypes)
            obj.problem(r, name + ": its linetype (" + std::to_string(o.linetype) + ") does not exist");
        if (o.uuid == ON_nil_uuid) obj.warning(r, name + ": has no ID");
        else if (auto [it, fresh] = seen.emplace(o.uuid, i); !fresh)
            obj.problem(r, name + ": has the same ID as " + objectName(objects[it->second], it->second) + " (" + uuidText(o.uuid) + ")");
        if (const auto* ref = ON_InstanceRef::Cast(o.geometry.get()); ref && !blockIds.count(ref->m_instance_definition_uuid))
            obj.problem(r, name + ": its block definition " + uuidText(ref->m_instance_definition_uuid) + " is missing");
        if (o.space != ON_nil_uuid && !pageIds.count(o.space)) obj.problem(r, name + ": lies on a page that does not exist");
    }
    obj.flush(r);

    // ---- layers
    Section lay{"Layers:", {}};
    std::map<std::pair<int, std::string>, int> names;  // (parent, lower-case name) -> first layer
    for (int i = 0; i < nLayers; ++i) {
        const Layer& l = layers[size_t(i)];
        const std::string name = "layer " + std::to_string(i + 1) + " \"" + l.name + "\"";
        if (l.name.empty()) lay.problem(r, "layer " + std::to_string(i + 1) + ": has no name");
        if (l.parent < -1 || l.parent >= nLayers || l.parent == i) {
            lay.problem(r, name + ": its parent layer (" + std::to_string(l.parent) + ") does not exist");
        } else {
            // Up the parents: a loop never reaches the top.
            int p = l.parent, steps = 0;
            while (p >= 0 && p < nLayers && steps <= nLayers) p = layers[size_t(p)].parent, ++steps;
            if (steps > nLayers) lay.problem(r, name + ": its parent layers go round in a loop");
        }
        if (l.linetype < -1 || l.linetype >= nLinetypes)
            lay.problem(r, name + ": its linetype (" + std::to_string(l.linetype) + ") does not exist");
        if (!l.name.empty())
            if (auto [it, fresh] = names.emplace(std::make_pair(l.parent, lower(l.name)), i); !fresh)
                lay.problem(r, name + ": has the same name as layer " + std::to_string(it->second + 1) + " beside it");
    }
    lay.flush(r);

    // ---- blocks
    Section blk{"Blocks:", {}};
    std::map<std::string, size_t> blockNames;
    std::map<ON_UUID, UuidSet, UuidLess> uses;  // definition -> definitions its members are instances of
    const auto& blocks = doc.blocks();
    for (size_t i = 0; i < blocks.size(); ++i) {
        const BlockDefinition& b = blocks[i];
        const std::string name = "block \"" + b.name + "\"";
        if (auto [it, fresh] = blockNames.emplace(lower(b.name), i); !fresh) blk.problem(r, name + ": its name is used by another block");
        if (b.members.empty() && !b.linked) blk.warning(r, name + ": is empty");
        for (const BlockMember& m : b.members)
            if (const auto* ref = ON_InstanceRef::Cast(m.object.geometry.get())) {
                uses[b.id].insert(ref->m_instance_definition_uuid);
                if (!blockIds.count(ref->m_instance_definition_uuid))
                    blk.problem(r, name + ": holds an instance of a missing block " + uuidText(ref->m_instance_definition_uuid));
            }
    }
    for (const BlockDefinition& b : blocks) {
        // Down through the definitions it uses: does it reach itself?
        UuidSet visited;
        std::function<bool(const ON_UUID&)> reaches = [&](const ON_UUID& at) {
            auto it = uses.find(at);
            if (it == uses.end()) return false;
            for (const ON_UUID& next : it->second) {
                if (next == b.id) return true;
                if (visited.insert(next).second && reaches(next)) return true;
            }
            return false;
        };
        if (reaches(b.id)) blk.problem(r, "block \"" + b.name + "\": contains itself (directly or through other blocks)");
    }
    blk.flush(r);

    // ---- groups
    Section grp{"Groups:", {}};
    std::map<int, int> members;
    std::map<int, std::string> groupNames;
    for (const Object& o : objects)
        for (const GroupRef& g : o.groups) ++members[g.id], groupNames[g.id] = g.name;
    for (const auto& [id, count] : members)
        if (count < 2) grp.warning(r, "group \"" + groupNames[id] + "\": has only one member");
    grp.flush(r);

    // ---- annotation styles
    Section sty{"Annotation styles:", {}};
    std::set<std::string> styleNames;
    for (const auto& s : doc.dimStyles()) {
        if (!s) continue;
        ON_String n(s->Name());
        const std::string name = n.Array() ? n.Array() : "";
        if (!styleNames.insert(lower(name)).second) sty.warning(r, "annotation style \"" + name + "\": its name is used twice");
    }
    sty.flush(r);

    const std::string scope = "in " + plural(objects.size(), "object", "objects") + ", " + plural(layers.size(), "layer", "layers") +
                              ", " + plural(blocks.size(), "block", "blocks") + ".";
    if (r.problems == 0 && r.warnings == 0) r.summary = "Audit: no problems found " + scope;
    else
        r.summary = "Audit: " + plural(size_t(r.problems), "problem", "problems") + ", " +
                    plural(size_t(r.warnings), "warning", "warnings") + " " + scope;
    return r;
}

AuditReport audit3dmFile(const std::string& path)
{
    AuditReport r;
    FILE* fp = ON::OpenFile(path.c_str(), "rb");
    if (!fp) {
        r.problems = 1;
        r.summary = "Audit3dmFile: cannot open \"" + path + "\".";
        return r;
    }
    std::fseek(fp, 0, SEEK_END);
    const long size = std::ftell(fp);
    std::fseek(fp, 0, SEEK_SET);

    ON_wString logText;
    ON_TextLog log(logText);
    ONX_Model model;
    bool read = false;
    unsigned crc = 0, critical = 0;
    int version = 0;
    {
        ON_BinaryFile archive(ON::archive_mode::read3dm, fp);
        const int errorsBefore = ON_GetErrorCount();
        read = model.Read(archive, &log);
        crc = archive.BadCRCCount();
        critical = archive.CriticalErrorCount() + unsigned(std::max(0, ON_GetErrorCount() - errorsBefore));
        version = archive.Archive3dmVersion();
    }
    ON::CloseFile(fp);

    r.lines.push_back("File: " + path);
    r.lines.push_back("Size: " + std::to_string(size) + " bytes");
    if (version > 0) r.lines.push_back("3dm version: " + std::to_string(version));
    {
        ON_String app(model.m_properties.m_Application.m_application_name);
        if (app.Length() > 0) r.lines.push_back(std::string("Written by: ") + app.Array());
        const ON_3dmRevisionHistory& h = model.m_properties.m_RevisionHistory;
        ON_String by(h.m_sLastEditedBy.Length() ? h.m_sLastEditedBy : h.m_sCreatedBy);
        if (by.Length() > 0) r.lines.push_back(std::string("Last edited by: ") + by.Array());
        const ON_UnitSystem& u = model.m_settings.m_ModelUnitsAndTolerances.m_unit_system;
        ON_String units(u.UnitSystemName());
        char tol[64];
        std::snprintf(tol, sizeof tol, "%g", model.m_settings.m_ModelUnitsAndTolerances.m_absolute_tolerance);
        r.lines.push_back(std::string("Units: ") + (units.Array() ? units.Array() : "?") + ", tolerance " + tol);
    }

    struct Table {
        const char* name;
        ON_ModelComponent::Type type;
    };
    const Table tables[] = {
        {"Objects", ON_ModelComponent::Type::ModelGeometry},
        {"Layers", ON_ModelComponent::Type::Layer},
        {"Linetypes", ON_ModelComponent::Type::LinePattern},
        {"Block definitions", ON_ModelComponent::Type::InstanceDefinition},
        {"Annotation styles", ON_ModelComponent::Type::DimStyle},
        {"Materials", ON_ModelComponent::Type::RenderMaterial},
        {"Groups", ON_ModelComponent::Type::Group},
        {"Hatch patterns", ON_ModelComponent::Type::HatchPattern},
        {"Texture mappings", ON_ModelComponent::Type::TextureMapping},
    };
    r.lines.push_back("Contents:");
    for (const Table& t : tables) r.lines.push_back(std::string("  ") + t.name + ": " + std::to_string(model.ActiveComponentCount(t.type)));

    // Objects that are not valid.
    int bad = 0;
    std::vector<std::string> badLines;
    ONX_ModelComponentIterator it(model, ON_ModelComponent::Type::ModelGeometry);
    for (const ON_ModelComponent* c = it.FirstComponent(); c; c = it.NextComponent()) {
        const auto* mg = ON_ModelGeometryComponent::Cast(c);
        const ON_Geometry* g = mg ? mg->Geometry(nullptr) : nullptr;
        if (!g) continue;
        ON_wString why;
        ON_TextLog whyLog(why);
        if (g->IsValid(&whyLog)) continue;
        ++bad;
        if (badLines.size() < 20) {
            std::string line = "  ✗ " + kindName(g);
            if (const ON_3dmObjectAttributes* a = mg->Attributes(nullptr)) {
                const ON_Layer* layer = ON_Layer::Cast(model.LayerFromIndex(a->m_layer_index).ModelComponent());
                if (layer) {
                    ON_String ln(layer->Name());
                    if (ln.Length()) line += std::string(" on layer \"") + ln.Array() + "\"";
                }
                if (a->m_uuid != ON_nil_uuid) line += " " + uuidText(a->m_uuid);
            }
            ON_String first(why);
            std::string w = first.Array() ? first.Array() : "";
            if (const size_t nl = w.find('\n'); nl != std::string::npos) w.resize(nl);
            while (!w.empty() && (w.front() == ' ' || w.front() == '\t')) w.erase(w.begin());
            if (!w.empty()) line += ": " + w;
            badLines.push_back(line);
        }
    }

    std::vector<std::string> readLines;
    if (!read) readLines.push_back("  ✗ openNURBS could not read the file to the end");
    if (crc) readLines.push_back("  ✗ " + plural(crc, "damaged chunk (CRC error)", "damaged chunks (CRC errors)"));
    if (critical) readLines.push_back("  ✗ " + plural(critical, "read error", "read errors"));
    {
        ON_String l(logText);
        std::istringstream in(l.Array() ? l.Array() : "");
        std::string line;
        int n = 0;
        while (std::getline(in, line) && n < 10)
            if (line.find_first_not_of(" \t") != std::string::npos) readLines.push_back("      " + line), ++n;
    }
    r.problems = (read ? 0 : 1) + int(crc) + int(critical) + bad;
    if (readLines.size() > 0) {
        r.lines.push_back("Reading:");
        r.lines.insert(r.lines.end(), readLines.begin(), readLines.end());
    }
    if (bad) {
        r.lines.push_back("Invalid objects: " + std::to_string(bad) + (bad > 20 ? " (the first 20)" : ""));
        r.lines.insert(r.lines.end(), badLines.begin(), badLines.end());
    }
    if (r.problems == 0) r.summary = "Audit3dmFile: the file reads cleanly.";
    else {
        std::string what;
        if (!read || crc || critical) what = "it does not read cleanly";
        if (bad) what += std::string(what.empty() ? "" : "; ") + plural(size_t(bad), "invalid object", "invalid objects");
        r.summary = "Audit3dmFile: the file has problems: " + what + ".";
    }
    return r;
}

}  // namespace dn
