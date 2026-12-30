// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/LayerTools.h"

#include <algorithm>
#include <cctype>
#include <functional>
#include <map>
#include <set>
#include <sstream>

#include "core/LayerNames.h"

namespace dn {

namespace {

std::string lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

bool fail(std::string* why, const std::string& w)
{
    if (why) *why = w;
    return false;
}

bool validLayer(const Document& doc, int layer) { return layer >= 0 && layer < int(doc.layers().size()); }

// The layer and the layers it sits in.
std::set<int> withParents(const Document& doc, int layer)
{
    std::set<int> out;
    for (int i = layer, guard = 0; validLayer(doc, i) && guard < 1000; i = doc.layers()[size_t(i)].parent, ++guard) out.insert(i);
    return out;
}

// Text fields of the states' file text: tabs, newlines and backslashes escaped.
std::string escape(const std::string& s)
{
    std::string out;
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '\t') out += "\\t";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else out += c;
    }
    return out;
}
std::string unescape(const std::string& s)
{
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\' || i + 1 == s.size()) {
            out += s[i];
            continue;
        }
        const char n = s[++i];
        out += n == 't' ? '\t' : n == 'n' ? '\n' : n == 'r' ? '\r' : n;
    }
    return out;
}
std::vector<std::string> fields(const std::string& line)
{
    std::vector<std::string> out;
    size_t start = 0;
    for (;;) {
        const size_t tab = line.find('\t', start);
        out.push_back(unescape(line.substr(start, tab == std::string::npos ? std::string::npos : tab - start)));
        if (tab == std::string::npos) break;
        start = tab + 1;
    }
    return out;
}

}  // namespace

std::vector<int> layerAndSublayers(const Document& doc, int layer)
{
    std::vector<int> out;
    if (!validLayer(doc, layer)) return out;
    out.push_back(layer);
    for (int i = 0; i < int(doc.layers().size()); ++i) {
        if (i == layer) continue;
        if (withParents(doc, i).count(layer)) out.push_back(i);
    }
    return out;
}

std::string layerCopyName(const Document& doc, const std::string& name)
{
    auto taken = [&](const std::string& n) {
        return std::any_of(doc.layers().begin(), doc.layers().end(), [&](const Layer& l) { return l.name == n; });
    };
    const std::string base = name + " 副本";
    if (!taken(base)) return base;
    for (int k = 2;; ++k)
        if (const std::string n = base + " " + std::to_string(k); !taken(n)) return n;
}

int newSublayer(Document& doc, int parent)
{
    if (!validLayer(doc, parent)) return -1;
    Layer l = doc.newLayer();
    l.parent = parent;
    const int made = doc.addLayer(l);
    doc.setCurrentLayer(made);
    return made;
}

namespace {
std::vector<int> siblingsOf(const Document& doc, int layer)
{
    std::vector<int> out;
    const int parent = doc.layers()[size_t(layer)].parent;
    for (int i = 0; i < int(doc.layers().size()); ++i)
        if (doc.layers()[size_t(i)].parent == parent) out.push_back(i);
    return out;
}
}  // namespace

std::pair<int, int> layerPlaceAmongSiblings(const Document& doc, int layer)
{
    if (!validLayer(doc, layer)) return {-1, 0};
    const std::vector<int> sibs = siblingsOf(doc, layer);
    return {int(std::find(sibs.begin(), sibs.end(), layer) - sibs.begin()), int(sibs.size())};
}

bool moveLayerAmongSiblings(Document& doc, int layer, int step, std::string* why)
{
    auto fail = [&](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    if (!validLayer(doc, layer)) return fail("No such layer.");
    if (step != -1 && step != 1) return fail("Move one place up or down.");
    const std::vector<int> sibs = siblingsOf(doc, layer);
    const int k = int(std::find(sibs.begin(), sibs.end(), layer) - sibs.begin());
    const int to = k + step;
    if (to < 0) return fail("Layer " + layerFullName(doc, layer) + " is first already.");
    if (to >= int(sibs.size())) return fail("Layer " + layerFullName(doc, layer) + " is last already.");
    // Taking the neighbour's place in the table puts it just before (up) or just after (down) that neighbour.
    return doc.moveLayerInTable(layer, sibs[size_t(to)], why);
}

bool moveLayerToParent(Document& doc, int layer, std::string* why)
{
    if (!validLayer(doc, layer)) {
        if (why) *why = "No such layer.";
        return false;
    }
    const int parent = doc.layers()[size_t(layer)].parent;
    if (parent < 0 || parent >= int(doc.layers().size())) {
        if (why) *why = "Layer " + layerFullName(doc, layer) + " is at the top level already.";
        return false;
    }
    if (!doc.setLayerParent(layer, doc.layers()[size_t(parent)].parent, why)) return false;
    // Right after the layer it came out of.
    return doc.moveLayerInTable(layer, layer > parent ? parent + 1 : parent, why);
}

int duplicateLayer(Document& doc, int layer, bool objects, int* copied)
{
    if (copied) *copied = 0;
    if (!validLayer(doc, layer)) return -1;
    const std::vector<int> originals = layerAndSublayers(doc, layer);
    // Copies of the layers first (parents before sublayers: a sublayer's parent may come later in the table).
    std::map<int, int> copyOf;
    std::function<int(int)> copyLayer = [&](int i) -> int {
        if (auto c = copyOf.find(i); c != copyOf.end()) return c->second;
        Layer l = doc.layers()[size_t(i)];
        if (i != layer) {
            if (copyOf.find(l.parent) == copyOf.end() && std::find(originals.begin(), originals.end(), l.parent) != originals.end())
                copyLayer(l.parent);
            if (auto p = copyOf.find(l.parent); p != copyOf.end()) l.parent = p->second;
        }
        l.name = layerCopyName(doc, l.name);
        const int made = doc.addLayer(l);
        copyOf[i] = made;
        return made;
    };
    for (int i : originals) copyLayer(i);
    if (objects) {
        std::vector<std::pair<ObjectId, ObjectId>> made;
        std::vector<ObjectId> ids;
        for (const Object& o : doc.objects())
            if (copyOf.count(o.layer)) ids.push_back(o.id);
        for (ObjectId id : ids) {
            const Object* o = doc.find(id);
            if (!o) continue;
            const Object original = *o;  // add() may move the vector
            const ObjectId c = doc.add(*original.geometry, copyOf[original.layer], &original.frame, original.broken);
            if (!c) continue;
            doc.copyAttributes(c, original.linetype, original.name, original.color);
            doc.setObjectFileLook(c, original.fileLook);
            if (original.drawOrder) doc.setObjectDrawOrder(c, original.drawOrder);
            if (original.hidden || original.locked) doc.setState(c, original.hidden, original.locked);
            made.push_back({id, c});
        }
        doc.copyGroups(made);
        if (copied) *copied = int(made.size());
    }
    return copyOf[layer];
}

bool oneLayerOn(Document& doc, int layer, std::string* why)
{
    if (!validLayer(doc, layer)) return fail(why, "No such layer.");
    doc.setCurrentLayer(layer);  // on, with the layers it sits in
    const std::set<int> keep = withParents(doc, layer);
    for (int i = 0; i < int(doc.layers().size()); ++i) {
        if (keep.count(i) || withParents(doc, i).count(layer)) continue;  // it, its parents, its sublayers
        Layer l = doc.layers()[size_t(i)];
        if (!l.visible) continue;
        l.visible = false;
        doc.setLayer(i, l);
    }
    return true;
}

bool oneLayerOff(Document& doc, int layer, std::string* why)
{
    if (!validLayer(doc, layer)) return fail(why, "No such layer.");
    if (withParents(doc, doc.currentLayer()).count(layer))
        return fail(why, "Layer " + layerFullName(doc, layer) +
                             (layer == doc.currentLayer() ? " is the current layer" : " holds the current layer") +
                             ": it cannot be turned off. Make another layer current first.");
    Layer l = doc.layers()[size_t(layer)];
    if (!l.visible) return true;
    l.visible = false;
    return doc.setLayer(layer, l, why);
}

int isolateLock(Document& doc)
{
    std::vector<ObjectId> ids;
    for (const Object& o : doc.objects())
        if (doc.isVisible(o) && !o.locked && !doc.isSelected(o.id)) ids.push_back(o.id);
    for (ObjectId id : ids) doc.setState(id, doc.find(id)->hidden, true);
    auto& remembered = doc.isolateLocked();
    for (ObjectId id : ids)
        if (std::find(remembered.begin(), remembered.end(), id) == remembered.end()) remembered.push_back(id);
    return int(ids.size());
}

int unisolateLock(Document& doc)
{
    int n = 0;
    for (ObjectId id : doc.isolateLocked())
        if (const Object* o = doc.find(id); o && o->locked) {
            doc.setState(id, o->hidden, false);
            ++n;
        }
    doc.isolateLocked().clear();
    return n;
}

std::pair<int, int> lockSwap(Document& doc)
{
    std::vector<ObjectId> ids;
    for (const Object& o : doc.objects())
        if (!o.hidden) ids.push_back(o.id);
    int unlocked = 0, locked = 0;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        (o->locked ? unlocked : locked) += 1;
        doc.setState(id, o->hidden, !o->locked);
    }
    doc.clearSelection();
    doc.isolateLocked().clear();  // what IsolateLock locked is no longer what is locked
    return {unlocked, locked};
}

std::vector<int> layersOf(const Document& doc, const std::vector<ObjectId>& ids)
{
    std::set<int> layers;
    for (ObjectId id : ids)
        if (const Object* o = doc.find(id)) layers.insert(o->layer);
    return {layers.begin(), layers.end()};
}

int findLayerState(const Document& doc, const std::string& name)
{
    const auto& states = doc.layerStates();
    for (int i = 0; i < int(states.size()); ++i)
        if (lower(states[size_t(i)].name) == lower(name)) return i;
    return -1;
}

bool saveLayerState(Document& doc, const std::string& name, std::string* why)
{
    if (name.empty()) return fail(why, "A layer state needs a name.");
    LayerState s;
    s.name = name;
    for (int i = 0; i < int(doc.layers().size()); ++i)
        s.layers.push_back({layerFullName(doc, i), doc.layers()[size_t(i)].visible, doc.layers()[size_t(i)].locked});
    if (const int at = findLayerState(doc, name); at >= 0) doc.layerStates()[size_t(at)] = std::move(s);
    else doc.layerStates().push_back(std::move(s));
    return true;
}

bool restoreLayerState(Document& doc, const std::string& name, std::string* why)
{
    const int at = findLayerState(doc, name);
    if (at < 0) return fail(why, "No layer state \"" + name + "\".");
    const LayerState state = doc.layerStates()[size_t(at)];
    std::map<std::string, LayerState::Entry> byName;
    for (const auto& e : state.layers) byName[e.layer] = e;
    // What each layer becomes.
    std::vector<Layer> want = doc.layers();
    for (int i = 0; i < int(want.size()); ++i)
        if (auto e = byName.find(layerFullName(doc, i)); e != byName.end()) {
            want[size_t(i)].visible = e->second.visible;
            want[size_t(i)].locked = e->second.locked;
        }
    auto shownIn = [&](int layer) {
        for (int i = layer, guard = 0; validLayer(doc, i) && guard < 1000; i = want[size_t(i)].parent, ++guard)
            if (!want[size_t(i)].visible) return false;
        return true;
    };
    // The current layer must stay on: when the state turns it off, the first layer the state shows becomes current.
    if (!shownIn(doc.currentLayer()))
        for (int i = 0; i < int(want.size()); ++i)
            if (shownIn(i)) {
                doc.setCurrentLayer(i);
                break;
            }
    // Turned on first (parents before sublayers do not matter for on), then off, so the current layer's are never refused.
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < int(want.size()); ++i) {
            Layer l = doc.layers()[size_t(i)];
            if ((pass == 0) != want[size_t(i)].visible) continue;
            l.visible = want[size_t(i)].visible;
            l.locked = want[size_t(i)].locked;
            doc.setLayer(i, l);  // refused only for the current layer when no layer is on in the state
        }
    return true;
}

std::vector<int> layersToDelete(const Document& doc, const std::vector<int>& chosen, std::vector<std::string>* kept)
{
    std::set<int> all;
    for (int c : chosen)
        if (c >= 0 && c < int(doc.layers().size()))
            for (int l : layerAndSublayers(doc, c)) all.insert(l);
    // The current layer and the ones it sits in stay.
    for (int l = doc.currentLayer(); l >= 0 && l < int(doc.layers().size()); l = doc.layers()[size_t(l)].parent)
        if (all.erase(l) && kept)
            kept->push_back(layerFullName(doc, l) + (l == doc.currentLayer() ? ": it is the current layer" : ": the current layer is in it"));
    return {all.begin(), all.end()};
}

int objectsOnLayers(const Document& doc, const std::vector<int>& layers)
{
    int n = 0;
    for (const Object& o : doc.objects())
        if (std::find(layers.begin(), layers.end(), o.layer) != layers.end()) ++n;
    return n;
}

DeletedLayers deleteLayers(Document& doc, const std::vector<int>& chosen, bool withObjects)
{
    DeletedLayers out;
    const std::vector<int> going = layersToDelete(doc, chosen, &out.kept);
    if (withObjects) {
        std::vector<ObjectId> ids;
        for (const Object& o : doc.objects())
            if (std::find(going.begin(), going.end(), o.layer) != going.end()) ids.push_back(o.id);
        for (ObjectId id : ids) doc.remove(id), ++out.objects;
    }
    // By full name (indices move as layers go): each pass deletes one that has no sublayer left.
    std::set<std::string> names;
    for (int l : going) names.insert(layerFullName(doc, l));
    for (bool more = true; more;) {
        more = false;
        for (int i = 0; i < int(doc.layers().size()); ++i) {
            const std::string name = layerFullName(doc, i);
            if (!names.count(name)) continue;
            const bool hasSub = std::any_of(doc.layers().begin(), doc.layers().end(), [&](const Layer& l) { return l.parent == i; });
            if (hasSub) continue;
            names.erase(name);
            std::string why;
            if (doc.deleteLayer(i, &why)) ++out.layers;
            else out.kept.push_back(name + ": " + why);
            more = true;
            break;
        }
    }
    for (const std::string& n : names) out.kept.push_back(n + ": a sublayer of it stays");
    return out;
}

bool deleteLayerState(Document& doc, const std::string& name, std::string* why)
{
    const int at = findLayerState(doc, name);
    if (at < 0) return fail(why, "No layer state \"" + name + "\".");
    doc.layerStates().erase(doc.layerStates().begin() + at);
    return true;
}

bool renameLayerState(Document& doc, const std::string& name, const std::string& to, std::string* why)
{
    const int at = findLayerState(doc, name);
    if (at < 0) return fail(why, "No layer state \"" + name + "\".");
    if (to.empty()) return fail(why, "A layer state needs a name.");
    if (const int other = findLayerState(doc, to); other >= 0 && other != at)
        return fail(why, "There is a layer state \"" + to + "\" already.");
    doc.layerStates()[size_t(at)].name = to;
    return true;
}

std::string encodeLayerStates(const std::vector<LayerState>& states)
{
    // One line per state ("S", name) followed by one per layer ("L", full name, on, locked).
    std::string out = "DNURBS layer states 1\n";
    for (const LayerState& s : states) {
        out += "S\t" + escape(s.name) + "\n";
        for (const auto& e : s.layers)
            out += "L\t" + escape(e.layer) + "\t" + (e.visible ? "1" : "0") + "\t" + (e.locked ? "1" : "0") + "\n";
    }
    return out;
}

std::vector<LayerState> decodeLayerStates(const std::string& text)
{
    std::vector<LayerState> out;
    std::istringstream in(text);
    std::string line;
    if (!std::getline(in, line) || line.rfind("DNURBS layer states", 0) != 0) return out;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto f = fields(line);
        if (f.size() >= 2 && f[0] == "S") out.push_back({f[1], {}});
        else if (f.size() >= 4 && f[0] == "L" && !out.empty()) out.back().layers.push_back({f[1], f[2] == "1", f[3] == "1"});
    }
    return out;
}

}  // namespace dn
