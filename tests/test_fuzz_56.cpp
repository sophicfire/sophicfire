// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 56C (docs/commands/batch56_plan.md "56C"): every registered command and every node kind driven with random and
// edge inputs, each under a time and memory cap: no crash, no hang, and undo brings the model back.
//
// The work runs in child processes of this same test program (a crash or a hang there ends that child, not the run):
//
//   dnurbs_tests fuzz56_commands     the commands: a few sequences each (empty, huge, NaN, wrong kinds, options, Escape
//                                    part way, previews at odd points), then undo everything and redo it
//   dnurbs_tests fuzz56_nodes        the node kinds (command nodes too): each input given odd values, run under a limit
//
// The parent splits the list among a few children (HOME and the working folder a scratch folder, so nothing the user
// keeps is read or written), reads what each says, and starts a new child after the one that crashed or hung. What a
// child says, one line each, flushed:  BEGIN i name / END i name / BAD i name why / (then it may die).
//
// DNURBS_FUZZ56_ROUNDS=n (default 2) sequences per command and value sets per node; DNURBS_FUZZ56_SEED=s (default 56);
// DNURBS_FUZZ56_ONLY=name runs one command or kind (to repeat a finding); DNURBS_FUZZ56_JOBS=n children at once;
// DNURBS_FUZZ56_REPORT=file writes every finding there. A finding fails the test unless it is in the known list below
// (bigger problems listed in the plan, not fixed by 56C).
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <mach-o/dyld.h>
#include <sys/wait.h>
#include <unistd.h>

#include <opennurbs.h>

#include "core/Command.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Interrupt.h"
#include "core/nodes/CommandNodes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Limits.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeGraph.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"
#include "timing.h"

namespace fs = std::filesystem;
using namespace dn::nodes;

namespace {

std::string envOr(const char* name, const std::string& fallback)
{
    const char* v = std::getenv(name);
    return v && *v ? std::string(v) : fallback;
}

// ------------------------------------------------------------------------------------------------ the watchdog
// One per child: the current item must end before its deadline and the process stay under the memory cap; else the
// child says HANG or MEM for it and ends at once (the parent goes on after it).
struct Watchdog {
    std::atomic<long long> deadlineMs{0};  // 0: nothing running
    std::atomic<int> index{-1};
    std::string name;
    std::mutex nameLock;
    double memCapMB = 4096;
    std::thread thread;
    std::atomic<bool> stop{false};

    static long long nowMs()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    void start()
    {
        thread = std::thread([this] {
            while (!stop) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                const long long d = deadlineMs;
                if (!d) continue;
                const char* why = nullptr;
                if (nowMs() > d) why = "HANG";
                else if (dn::processMemoryMB() > memCapMB) why = "MEM";
                if (!why) continue;
                std::lock_guard<std::mutex> l(nameLock);
                std::printf("BAD %d %s %s\n", index.load(), name.c_str(), why);
                std::fflush(stdout);
                std::_Exit(3);
            }
        });
    }
    void arm(int i, const std::string& n, double seconds)
    {
        {
            std::lock_guard<std::mutex> l(nameLock);
            name = n;
        }
        index = i;
        deadlineMs = nowMs() + (long long)(seconds * 1000);
    }
    void disarm() { deadlineMs = 0; }
    ~Watchdog()
    {
        stop = true;
        if (thread.joinable()) thread.join();
    }
};

// ------------------------------------------------------------------------------------------------ commands
// The model each sequence starts from: a line, a closed circle, a planar surface, a box, a mesh, a point, a text-free
// polyline. Some sequences start with all of it selected, some with one, some with nothing.
std::vector<dn::ObjectId> fillModel(dn::Document& doc)
{
    std::vector<dn::ObjectId> ids;
    ids.push_back(doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0))));
    ON_Circle c(ON_Plane::World_xy, ON_3dPoint(20, 0, 0), 4);
    ids.push_back(doc.add(ON_ArcCurve(c)));
    ON_PlaneSurface ps(ON_Plane::World_xy);
    ps.SetExtents(0, ON_Interval(0, 10));
    ps.SetExtents(1, ON_Interval(10, 20));
    ids.push_back(doc.add(ps));
    ON_3dPoint corners[8] = {ON_3dPoint(30, 0, 0), ON_3dPoint(40, 0, 0), ON_3dPoint(40, 10, 0), ON_3dPoint(30, 10, 0), ON_3dPoint(30, 0, 10), ON_3dPoint(40, 0, 10), ON_3dPoint(40, 10, 10), ON_3dPoint(30, 10, 10)};
    if (ON_Brep* box = ON_BrepBox(corners)) {
        ids.push_back(doc.add(*box));
        delete box;
    }
    ON_Mesh m(2, 4, false, false);
    m.m_V.Append(ON_3fPoint(0, 30, 0));
    m.m_V.Append(ON_3fPoint(10, 30, 0));
    m.m_V.Append(ON_3fPoint(10, 40, 0));
    m.m_V.Append(ON_3fPoint(0, 40, 2));
    m.SetTriangle(0, 0, 1, 2);
    m.SetTriangle(1, 0, 2, 3);
    m.ComputeVertexNormals();
    ids.push_back(doc.add(m));
    ids.push_back(doc.add(ON_Point(ON_3dPoint(5, 5, 5))));
    ON_Polyline pl;
    pl.Append(ON_3dPoint(0, 50, 0));
    pl.Append(ON_3dPoint(10, 50, 0));
    pl.Append(ON_3dPoint(10, 60, 0));
    ids.push_back(doc.add(ON_PolylineCurve(pl)));
    return ids;
}

std::set<dn::ObjectId> idsOf(const dn::Document& doc)
{
    std::set<dn::ObjectId> s;
    for (const dn::Object& o : doc.objects()) s.insert(o.id);
    return s;
}

const char* const kOddTexts[] = {"0", "-1", "1", "1e300", "-1e300", "1e-300", "nan", "inf", "-inf", "", " ", "abc", "1,2", "1,2,3",
                                 "nan,nan,nan", "1e308,0,0", "999999999", "-0", "0,0,0", "Yes", "No", "=", "Undo", "\xe4\xb8\xad"};

ON_3dPoint randomPoint(std::mt19937& rng)
{
    std::uniform_int_distribution<int> pick(0, 9);
    std::uniform_real_distribution<double> u(-20, 70);
    switch (pick(rng)) {
        case 0: return ON_3dPoint(std::numeric_limits<double>::quiet_NaN(), 0, 0);
        case 1: return ON_3dPoint(1e12, -1e12, 0);
        case 2: return ON_3dPoint(0, 0, 0);
        case 3: return ON_3dPoint(5, 5, 5);  // the point object, the box's inside
        default: return ON_3dPoint(u(rng), u(rng), pick(rng) < 7 ? 0 : u(rng));
    }
}

struct CommandOutcome {
    std::string bad;  // empty: fine
    int inputs = 0;
};

// One sequence of inputs to one command, then Escape, then undo all of it and redo it.
CommandOutcome fuzzCommandOnce(const std::string& name, std::mt19937& rng)
{
    CommandOutcome out;
    dn::Document doc;
    const std::vector<dn::ObjectId> ids = fillModel(doc);
    const std::set<dn::ObjectId> before = idsOf(doc);
    const size_t undo0 = doc.undoCount();
    std::uniform_int_distribution<int> d100(0, 99);
    const int sel = d100(rng);
    if (sel < 35) {
        for (dn::ObjectId id : ids) doc.select(id);
    } else if (sel < 75) {
        doc.select(ids[size_t(d100(rng)) % ids.size()]);
    }
    dn::CommandRunner run(doc);
    // DNURBS_FUZZ56_TRACE=1: each input on stderr, to repeat a finding by hand.
    static const bool trace = std::getenv("DNURBS_FUZZ56_TRACE") != nullptr;
    if (trace) std::fprintf(stderr, "-- %s, selection draw %d\n", name.c_str(), sel);
    run.typed(name);
    const int steps = 2 + d100(rng) % 12;
    for (int s = 0; s < steps && run.active(); ++s) {
        ++out.inputs;
        const int k = d100(rng);
        const dn::Prompt& p = run.prompt();
        if (trace) std::fprintf(stderr, "   prompt \"%s\", input kind %d\n", p.text.c_str(), k);
        if (k < 6) {
            run.escapeKey();
            break;
        }
        if (k < 18) run.input(dn::Input::enter());
        else if (k < 34) run.input(dn::Input::picked(randomPoint(rng)));
        else if (k < 48) run.typed(kOddTexts[size_t(d100(rng)) % (sizeof kOddTexts / sizeof *kOddTexts)]);
        else if (k < 62 && !p.options.empty()) {
            const size_t i = size_t(d100(rng)) % p.options.size();
            if (d100(rng) < 60) run.chooseOption(i);
            else run.typed(p.options[i].name + "=" + kOddTexts[size_t(d100(rng)) % (sizeof kOddTexts / sizeof *kOddTexts)]);
        } else if (k < 72) {
            const dn::ObjectId id = d100(rng) < 85 ? ids[size_t(d100(rng)) % ids.size()] : dn::ObjectId(987654321);
            run.input(dn::Input::pickedCurve(id, randomPoint(rng)));
        } else if (k < 80) {
            const dn::ObjectId id = ids[size_t(d100(rng)) % ids.size()];
            const int part = d100(rng) < 80 ? d100(rng) % 8 : 100000;
            run.input(d100(rng) < 50 ? dn::Input::pickedEdge(id, part, randomPoint(rng)) : dn::Input::pickedFace(id, part, randomPoint(rng)));
        } else if (k < 90) {
            (void)run.preview(randomPoint(rng));
            run.poll();
        } else {
            run.input(dn::Input::picked(ON_3dPoint(d100(rng) * 0.5, d100(rng) * 0.5, 0)));
        }
    }
    for (int i = 0; i < 3 && run.active(); ++i) run.escapeKey();
    if (run.active()) return out.bad = "does not stop on Escape", out;
    if (doc.undoCount() < undo0) return out;  // the undo history was cleared (a reset): nothing to compare
    const std::set<dn::ObjectId> after = idsOf(doc);
    const size_t made = doc.undoCount() - undo0;
    if (doc.undoStepsDropped()) return out;  // past the cap: not all of it can come back
    for (size_t i = 0; i < made; ++i)
        if (!doc.undo()) break;
    if (idsOf(doc) != before) {
        std::ostringstream w;
        w << "undo: " << idsOf(doc).size() << " objects, not the " << before.size() << " before";
        return out.bad = w.str(), out;
    }
    for (size_t i = 0; i < made; ++i)
        if (!doc.redo()) break;
    if (idsOf(doc) != after) {
        std::ostringstream w;
        w << "redo: " << idsOf(doc).size() << " objects, not the " << after.size() << " after";
        return out.bad = w.str(), out;
    }
    return out;
}

// ------------------------------------------------------------------------------------------------ node kinds
Data oddData(std::mt19937& rng, Type want)
{
    std::uniform_int_distribution<int> d(0, 17);
    const double nan = std::numeric_limits<double>::quiet_NaN();
    switch (d(rng)) {
        case 0: return {Value::number(nan)};
        case 1: return {Value::number(std::numeric_limits<double>::infinity())};
        case 2: return {Value::number(-1e300)};
        case 3: return {};
        case 4: return {Value{}};
        case 5: return {Value::integer(1LL << 40)};
        case 6: return {Value::point(ON_3dPoint(1e300, -1e300, 0))};
        case 7: return {Value::integer(0)};
        case 8: return {Value::number(-3)};
        case 9: return {Value::text("abc")};
        case 10: return {Value::point(ON_3dPoint(nan, 0, 0))};
        case 11: {
            Data many;
            for (int i = 0; i < 3000; ++i) many.push_back(Value::number(i * 0.37));
            return many;
        }
        case 12: return {Value::geometry(std::make_shared<ON_LineCurve>(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 0, 0)))};  // zero length
        case 13: {
            ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0), ON_3dPoint(0, 1, 0), ON_3dPoint(0, 0, 1), ON_3dPoint(1, 0, 1), ON_3dPoint(1, 1, 1), ON_3dPoint(0, 1, 1)};
            std::shared_ptr<ON_Geometry> b(ON_BrepBox(c));
            return {Value::geometry(b)};
        }
        case 14: return {Value::geometry(std::make_shared<ON_ArcCurve>(ON_Circle(ON_Plane::World_xy, 5)))};
        case 15: return {Value::plane(ON_Plane::World_xy), Value::number(nan), Value::boolean(true)};
        case 16: return {Value::vector(ON_3dVector(0, 0, 0))};
        default: {
            (void)want;
            return {Value::colour(ON_Color(255, 0, 0)), Value::text("")};
        }
    }
}

std::string fuzzKindOnce(const NodeKind& kind, std::mt19937& rng, dn::Document& model)
{
    Graph g;
    const NodeId id = g.add(kind.key);
    if (!id) return {};
    for (const Port& in : kind.inputs)
        if (rng() % 3) g.setValue(id, in.name, oddData(rng, in.type));
    const size_t objects0 = model.objects().size(), undo0 = model.undoCount();
    EvalContext ctx;
    ctx.model = &model;
    {
        Evaluator ev(g);
        ev.runAll(ctx);
    }
    if (model.objects().size() != objects0 || model.undoCount() != undo0) return "changed the model while computing";
    Graph back;
    std::string why;
    if (!readGraph(writeGraph(g), back, &why)) return "its graph does not read back: " + why;
    return {};
}

// ------------------------------------------------------------------------------------------------ the child
void child(const std::string& what, const std::string& spec)
{
    int from = 0, to = -1;
    unsigned seed = 56;
    int rounds = 2;
    std::sscanf(spec.c_str(), "%d:%d:%u:%d", &from, &to, &seed, &rounds);
    Watchdog dog;
    dog.memCapMB = std::atof(envOr("DNURBS_FUZZ56_MEM_MB", "4096").c_str());
    dog.start();
    const double cap = testing::loadScaled(std::atof(envOr("DNURBS_FUZZ56_SECONDS", "30").c_str()));
    if (what == "commands") {
        std::vector<std::string> names = dn::implementedCommands();
        std::sort(names.begin(), names.end());
        for (int i = from; i < to && i < int(names.size()); ++i) {
            std::printf("BEGIN %d %s\n", i, names[size_t(i)].c_str());
            std::fflush(stdout);
            std::mt19937 rng(seed * 7919u + unsigned(i));
            dog.arm(i, names[size_t(i)], cap * rounds);
            for (int r = 0; r < rounds; ++r) {
                const CommandOutcome o = fuzzCommandOnce(names[size_t(i)], rng);
                if (!o.bad.empty()) {
                    std::printf("BAD %d %s %s (round %d)\n", i, names[size_t(i)].c_str(), o.bad.c_str(), r);
                    break;
                }
            }
            dog.disarm();
            std::printf("END %d %s\n", i, names[size_t(i)].c_str());
            std::fflush(stdout);
        }
    } else {
        registerCommandNodes(readRegistry([] {
            std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/registry/commands.json");
            std::stringstream s;
            s << f.rdbuf();
            return s.str();
        }()));
        RunLimits l = runLimits();
        l.seconds = 3;
        l.memoryMB = 3000;
        setRunLimits(l);
        std::vector<std::string> keys;
        for (const NodeKind& k : nodeKinds()) keys.push_back(k.key);
        std::sort(keys.begin(), keys.end());
        dn::Document model;
        fillModel(model);
        for (int i = from; i < to && i < int(keys.size()); ++i) {
            const NodeKind* k = findKind(keys[size_t(i)]);
            if (!k) continue;
            std::printf("BEGIN %d %s\n", i, k->key.c_str());
            std::fflush(stdout);
            std::mt19937 rng(seed * 104729u + unsigned(i));
            dog.arm(i, k->key, cap * rounds);
            for (int r = 0; r < rounds; ++r) {
                const std::string bad = fuzzKindOnce(*k, rng, model);
                if (!bad.empty()) {
                    std::printf("BAD %d %s %s (round %d)\n", i, k->key.c_str(), bad.c_str(), r);
                    break;
                }
            }
            dog.disarm();
            std::printf("END %d %s\n", i, k->key.c_str());
            std::fflush(stdout);
        }
    }
}

// ------------------------------------------------------------------------------------------------ the parent
std::string selfPath()
{
    char buf[4096];
    uint32_t n = sizeof buf;
    if (_NSGetExecutablePath(buf, &n) != 0) return {};
    std::error_code ec;
    return fs::canonical(buf, ec).string();
}

struct Finding {
    int index = -1;
    std::string name, why;
};

struct Summary {
    int done = 0;
    int children = 0;
    std::vector<Finding> findings;
};

// Runs [from, to) in children until every item has been tried; a child that dies takes its last BEGIN item with it (a
// crash: "CRASH signal n"), the next child starts after it.
void runRange(const std::string& what, int from, int to, unsigned seed, int rounds, const std::string& scratch, Summary& sum, std::mutex& lock)
{
    const std::string exe = selfPath();
    int next = from;
    while (next < to) {
        std::ostringstream cmd;
        cmd << "cd '" << scratch << "' && HOME='" << scratch << "' DNURBS_FUZZ56_CHILD=" << what << ":" << next << ":" << to << ":" << seed << ":"
            << rounds << " '" << exe << "' fuzz56_child" << (std::getenv("DNURBS_FUZZ56_TRACE") ? " 1>&1" : " 2>/dev/null");
        FILE* p = ::popen(cmd.str().c_str(), "r");
        if (!p) return;
        int current = -1, ended = next - 1;
        std::string currentName;
        std::vector<Finding> mine;
        char line[4096];
        while (std::fgets(line, sizeof line, p)) {
            std::string s(line);
            if (!s.empty() && s.back() == '\n') s.pop_back();
            int i = -1;
            char name[1024] = {0};
            if (std::sscanf(s.c_str(), "BEGIN %d %1023s", &i, name) == 2) current = i, currentName = name;
            else if (std::sscanf(s.c_str(), "END %d %1023s", &i, name) == 2) ended = i, current = -1;
            else if (std::sscanf(s.c_str(), "BAD %d %1023s", &i, name) == 2) {
                const size_t at = s.find(name) + std::strlen(name);
                mine.push_back({i, name, at < s.size() ? s.substr(at + 1) : std::string()});
            }
        }
        const int status = ::pclose(p);
        int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        // popen runs a shell: a child killed by a signal comes back as 128 + the signal.
        if (current >= 0) {
            bool said = false;
            for (const Finding& f : mine) said = said || f.index == current;
            if (!said) mine.push_back({current, currentName, code > 128 ? "CRASH signal " + std::to_string(code - 128) : "ended (" + std::to_string(code) + ")"});
            next = current + 1;
        } else if (ended + 1 > next) next = ended + 1;
        else next = to;  // said nothing: do not loop
        std::lock_guard<std::mutex> l(lock);
        ++sum.children;
        for (Finding& f : mine) sum.findings.push_back(std::move(f));
    }
}

Summary runAll(const std::string& what, int count, const std::string& scratch)
{
    const unsigned seed = unsigned(std::atoi(envOr("DNURBS_FUZZ56_SEED", "56").c_str()));
    const int rounds = std::max(1, std::atoi(envOr("DNURBS_FUZZ56_ROUNDS", "2").c_str()));
    const int jobs = std::clamp(std::atoi(envOr("DNURBS_FUZZ56_JOBS", std::to_string(std::max(2u, std::thread::hardware_concurrency() / 3))).c_str()), 1, 16);
    Summary sum;
    std::mutex lock;
    std::vector<std::thread> threads;
    const int per = (count + jobs - 1) / jobs;
    for (int j = 0; j < jobs; ++j) {
        const int from = j * per, to = std::min(count, from + per);
        if (from >= to) continue;
        threads.emplace_back([&, from, to] { runRange(what, from, to, seed, rounds, scratch, sum, lock); });
    }
    for (std::thread& t : threads) t.join();
    sum.done = count;
    return sum;
}

// Findings 56C left for later (bigger than a small fix; each in the plan's "没做的" list). The test fails on any other.
const std::set<std::string>& knownCommandFindings()
{
    static const std::set<std::string> k = {};
    return k;
}
const std::set<std::string>& knownNodeFindings()
{
    static const std::set<std::string> k = {};
    return k;
}

void report(const char* what, const Summary& s, const std::set<std::string>& known, int& unknown)
{
    std::map<std::string, int> kinds;
    std::ofstream file;
    if (const std::string r = envOr("DNURBS_FUZZ56_REPORT", ""); !r.empty()) file.open(r, std::ios::app);
    for (const Finding& f : s.findings) {
        const std::string head = f.why.substr(0, f.why.find(' '));
        ++kinds[head];
        const bool isKnown = known.count(f.name) > 0;
        if (!isKnown) ++unknown;
        std::printf("    %s %s: %s%s\n", what, f.name.c_str(), f.why.c_str(), isKnown ? " (known)" : "");
        if (file) file << what << "\t" << f.name << "\t" << f.why << "\n";
    }
    std::printf("  fuzz56 %s: %d tried in %d children, %zu findings", what, s.done, s.children, s.findings.size());
    for (const auto& [k, n] : kinds) std::printf(", %s %d", k.c_str(), n);
    std::printf("\n");
}

std::string scratchFolder(const char* what)
{
    const fs::path p = fs::temp_directory_path() / ("sf_fuzz56_" + std::string(what) + "_" + std::to_string(::getpid()));
    fs::create_directories(p);
    return p.string();
}

}  // namespace

// The child: does nothing unless the parent started it.
TEST(fuzz56_child)
{
    const std::string spec = envOr("DNURBS_FUZZ56_CHILD", "");
    if (spec.empty()) return;
    const size_t colon = spec.find(':');
    child(spec.substr(0, colon), spec.substr(colon + 1));
}

TEST(fuzz56_commands)
{
    if (std::getenv("DNURBS_FUZZ56_CHILD")) return;
    std::vector<std::string> names = dn::implementedCommands();
    std::sort(names.begin(), names.end());
    const std::string scratch = scratchFolder("commands");
    Summary s;
    if (const std::string only = envOr("DNURBS_FUZZ56_ONLY", ""); !only.empty()) {
        const auto it = std::find(names.begin(), names.end(), only);
        if (it == names.end()) return;
        const int i = int(it - names.begin());
        std::mutex lock;
        runRange("commands", i, i + 1, unsigned(std::atoi(envOr("DNURBS_FUZZ56_SEED", "56").c_str())),
                 std::max(1, std::atoi(envOr("DNURBS_FUZZ56_ROUNDS", "2").c_str())), scratch, s, lock);
        s.done = 1;
    } else s = runAll("commands", int(names.size()), scratch);
    int unknown = 0;
    report("command", s, knownCommandFindings(), unknown);
    std::error_code ec;
    fs::remove_all(scratch, ec);
    CHECK(names.size() > 1000);
    CHECK(unknown == 0);
}

TEST(fuzz56_nodes)
{
    if (std::getenv("DNURBS_FUZZ56_CHILD")) return;
    // The kinds as a child sees them (command nodes registered): count them in one.
    registerCommandNodes(readRegistry([] {
        std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/registry/commands.json");
        std::stringstream s;
        s << f.rdbuf();
        return s.str();
    }()));
    std::vector<std::string> keys;
    for (const NodeKind& k : nodeKinds()) keys.push_back(k.key);
    std::sort(keys.begin(), keys.end());
    const std::string scratch = scratchFolder("nodes");
    Summary s;
    if (const std::string only = envOr("DNURBS_FUZZ56_ONLY", ""); !only.empty()) {
        const auto it = std::find(keys.begin(), keys.end(), only);
        if (it == keys.end()) return;
        const int i = int(it - keys.begin());
        std::mutex lock;
        runRange("nodes", i, i + 1, unsigned(std::atoi(envOr("DNURBS_FUZZ56_SEED", "56").c_str())),
                 std::max(1, std::atoi(envOr("DNURBS_FUZZ56_ROUNDS", "2").c_str())), scratch, s, lock);
        s.done = 1;
    } else s = runAll("nodes", int(keys.size()), scratch);
    int unknown = 0;
    report("node", s, knownNodeFindings(), unknown);
    std::error_code ec;
    fs::remove_all(scratch, ec);
    CHECK(keys.size() > 1000);
    CHECK(unknown == 0);
}
