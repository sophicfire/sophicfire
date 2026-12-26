// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/History.h"

#include <algorithm>
#include <map>
#include <set>

#include "core/Document.h"
#include "core/Picking.h"

namespace dn {

namespace {

// DNURBS's application id for its user data (the same as the cage's).
const ON_UUID kDnurbsApp = ON_UuidFromString("6b0f2c71-3c55-4d7e-9a43-1e5d2b8c4a01");

std::string key(const ON_UUID& id)
{
    char buf[40] = {};
    ON_UuidToString(id, buf);
    return buf;
}

// On a child: its history record.
class HistoryData : public ON_UserData {
    ON_OBJECT_DECLARE(HistoryData);

public:
    HistoryData()
    {
        m_userdata_uuid = HistoryData::m_HistoryData_class_rtti.Uuid();
        m_application_uuid = kDnurbsApp;
        m_userdata_copycount = 1;
    }
    HistoryData(const HistoryData& o) : ON_UserData(o), m_record(o.m_record) {}
    HistoryData& operator=(const HistoryData& o)
    {
        if (this != &o) {
            ON_UserData::operator=(o);
            m_record = o.m_record;
        }
        return *this;
    }
    bool GetDescription(ON_wString& d) override
    {
        d = L"Sophicfire construction history";
        return true;
    }
    bool Archive() const override { return true; }
    bool Write(ON_BinaryArchive& a) const override
    {
        if (!a.BeginWrite3dmChunk(TCODE_ANONYMOUS_CHUNK, 1, 0)) return false;
        const HistoryRecord& r = m_record;
        bool ok = a.WriteString(ON_String(r.command.c_str())) && a.WriteUuid(r.run) && a.WriteUuid(r.child) && a.WriteInt(r.slot);
        ok = ok && a.WriteInt(int(r.parents.size()));
        for (const ON_UUID& p : r.parents) ok = ok && a.WriteUuid(p);
        ok = ok && a.WriteInt(int(r.values.size()));
        for (const auto& [k, v] : r.values) ok = ok && a.WriteString(ON_String(k.c_str())) && a.WriteDouble(v);
        ok = ok && a.WriteInt(int(r.points.size()));
        for (const auto& [k, p] : r.points) ok = ok && a.WriteString(ON_String(k.c_str())) && a.WritePoint(p);
        ok = ok && a.WriteInt(int(r.numbers.size()));
        for (double v : r.numbers) ok = ok && a.WriteDouble(v);
        return a.EndWrite3dmChunk() && ok;
    }
    bool Read(ON_BinaryArchive& a) override
    {
        int major = 0, minor = 0;
        if (!a.BeginRead3dmChunk(TCODE_ANONYMOUS_CHUNK, &major, &minor)) return false;
        HistoryRecord r;
        ON_String s;
        int n = 0;
        bool ok = major == 1 && a.ReadString(s) && a.ReadUuid(r.run) && a.ReadUuid(r.child) && a.ReadInt(&r.slot);
        r.command = s.Array() ? s.Array() : "";
        ok = ok && a.ReadInt(&n) && n >= 0 && n < 100000;
        for (int i = 0; ok && i < n; ++i) {
            ON_UUID p;
            ok = a.ReadUuid(p);
            r.parents.push_back(p);
        }
        ok = ok && a.ReadInt(&n) && n >= 0 && n < 100000;
        for (int i = 0; ok && i < n; ++i) {
            double v = 0;
            ok = a.ReadString(s) && a.ReadDouble(&v);
            if (ok) r.values[s.Array() ? s.Array() : ""] = v;
        }
        ok = ok && a.ReadInt(&n) && n >= 0 && n < 100000;
        for (int i = 0; ok && i < n; ++i) {
            ON_3dPoint p;
            ok = a.ReadString(s) && a.ReadPoint(p);
            if (ok) r.points[s.Array() ? s.Array() : ""] = p;
        }
        ok = ok && a.ReadInt(&n) && n >= 0 && n < 10000000;
        for (int i = 0; ok && i < n; ++i) {
            double v = 0;
            ok = a.ReadDouble(&v);
            r.numbers.push_back(v);
        }
        if (ok) m_record = std::move(r);
        return a.EndRead3dmChunk() && ok;
    }
    // Moved with the child on its own: the record stays (the end of the step breaks it).
    bool Transform(const ON_Xform&) override { return true; }

    HistoryRecord m_record;
};

ON_OBJECT_IMPLEMENT(HistoryData, ON_UserData, "9d3b6a24-51e8-4c0f-8a7e-2b4c6d1e3f55");

const HistoryRecord* recordOn(const ON_Geometry& g)
{
    const auto* d = HistoryData::Cast(g.GetUserData(HistoryData::m_HistoryData_class_rtti.Uuid()));
    return d ? &d->m_record : nullptr;
}
void dropRecord(ON_Geometry& g)
{
    if (ON_UserData* ud = g.GetUserData(HistoryData::m_HistoryData_class_rtti.Uuid())) {
        g.DetachUserData(ud);
        delete ud;
    }
}
void setRecord(ON_Geometry& g, const HistoryRecord& r)
{
    dropRecord(g);
    auto* d = new HistoryData;
    d->m_record = r;
    if (!g.AttachUserData(d)) delete d;
}

std::map<std::string, HistoryBuild>& builds()
{
    static std::map<std::string, HistoryBuild> m;
    return m;
}

std::function<void(const std::string&)>& sayFn()
{
    static std::function<void(const std::string&)> f;
    return f;
}
void say(const std::string& s)
{
    if (sayFn()) sayFn()(s);
}
std::function<void()>& settingsChangedFn()
{
    static std::function<void()> f;
    return f;
}

bool g_recordedThisCommand = false;
// Objects changed by history itself during the current step (made again, given or relieved of their records): not
// "changed on their own" at its end.
std::set<ObjectId> g_madeByHistory;

std::string plural(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

// A plain duplicate of the object's geometry.
std::unique_ptr<ON_Geometry> dup(const ON_Geometry& g) { return std::unique_ptr<ON_Geometry>(ON_Geometry::Cast(g.Duplicate())); }

// The child's geometry without its record, stored (by history: not a change on its own).
void strip(Document& doc, const Object& o)
{
    auto g = dup(*o.geometry);
    if (!g) return;
    dropRecord(*g);
    g_madeByHistory.insert(o.id);
    doc.replace(o.id, *g);
}

// The results of command runs, worked out once per pass (all children of a run come from the same parents).
using RunCache = std::map<std::string, std::vector<std::shared_ptr<const ON_Geometry>>>;
using Resolve = std::function<const ON_Geometry*(const ON_UUID&)>;

// The child of record `r` made again from the parents `resolve` gives, carrying the record. Null with `why` when not.
// Card 77J (71F): the model whose children are being made again, while a build runs (historyModel()).
thread_local const Document* g_historyModel = nullptr;

std::unique_ptr<ON_Geometry> makeAgain(const HistoryRecord& r, const Resolve& resolve, double tol, RunCache& cache, std::string& why,
                                       const Document* model = nullptr)
{
    auto b = builds().find(r.command);
    if (b == builds().end()) {
        why = r.command + " cannot make its results again";
        return nullptr;
    }
    const std::string k = key(r.run);
    auto it = cache.find(k);
    if (it == cache.end()) {
        std::vector<const ON_Geometry*> parents;
        for (const ON_UUID& p : r.parents) {
            const ON_Geometry* g = resolve(p);
            if (!g) {
                why = "a parent is gone";
                return nullptr;
            }
            parents.push_back(g);
        }
        std::string reason;
        const Document* was = g_historyModel;
        g_historyModel = model;
        auto made = b->second(r, parents, tol, reason);
        g_historyModel = was;
        std::vector<std::shared_ptr<const ON_Geometry>> keep;
        for (auto& m : made) keep.emplace_back(m.release());
        it = cache.emplace(k, std::move(keep)).first;
        if (!reason.empty()) why = reason;
    }
    if (r.slot < 0 || size_t(r.slot) >= it->second.size() || !it->second[size_t(r.slot)] || !it->second[size_t(r.slot)]->IsValid()) {
        if (why.empty()) why = "the result cannot be made from the parents as they are now";
        return nullptr;
    }
    auto g = dup(*it->second[size_t(r.slot)]);
    if (g) setRecord(*g, r);
    return g;
}

// The children (with their records) whose parents include one of `dirty` (lasting ids), followed on to theirs, in an
// order where every child comes after those of its parents that are among them.
template <class RecordOf>
std::vector<std::pair<ObjectId, HistoryRecord>> affected(const Document& doc, std::set<std::string> dirty, RecordOf recordOf)
{
    std::vector<std::pair<ObjectId, HistoryRecord>> all;  // every child
    for (const Object& o : doc.objects())
        if (const HistoryRecord* r = recordOf(o)) all.push_back({o.id, *r});
    // The closure.
    std::set<ObjectId> in;
    for (bool grew = true; grew;) {
        grew = false;
        for (const auto& [id, r] : all) {
            if (in.count(id)) continue;
            if (std::any_of(r.parents.begin(), r.parents.end(), [&](const ON_UUID& p) { return dirty.count(key(p)) != 0; })) {
                in.insert(id);
                dirty.insert(key(r.child));
                grew = true;
            }
        }
    }
    std::set<std::string> pending;
    for (const auto& [id, r] : all)
        if (in.count(id)) pending.insert(key(r.child));
    std::vector<std::pair<ObjectId, HistoryRecord>> order;
    for (bool moved = true; moved && !pending.empty();) {
        moved = false;
        for (const auto& [id, r] : all) {
            if (!in.count(id) || !pending.count(key(r.child))) continue;
            if (std::any_of(r.parents.begin(), r.parents.end(), [&](const ON_UUID& p) { return pending.count(key(p)) != 0; }))
                continue;
            order.push_back({id, r});
            pending.erase(key(r.child));
            moved = true;
        }
    }
    return order;
}

}  // namespace

HistorySettings& historySettings()
{
    static HistorySettings s;
    return s;
}

bool historyRecording() { return historySettings().record || historySettings().always; }

void historyCommandEnded()
{
    if (g_recordedThisCommand && historySettings().record && !historySettings().always) {
        historySettings().record = false;
        historySettingsChanged();
    }
    g_recordedThisCommand = false;
}

void setHistorySettingsChanged(std::function<void()> cb) { settingsChangedFn() = std::move(cb); }
void historySettingsChanged()
{
    if (settingsChangedFn()) settingsChangedFn()();
}

const Document* historyModel() { return g_historyModel; }

bool registerHistoryBuild(const char* command, HistoryBuild build) { return builds().emplace(command, std::move(build)).second; }
bool canRecordHistory(const std::string& command) { return builds().count(command) != 0; }
std::vector<std::string> historyCommands()
{
    std::vector<std::string> out;
    for (const auto& [name, b] : builds()) out.push_back(name);
    return out;
}

void setHistoryMessages(std::function<void(const std::string&)> f) { sayFn() = std::move(f); }

int recordHistory(Document& doc, const std::vector<ObjectId>& made, const std::vector<ObjectId>& parents, HistoryRecord record, bool always)
{
    if ((!always && !historyRecording()) || made.empty()) return 0;
    record.parents.clear();
    for (ObjectId p : parents) {
        if (std::find(made.begin(), made.end(), p) != made.end()) return 0;  // made in place of its input: no history
        const Object* o = doc.find(p);
        if (!o || ON_UuidIsNil(o->uuid)) return 0;
        record.parents.push_back(o->uuid);
    }
    record.run = ON_CreateId();
    int n = 0;
    for (size_t i = 0; i < made.size(); ++i) {
        const Object* o = made[i] ? doc.find(made[i]) : nullptr;
        if (!o || !o->geometry) continue;
        auto g = dup(*o->geometry);
        if (!g) continue;
        record.child = o->uuid;
        record.slot = int(i);
        setRecord(*g, record);
        g_madeByHistory.insert(o->id);
        if (doc.replace(o->id, *g)) ++n;
    }
    if (n && historyRecording()) g_recordedThisCommand = true;  // card 71F: recorded `always` does not use up the button
    return n;
}

const HistoryRecord* historyOf(const Object& o)
{
    const HistoryRecord* r = o.geometry ? recordOn(*o.geometry) : nullptr;
    return r && r->child == o.uuid && !ON_UuidIsNil(o.uuid) ? r : nullptr;
}

bool hasHistory(const Object& o) { return historyOf(o) != nullptr; }

bool isHistoryParent(const Document& doc, const Object& o)
{
    if (ON_UuidIsNil(o.uuid)) return false;
    for (const Object& c : doc.objects())
        if (const HistoryRecord* r = historyOf(c))
            if (std::find(r->parents.begin(), r->parents.end(), o.uuid) != r->parents.end()) return true;
    return false;
}

std::vector<ObjectId> objectsWithHistory(const Document& doc)
{
    std::vector<ObjectId> out;
    for (const Object& o : doc.objects())
        if (hasHistory(o) && doc.isSelectable(o)) out.push_back(o.id);
    return out;
}

std::vector<ObjectId> childrenOf(const Document& doc, const std::vector<ObjectId>& ids)
{
    std::set<std::string> of;
    for (ObjectId id : ids)
        if (const Object* o = doc.find(id)) of.insert(key(o->uuid));
    std::vector<ObjectId> out;
    for (const Object& o : doc.objects())
        if (const HistoryRecord* r = historyOf(o))
            if (doc.isSelectable(o) && std::any_of(r->parents.begin(), r->parents.end(), [&](const ON_UUID& p) { return of.count(key(p)) != 0; }))
                out.push_back(o.id);
    return out;
}

std::vector<ObjectId> parentsOf(const Document& doc, const std::vector<ObjectId>& ids)
{
    std::set<std::string> want;
    for (ObjectId id : ids)
        if (const Object* o = doc.find(id))
            if (const HistoryRecord* r = historyOf(*o))
                for (const ON_UUID& p : r->parents) want.insert(key(p));
    std::vector<ObjectId> out;
    for (const Object& o : doc.objects())
        if (want.count(key(o.uuid)) && doc.isSelectable(o)) out.push_back(o.id);
    return out;
}

int purgeHistory(Document& doc, const std::vector<ObjectId>& ids)
{
    std::set<std::string> of;
    std::vector<ObjectId> targets;
    for (ObjectId id : ids)
        if (const Object* o = doc.find(id)) {
            of.insert(key(o->uuid));
            if (hasHistory(*o)) targets.push_back(id);
        }
    for (const Object& o : doc.objects())
        if (const HistoryRecord* r = historyOf(o))
            if (std::any_of(r->parents.begin(), r->parents.end(), [&](const ON_UUID& p) { return of.count(key(p)) != 0; }) &&
                std::find(targets.begin(), targets.end(), o.id) == targets.end())
                targets.push_back(o.id);
    int n = 0;
    for (ObjectId id : targets)
        if (const Object* o = doc.find(id)) {
            strip(doc, *o);
            ++n;
        }
    return n;
}

int updateHistory(Document& doc, const std::vector<ObjectId>& ids, std::string* why)
{
    RunCache cache;
    const Resolve resolve = [&](const ON_UUID& u) -> const ON_Geometry* {
        const Object* o = doc.findUuid(u);
        return o ? o->geometry.get() : nullptr;
    };
    int n = 0;
    for (ObjectId id : ids) {
        const Object* o = doc.find(id);
        const HistoryRecord* r = o ? historyOf(*o) : nullptr;
        if (!r) continue;
        const HistoryRecord rec = *r;
        std::string reason;
        auto g = makeAgain(rec, resolve, doc.absoluteTolerance(), cache, reason, &doc);
        if (!g) {
            if (why) *why = objectLabel(doc, id) + ": " + reason;
            continue;
        }
        g_madeByHistory.insert(id);
        if (doc.replace(id, *g)) ++n;
    }
    return n;
}

int setHistoryValue(Document& doc, ObjectId id, const std::string& key, double value, std::string* why)
{
    const Object* o = doc.find(id);
    const HistoryRecord* r = o ? historyOf(*o) : nullptr;
    if (!r) {
        if (why) *why = o ? "object " + std::to_string(id) + " has no construction history (get_object's made_by says how it was made)"
                          : "no object with id " + std::to_string(id);
        return 0;
    }
    if (!r->values.count(key)) {
        std::string keys;
        for (const auto& [k, v] : r->values) keys += (keys.empty() ? "" : ", ") + k;
        if (why) *why = "its history (" + r->command + ") has no value '" + key + "'" + (keys.empty() ? std::string(" (it has none)") : " (it has: " + keys + ")");
        return 0;
    }
    const ON_UUID run = r->run;
    const Resolve resolve = [&](const ON_UUID& u) -> const ON_Geometry* {
        const Object* p = doc.findUuid(u);
        return p ? p->geometry.get() : nullptr;
    };
    std::vector<std::pair<ObjectId, HistoryRecord>> runs;  // every child of the same run
    for (const Object& c : doc.objects())
        if (const HistoryRecord* cr = historyOf(c); cr && cr->run == run) runs.emplace_back(c.id, *cr);
    RunCache cache;
    int n = 0;
    for (auto& [cid, rec] : runs) {
        rec.values[key] = value;
        std::string reason;
        auto g = makeAgain(rec, resolve, doc.absoluteTolerance(), cache, reason, &doc);
        if (!g) {
            if (why) *why = objectLabel(doc, cid) + ": " + (reason.empty() ? std::string("could not be made with that value") : reason);
            continue;
        }
        g_madeByHistory.insert(cid);
        if (doc.replace(cid, *g)) ++n;
    }
    return n;
}

int editHistory(Document& doc, ObjectId id, const std::function<bool(HistoryRecord&, std::string&)>& change, std::string* why)
{
    const Object* o = doc.find(id);
    const HistoryRecord* r = o ? historyOf(*o) : nullptr;
    if (!r) {
        if (why) *why = o ? "object " + std::to_string(id) + " has no construction history (get_object's made_by says how it was made)"
                          : "no object with id " + std::to_string(id);
        return 0;
    }
    const ON_UUID run = r->run;
    const Resolve resolve = [&](const ON_UUID& u) -> const ON_Geometry* {
        const Object* p = doc.findUuid(u);
        return p ? p->geometry.get() : nullptr;
    };
    std::vector<std::pair<ObjectId, HistoryRecord>> runs;  // every child of the same run
    for (const Object& c : doc.objects())
        if (const HistoryRecord* cr = historyOf(c); cr && cr->run == run) runs.emplace_back(c.id, *cr);
    for (auto& [cid, rec] : runs) {
        std::string reason;
        if (!change(rec, reason)) {
            if (why) *why = reason.empty() ? std::string("the value was refused") : reason;
            return 0;
        }
    }
    RunCache cache;
    int n = 0;
    for (auto& [cid, rec] : runs) {
        std::string reason;
        auto g = makeAgain(rec, resolve, doc.absoluteTolerance(), cache, reason, &doc);
        if (!g) {
            if (why) *why = objectLabel(doc, cid) + ": " + (reason.empty() ? std::string("could not be made with that value") : reason);
            continue;
        }
        g_madeByHistory.insert(cid);
        if (doc.replace(cid, *g)) ++n;
    }
    return n;
}

bool carryHistory(ON_Geometry& to, const ON_Geometry& from, const std::map<std::string, double>& values)
{
    const HistoryRecord* r = recordOn(from);
    if (!r) return false;
    HistoryRecord copy = *r;
    for (const auto& [k, v] : values) copy.values[k] = v;
    setRecord(to, copy);
    return true;
}

std::vector<std::pair<ObjectId, std::shared_ptr<const ON_Geometry>>> historyFollowing(
    const Document& doc, const std::map<ObjectId, std::shared_ptr<const ON_Geometry>>& changed)
{
    std::vector<std::pair<ObjectId, std::shared_ptr<const ON_Geometry>>> out;
    if (!historySettings().update || changed.empty()) return out;
    std::map<std::string, std::shared_ptr<const ON_Geometry>> now;  // by lasting id
    std::set<std::string> dirty;
    for (const auto& [id, g] : changed)
        if (const Object* o = doc.find(id); o && g) {
            now[key(o->uuid)] = g;
            dirty.insert(key(o->uuid));
        }
    const auto order = affected(doc, dirty, [](const Object& o) { return historyOf(o); });
    if (order.empty()) return out;
    RunCache cache;
    const Resolve resolve = [&](const ON_UUID& u) -> const ON_Geometry* {
        if (auto it = now.find(key(u)); it != now.end()) return it->second.get();
        const Object* o = doc.findUuid(u);
        return o ? o->geometry.get() : nullptr;
    };
    for (const auto& [id, r] : order) {
        std::string why;
        // A run's results again for each wave: the cache holds what came from the parents as they were in this pass.
        auto g = makeAgain(r, resolve, doc.absoluteTolerance(), cache, why, &doc);
        if (!g) continue;
        std::shared_ptr<const ON_Geometry> sg(g.release());
        now[key(r.child)] = sg;
        if (doc.isVisible(*doc.find(id))) out.push_back({id, sg});
    }
    return out;
}

bool HistoryThrottle::due(double nowMs) const
{
    if (m_took < 20) return true;  // quick enough to follow every move
    return nowMs - m_last >= 100;  // at most ten times a second
}

void historyStepCancelled() { g_madeByHistory.clear(); }

namespace {
std::multimap<StepPass, StepEndHook>& stepEndHooks()
{
    static std::multimap<StepPass, StepEndHook> hooks;
    return hooks;
}
}  // namespace

bool addStepEndHook(StepEndHook hook, StepPass pass)
{
    stepEndHooks().emplace(pass, std::move(hook));
    return true;
}

void runStepEndHooks(Document& doc)
{
    for (const auto& [pass, h] : stepEndHooks()) h(doc);
    g_madeByHistory.clear();  // card 50B: what a hook kept (historyKeep) was for this step only
}

namespace {
std::vector<StepEndHook>& undoRedoHooks()
{
    static std::vector<StepEndHook> hooks;
    return hooks;
}
}  // namespace

bool addUndoRedoHook(StepEndHook hook)
{
    undoRedoHooks().push_back(std::move(hook));
    return true;
}

void runUndoRedoHooks(Document& doc)
{
    for (const auto& h : undoRedoHooks()) h(doc);
}

void historyKeep(ObjectId id) { g_madeByHistory.insert(id); }

std::function<bool(const ON_Geometry&)>& keepTestFn()
{
    static std::function<bool(const ON_Geometry&)> f;
    return f;
}

void setHistoryKeepTest(std::function<bool(const ON_Geometry&)> test) { keepTestFn() = std::move(test); }

void stepMessage(const std::string& line) { say(line); }

void historyStepEnd(Document& doc, const std::vector<HistoryStepChange>& changes)
{
    const HistorySettings& s = historySettings();
    const std::set<ObjectId> byHistory = std::move(g_madeByHistory);
    g_madeByHistory.clear();
    if (changes.empty()) return;
    std::set<std::string> changed, removed;
    for (const HistoryStepChange& c : changes)
        (c.removed ? removed : changed).insert(key(c.uuid));
    // Children changed in the step whose records the change took away (a command that made them anew), to make again
    // from their parents when a parent changed too.
    std::map<ObjectId, HistoryRecord> lost;
    size_t broken = 0, kept = 0;
    std::set<std::string> restored;
    for (const HistoryStepChange& c : changes) {
        if (c.removed || byHistory.count(c.id) || !c.before) continue;
        const Object* o = doc.find(c.id);
        const HistoryRecord* was = recordOn(*c.before);
        if (!o || !was || was->child != o->uuid) continue;  // was not a child
        const bool parentChanged =
            std::any_of(was->parents.begin(), was->parents.end(), [&](const ON_UUID& p) { return changed.count(key(p)) != 0; });
        if (parentChanged && s.update) {
            if (!historyOf(*o)) lost[c.id] = *was;  // made again below
            continue;
        }
        if (s.lock) {
            // Locked: it cannot change on its own; put back as it was.
            g_madeByHistory.insert(c.id);
            doc.replace(c.id, *c.before);
            restored.insert(key(c.uuid));
            ++kept;
            continue;
        }
        // Card 50B: changed by DNURBS itself for it (a host's openings cut again into its form): kept.
        if (const auto& keep = keepTestFn(); keep && keep(*o->geometry)) continue;
        // Changed on its own: its history is broken.
        if (historyOf(*o)) strip(doc, *o);
        ++broken;
    }
    // Children whose parent was deleted in this step: their history is broken; the geometry stays.
    if (!removed.empty()) {
        std::vector<ObjectId> orphans;
        for (const Object& o : doc.objects())
            if (const HistoryRecord* r = historyOf(o))
                if (std::any_of(r->parents.begin(), r->parents.end(), [&](const ON_UUID& p) { return removed.count(key(p)) != 0; }))
                    orphans.push_back(o.id);
        for (ObjectId id : orphans)
            if (const Object* o = doc.find(id)) {
                strip(doc, *o);
                ++broken;
            }
    }
    // The children of what changed follow it.
    size_t failed = 0;
    std::string firstWhy;
    if (s.update) {
        std::set<std::string> dirty;
        for (const std::string& k : changed)
            if (!restored.count(k)) dirty.insert(k);
        const auto order = affected(doc, dirty, [&](const Object& o) -> const HistoryRecord* {
            if (auto it = lost.find(o.id); it != lost.end()) return &it->second;
            return historyOf(o);
        });
        RunCache cache;
        const Resolve resolve = [&](const ON_UUID& u) -> const ON_Geometry* {
            const Object* o = doc.findUuid(u);
            return o ? o->geometry.get() : nullptr;
        };
        for (const auto& [id, r] : order) {
            std::string why;
            auto g = makeAgain(r, resolve, doc.absoluteTolerance(), cache, why, &doc);
            if (!g) {
                // Kept as it was, history and all: it follows again once its parents allow it.
                ++failed;
                if (firstWhy.empty()) firstWhy = objectLabel(doc, id) + " (" + why + ")";
                continue;
            }
            g_madeByHistory.insert(id);
            doc.replace(id, *g);
        }
    }
    g_madeByHistory.clear();
    if (broken && s.brokenWarning)
        say("History broken on " + plural(broken, "object", "objects") + ": it no longer follows its parents.");
    if (kept) say(plural(kept, "child", "children") + " kept as made: history is locked (History Lock=Yes).");
    if (failed)
        say("History: " + plural(failed, "object", "objects") + " could not be made again and kept as before: " + firstWhy + ".");
}

}  // namespace dn
