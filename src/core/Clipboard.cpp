// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Clipboard.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include "core/File3dm.h"

namespace dn {

namespace {

// A file of our own in the temporary folder, removed when done.
struct TempFile {
    std::filesystem::path path;
    TempFile()
    {
        static int n = 0;
        path = std::filesystem::temp_directory_path() /
               ("dnurbs_clipboard_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)) + "_" + std::to_string(++n) + ".3dm");
    }
    ~TempFile()
    {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
};

int layerNamed(Document& doc, const Layer& want)
{
    const auto& layers = doc.layers();
    for (size_t i = 0; i < layers.size(); ++i)
        if (layers[i].name == want.name) return int(i);
    return doc.addLayer(want);
}

}  // namespace

std::string objectsToBytes(const Document& doc, const std::vector<ObjectId>& ids)
{
    Document clip;
    clip.setUnits(doc.units());
    clip.setAbsoluteTolerance(doc.absoluteTolerance());
    std::vector<std::pair<ObjectId, ObjectId>> added;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        if (!o) continue;
        const Layer& l = doc.layers()[size_t(o->layer)];
        const ObjectId nid = clip.add(*o->geometry, layerNamed(clip, l), &o->frame);
        if (!nid) continue;
        if (!o->groups.empty()) clip.setGroups(nid, o->groups);
        clip.setObjectFileLook(nid, o->fileLook);
        added.push_back({id, nid});
    }
    if (added.empty()) return {};
    TempFile f;
    if (!write3dm(clip, f.path.string())) return {};
    std::ifstream in(f.path, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::vector<ObjectId> objectsFromBytes(Document& doc, const std::string& bytes)
{
    std::vector<ObjectId> out;
    if (bytes.empty()) return out;
    TempFile f;
    {
        std::ofstream o(f.path, std::ios::binary);
        o.write(bytes.data(), std::streamsize(bytes.size()));
    }
    Document clip;
    if (!read3dm(clip, f.path.string())) return out;
    // Groups copied together become new groups, with names no group of the document has.
    std::set<std::string> taken;
    for (const GroupRef& g : doc.groups()) taken.insert(g.name);
    std::map<int, GroupRef> renamed;
    auto newGroup = [&](int old) {
        auto it = renamed.find(old);
        if (it != renamed.end()) return it->second;
        GroupRef g;
        g.id = doc.newGroupId();
        for (int n = 1;; ++n) {
            char name[32];
            std::snprintf(name, sizeof name, "Group%02d", n);
            if (!taken.count(name)) {
                g.name = name;
                break;
            }
        }
        taken.insert(g.name);
        renamed[old] = g;
        return g;
    };
    for (const Object& o : clip.objects()) {
        const ObjectId id = doc.add(*o.geometry, layerNamed(doc, clip.layers()[size_t(o.layer)]), &o.frame);
        if (!id) continue;
        doc.setObjectFileLook(id, o.fileLook);
        if (!o.groups.empty()) {
            std::vector<GroupRef> gs;
            for (const GroupRef& g : o.groups) gs.push_back(newGroup(g.id));
            doc.setGroups(id, gs);
        }
        out.push_back(id);
    }
    return out;
}

}  // namespace dn
