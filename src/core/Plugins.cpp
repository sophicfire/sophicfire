// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 23, plugins card (docs/commands/plugins.md): manifests, the plugins folder, installing, tiers.
#include "core/Plugins.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "core/Command.h"
#include "core/PluginRun.h"
#include "core/Tr.h"
#include "core/nodes/Json.h"

namespace dn::plugins {

namespace fs = std::filesystem;

namespace {

std::vector<Plugin>& list()
{
    static std::vector<Plugin> l;
    return l;
}

// The command names registered for plugins (lowercase), and the names themselves (their storage stays).
std::set<std::string>& registeredNames()
{
    static std::set<std::string> s;
    return s;
}
std::set<std::string>& names()
{
    static std::set<std::string> s;
    return s;
}

std::set<std::string>& extraFileCommands()
{
    static std::set<std::string> s;
    return s;
}

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string readFile(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

bool validId(const std::string& id)
{
    if (id.empty() || id.size() > 64) return false;
    if (!std::isalnum(static_cast<unsigned char>(id[0]))) return false;
    for (char c : id)
        if (!(std::islower(static_cast<unsigned char>(c)) || std::isdigit(static_cast<unsigned char>(c)) || c == '.' || c == '_' ||
              c == '-'))
            return false;
    return true;
}

bool validCommandName(const std::string& n)
{
    if (n.empty() || n.size() > 48 || !std::isalpha(static_cast<unsigned char>(n[0]))) return false;
    for (char c : n)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_')) return false;
    return true;
}

bool validVersion(const std::string& v)
{
    if (v.empty() || !std::isdigit(static_cast<unsigned char>(v[0]))) return false;
    for (char c : v)
        if (!(std::isdigit(static_cast<unsigned char>(c)) || c == '.' || std::isalpha(static_cast<unsigned char>(c)) || c == '-'))
            return false;
    return true;
}

// A path inside the plugin's folder: relative, without "..".
bool insidePath(const std::string& rel)
{
    if (rel.empty() || rel[0] == '/' || rel[0] == '~') return false;
#if defined(_WIN32)
    if (rel[0] == '\\' || rel.find(':') != std::string::npos) return false;  // a drive, a share, a file's second stream
#endif
    for (const auto& part : fs::path(rel))
        if (part == "..") return false;
    return true;
}

}  // namespace

const char* tierKey(Tier t)
{
    switch (t) {
    case Tier::Read: return "read";
    case Tier::Modeling: return "modeling";
    case Tier::Full: return "full";
    }
    return "modeling";
}

std::optional<Tier> tierFromKey(const std::string& key)
{
    const std::string k = lower(key);
    if (k == "read") return Tier::Read;
    if (k == "modeling" || k == "modelling") return Tier::Modeling;
    if (k == "full") return Tier::Full;
    return std::nullopt;
}

std::string tierTitle(Tier t)
{
    switch (t) {
    case Tier::Read: return tr("Read");
    case Tier::Modeling: return tr("Modeling");
    case Tier::Full: return tr("Full");
    }
    return {};
}

std::string tierSummary(Tier t)
{
    switch (t) {
    case Tier::Read: return tr("Sees the model and the selection, asks you for points, numbers and objects; changes nothing.");
    case Tier::Modeling: return tr("Also adds, changes and deletes objects and runs commands (not the ones that open or save files).");
    case Tier::Full: return tr("Also runs the commands that open or save files and reads and writes files; Sophicfire asks you each time.");
    }
    return {};
}

int compareVersions(const std::string& a, const std::string& b)
{
    auto parts = [](const std::string& v) {
        std::vector<long> out;
        std::string cur;
        for (char c : v + ".") {
            if (std::isdigit(static_cast<unsigned char>(c))) cur += c;
            else if (c == '.') {
                out.push_back(cur.empty() ? 0 : std::stol(cur.substr(0, 9)));
                cur.clear();
            } else if (!cur.empty() || c == '-') {  // "1.2.0-beta": the rest of the part is a label
                break;
            }
        }
        return out;
    };
    std::vector<long> x = parts(a), y = parts(b);
    const size_t n = std::max(x.size(), y.size());
    x.resize(n, 0);
    y.resize(n, 0);
    for (size_t i = 0; i < n; ++i)
        if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}

bool parseManifest(const std::string& text, Manifest& m, std::vector<std::string>& problems)
{
    m = {};
    std::string why;
    const auto doc = json::parse(text, &why);
    if (!doc || !doc->isObject()) {
        problems.push_back(tr("plugin.json is not a JSON object: %1", why));
        return false;
    }
    const json::Value& o = *doc;
    if (const auto* f = o.get("format"); f && f->isString() && f->s != kManifestFormat)
        problems.push_back(tr("plugin.json has the format \"%1\", not \"%2\".", f->s, std::string(kManifestFormat)));
    bool ok = true;
    m.id = o.str("id");
    if (!validId(m.id)) {
        problems.push_back(tr("The id \"%1\" is not usable: lowercase letters, digits, dots, _ and -, up to 64.", m.id));
        ok = false;
    }
    m.name = o.str("name");
    if (m.name.empty()) {
        problems.push_back(tr("The plugin has no name."));
        ok = false;
    }
    m.version = o.str("version");
    if (!validVersion(m.version)) {
        problems.push_back(tr("The version \"%1\" is not a version number (1.0.0).", m.version));
        ok = false;
    }
    m.author = o.str("author");
    m.description = o.str("description");
    m.minDnurbs = o.str("min_dnurbs");
    if (!m.minDnurbs.empty() && !validVersion(m.minDnurbs)) {
        problems.push_back(tr("min_dnurbs \"%1\" is not a version number.", m.minDnurbs));
        ok = false;
    }
    const std::string tier = o.str("tier");
    if (tier.empty()) {
        m.tier = Tier::Modeling;
    } else if (auto t = tierFromKey(tier)) {
        m.tier = *t;
    } else {
        problems.push_back(tr("The tier \"%1\" is not read, modeling or full.", tier));
        ok = false;
    }
    if (const auto* cs = o.get("commands")) {
        if (!cs->isArray()) {
            problems.push_back(tr("\"commands\" is not a list."));
            ok = false;
        } else {
            std::set<std::string> seen;
            for (const json::Value& c : cs->items) {
                PluginCommand pc;
                pc.name = c.str("name");
                pc.script = c.str("script");
                pc.label = c.str("label", pc.name);
                pc.tooltip = c.str("tooltip", pc.label);
                pc.icon = c.str("icon");
                pc.toolbar = c.flag("toolbar", true);
                pc.menu = c.flag("menu", true);
                if (!validCommandName(pc.name)) {
                    problems.push_back(tr("The command name \"%1\" is not usable: letters, digits and _, starting with a letter.", pc.name));
                    ok = false;
                    continue;
                }
                if (!seen.insert(lower(pc.name)).second) {
                    problems.push_back(tr("The command %1 is listed twice.", pc.name));
                    ok = false;
                    continue;
                }
                if (!insidePath(pc.script) || fs::path(pc.script).extension() != ".py") {
                    problems.push_back(tr("%1: its script \"%2\" is not a .py file in the plugin's folder.", pc.name, pc.script));
                    ok = false;
                    continue;
                }
                if (!pc.icon.empty()) {
                    const std::string ext = lower(fs::path(pc.icon).extension().string());
                    if (!insidePath(pc.icon) || (ext != ".svg" && ext != ".png")) {
                        problems.push_back(tr("%1: its icon \"%2\" is not an SVG or PNG in the plugin's folder; a placeholder is shown.",
                                              pc.name, pc.icon));
                        pc.icon.clear();
                    }
                }
                m.commands.push_back(pc);
            }
        }
    }
    if (const auto* n = o.get("nodes")) {
        if (n->isString() && insidePath(n->s)) m.nodes = n->s;
        else if (!n->isNull()) problems.push_back(tr("\"nodes\" is not a folder in the plugin's folder; its node kinds are left out."));
    }
    return ok;
}

bool readManifestAt(const std::string& folder, Manifest& m, std::vector<std::string>& problems)
{
    const fs::path p = fs::path(folder) / kManifestFile;
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) {
        problems.push_back(tr("There is no plugin.json in %1.", folder));
        return false;
    }
    return parseManifest(readFile(p), m, problems);
}

std::vector<Plugin> scanPlugins(const std::string& folder, const std::set<std::string>& disabled, const std::string& dnurbsVersion)
{
    std::vector<Plugin> out;
    std::error_code ec;
    std::vector<fs::path> dirs;
    if (fs::is_directory(folder, ec))
        for (const auto& e : fs::directory_iterator(folder, ec))
            if (e.is_directory() && e.path().filename().string()[0] != '.' && fs::exists(e.path() / kManifestFile)) dirs.push_back(e.path());
    std::sort(dirs.begin(), dirs.end());
    std::set<std::string> ids, taken;
    for (const fs::path& d : dirs) {
        Plugin p;
        p.folder = d.string();
        p.loaded = readManifestAt(p.folder, p.manifest, p.problems);
        if (p.manifest.id.empty()) p.manifest.id = d.filename().string();
        if (p.manifest.name.empty()) p.manifest.name = d.filename().string();
        p.enabled = !disabled.count(p.manifest.id);
        if (p.loaded && !ids.insert(p.manifest.id).second) {
            p.problems.push_back(tr("Another plugin has the id %1; this one is left out.", p.manifest.id));
            p.loaded = false;
        }
        if (p.loaded && !p.manifest.minDnurbs.empty() && compareVersions(dnurbsVersion, p.manifest.minDnurbs) < 0) {
            p.problems.push_back(tr("It needs Sophicfire %1 or newer (this is %2).", p.manifest.minDnurbs, dnurbsVersion));
            p.loaded = false;
        }
        if (p.loaded) {
            for (const PluginCommand& c : p.manifest.commands) {
                if (!fs::is_regular_file(d / c.script, ec)) {
                    p.problems.push_back(tr("%1: its script %2 is missing.", c.name, c.script));
                    continue;
                }
                if (!c.icon.empty() && !fs::is_regular_file(d / c.icon, ec))
                    p.problems.push_back(tr("%1: its icon %2 is missing; a placeholder is shown.", c.name, c.icon));
                // A name DNURBS has itself, or an earlier plugin took (a name registered for a plugin before is ours).
                if (taken.count(lower(c.name)) || (!registeredNames().count(lower(c.name)) && createCommand(c.name))) {
                    p.problems.push_back(tr("%1: Sophicfire or another plugin already has a command of this name; it is left out.", c.name));
                    continue;
                }
                taken.insert(lower(c.name));
                p.commands.push_back(c.name);
            }
            if (!p.manifest.nodes.empty()) {
                if (fs::is_directory(d / p.manifest.nodes, ec)) p.nodePack = "Plugin: " + p.manifest.name;
                else p.problems.push_back(tr("Its node folder %1 is missing.", p.manifest.nodes));
            }
        }
        out.push_back(std::move(p));
    }
    list() = out;
    // Each command name is registered once; the command made looks its plugin up when it starts, so a plugin turned
    // off, removed or changed since is seen.
    for (const Plugin& p : list())
        for (const std::string& c : p.commands) {
            if (registeredNames().count(lower(c))) continue;
            const std::string& stored = *names().insert(c).first;
            registeredNames().insert(lower(c));
            registerCommand(stored.c_str(), [stored] { return makePluginRun(stored); });
        }
    return out;
}

const std::vector<Plugin>& plugins() { return list(); }

const Plugin* pluginOfCommand(const std::string& name, const PluginCommand** command)
{
    const std::string n = lower(name);
    for (const Plugin& p : list()) {
        if (!p.loaded) continue;
        for (const std::string& c : p.commands) {
            if (lower(c) != n) continue;
            for (const PluginCommand& pc : p.manifest.commands)
                if (pc.name == c) {
                    if (command) *command = &pc;
                    return &p;
                }
        }
    }
    return nullptr;
}

const Plugin* findPlugin(const std::string& id)
{
    for (const Plugin& p : list())
        if (p.manifest.id == id) return &p;
    return nullptr;
}

void setEnabled(const std::string& id, bool on)
{
    for (Plugin& p : list())
        if (p.manifest.id == id) p.enabled = on;
}

std::string pluginRoot(const std::string& from)
{
    std::error_code ec;
    if (fs::is_regular_file(fs::path(from) / kManifestFile, ec)) return from;
    std::vector<fs::path> found;
    if (fs::is_directory(from, ec))
        for (const auto& e : fs::directory_iterator(from, ec))
            if (e.is_directory() && e.path().filename().string() != "__MACOSX" && fs::is_regular_file(e.path() / kManifestFile, ec))
                found.push_back(e.path());
    return found.size() == 1 ? found.front().string() : std::string();
}

std::string installPlugin(const std::string& from, const std::string& pluginsFolder, bool replace, std::string* why)
{
    auto fail = [&](const std::string& w) {
        if (why) *why = w;
        return std::string();
    };
    const std::string root = pluginRoot(from);
    if (root.empty()) return fail(tr("No plugin.json was found in %1 (or in one folder directly in it).", from));
    Manifest m;
    std::vector<std::string> problems;
    if (!readManifestAt(root, m, problems)) return fail(problems.empty() ? tr("plugin.json could not be read.") : problems.front());
    std::error_code ec;
    const fs::path to = fs::path(pluginsFolder) / m.id;
    if (fs::weakly_canonical(root, ec) == fs::weakly_canonical(to, ec)) return m.id;  // already where it goes
    if (fs::exists(to, ec)) {
        if (!replace) return fail(tr("A plugin with the id %1 is installed already.", m.id));
        fs::remove_all(to, ec);
        if (ec) return fail(tr("The installed copy of %1 could not be removed: %2", m.id, ec.message()));
    }
    fs::create_directories(pluginsFolder, ec);
    fs::copy(root, to, fs::copy_options::recursive, ec);
    if (ec) {
        std::error_code ignore;
        fs::remove_all(to, ignore);
        return fail(tr("The plugin could not be copied: %1", ec.message()));
    }
    // Python's caches are not part of a plugin.
    std::vector<fs::path> caches;
    for (auto it = fs::recursive_directory_iterator(to, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        if (it->is_directory() && it->path().filename() == "__pycache__") caches.push_back(it->path());
    for (const fs::path& c : caches) fs::remove_all(c, ec);
    return m.id;
}

// ---- tiers

Tier tierOfCall(const std::string& call)
{
    static const std::set<std::string> read = {"info", "print", "scene", "selection", "object", "select",
                                               "ask_point", "ask_number", "ask_objects", "ask_text", "cancel"};
    static const std::set<std::string> modeling = {"add", "replace", "delete", "command", "set_attributes"};
    if (read.count(call)) return Tier::Read;
    if (modeling.count(call)) return Tier::Modeling;
    return Tier::Full;  // read_file, write_file, and anything not known
}

bool callAllowed(Tier tier, const std::string& call, std::string* why)
{
    const Tier need = tierOfCall(call);
    if (int(tier) >= int(need)) return true;
    if (why)
        *why = tr("\"%1\" needs the %2 tier; this plugin has the %3 tier.", call, tierTitle(need), tierTitle(tier));
    return false;
}

bool commandTouchesFiles(const std::string& typed)
{
    std::string n = lower(typed);
    while (!n.empty() && (n[0] == '-' || n[0] == '_' || n[0] == '!')) n.erase(0, 1);
    static const std::set<std::string> files = {
        "open", "save", "saveas", "savesmall", "saveastemplate", "incrementalsave", "export", "exportwithorigin",
        "exportselected", "import", "insert", "attach", "worksession", "readcommandfile", "new", "close", "exit", "quit",
        "print", "viewcapturetofile", "viewcapturetoclipboard", "nodeplayer", "recover", "revert", "audit3dmfile",
        "exportruifile", "optionsimport", "optionsexport", "packagemanager", "scripteditor", "editpythonscript",
        "runpythonscript", "runscript", "insertfile", "picture", "picturestyle", "layerbook"};
    return files.count(n) > 0 || extraFileCommands().count(n) > 0;
}

void addFileCommands(const std::vector<std::string>& names)
{
    for (const std::string& n : names) extraFileCommands().insert(lower(n));
}

}  // namespace dn::plugins
