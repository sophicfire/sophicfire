// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 30A (docs/commands/ai_native_schema.md): every done command's structure, walked from the command when DNURBS is
// built (core/CommandSchema.h, tools/command_schema). The build wrote it to DNURBS_COMMAND_SCHEMA_JSON; these tests read
// it: every done command of the registry is there once (row 2), those not walked to the end say why; a command
// without a guide has its steps and options (row 1); and a command's structure follows the command (row 4).
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include "core/Command.h"
#include "core/CommandSchema.h"
#include "core/nodes/Json.h"
#include "testing.h"
#if defined(__unix__) || defined(__APPLE__)
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

std::string readFile(const std::string& path)
{
    std::ifstream in(path);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

std::string lowerCase(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

const dn::SchemaOption* optionNamed(const dn::CommandSchema& s, const std::string& name)
{
    for (const auto& o : s.options)
        if (o.name == name) return &o;
    return nullptr;
}

// ---- row 4: a command made only for this test, whose options the test changes.
std::vector<std::string> g_modes{"Line", "Arc"};
size_t g_mode = 0;
double g_size = 2;
std::string g_prompt = "Pick a point";

class SchemaProbeCommand : public dn::Command {
public:
    const char* name() const override { return "SchemaProbeTest"; }
    dn::Step start(dn::CommandContext&, const std::string&) override { return ask(); }
    dn::Step input(dn::CommandContext&, const dn::Input& in) override
    {
        if (in.kind == dn::Input::Kind::Escape) return {dn::Step::State::Cancelled, {}, {}};
        if (in.kind == dn::Input::Kind::Point && !m_askingSize) return {dn::Step::State::Done, {}, {}};
        if (in.kind == dn::Input::Kind::Text) {
            if (m_askingSize) {
                char* end = nullptr;
                const double v = std::strtod(in.text.c_str(), &end);
                if (!end || *end) return {dn::Step::State::Continue, sizePrompt(), "A number, please."};
                g_size = v;
                m_askingSize = false;
                return ask();
            }
            if (lowerCase(in.text) == "mode") {
                g_mode = (g_mode + 1) % g_modes.size();
                return ask();
            }
            if (lowerCase(in.text) == "flip") {
                m_flip = !m_flip;
                return ask();
            }
            if (lowerCase(in.text) == "size") {
                m_askingSize = true;
                return {dn::Step::State::Continue, sizePrompt(), {}};
            }
        }
        return {dn::Step::State::Continue, m_askingSize ? sizePrompt() : ask().prompt, "Unknown input."};
    }

private:
    dn::Step ask() const
    {
        dn::Prompt p;
        p.text = g_prompt;
        char size[32];
        std::snprintf(size, sizeof size, "%g", g_size);
        p.options = {{"Mode", g_modes[g_mode]}, {"Size", size}, {"Flip", m_flip ? "Yes" : "No"}};
        return {dn::Step::State::Continue, p, {}};
    }
    static dn::Prompt sizePrompt()
    {
        dn::Prompt p;
        p.text = "Size";
        return p;
    }
    bool m_askingSize = false, m_flip = false;
};

}  // namespace

TEST(command_schema_1_every_done_command)
{
#ifdef DNURBS_COMMAND_SCHEMA_JSON
    std::string why;
    const auto all = dn::parseCommandSchemas(readFile(DNURBS_COMMAND_SCHEMA_JSON), &why);
    CHECK(why.empty());
    std::map<std::string, const dn::CommandSchema*> byName;
    for (const auto& s : all) {
        CHECK(byName.emplace(lowerCase(s.name), &s).second);  // once each
        CHECK(!s.id.empty() && (s.permission == "modeling" || s.permission == "full"));
    }
    // Row 2: every done command of the registry.
    const auto reg = dn::json::parse(readFile(std::string(DNURBS_SOURCE_DIR) + "/registry/commands.json"));
    CHECK(reg.has_value());
    int done = 0, missing = 0, ended = 0, window = 0, stopped = 0, noReason = 0;
    std::map<std::string, int> reasons;
    if (reg)
        for (const auto& c : reg->get("commands")->items) {
            if (c.str("status") != "done") continue;
            ++done;
            const auto it = byName.find(lowerCase(c.str("name")));
            if (it == byName.end()) {
                ++missing;
                std::printf("  %s: not exported\n", c.str("name").c_str());
                continue;
            }
            const dn::CommandSchema& s = *it->second;
            if (s.runs == "window") ++window;
            else if (s.walkedToEnd) ++ended;
            else {
                ++stopped;
                if (s.stopped.empty()) ++noReason, std::printf("  %s: not walked to the end, and no reason\n", s.name.c_str());
                // The kind of reason, for the summary: the words before the first quote or colon.
                std::string k = s.stopped.substr(0, s.stopped.find_first_of("'(:"));
                ++reasons[k];
            }
            // A command with prompts shows at least its first, or says why it has none.
            if (s.runs == "command" && s.steps.empty() && !s.walkedToEnd && s.stopped.empty()) ++noReason;
        }
    std::printf("  command structure: %d done commands, %zu exported, %d walked to the end, %d stopped on the way, %d carried out by the window\n",
                done, all.size(), ended, stopped, window);
    for (const auto& [k, n] : reasons) std::printf("    %4d  %s\n", n, k.c_str());
    CHECK(done >= 1116);
    CHECK(missing == 0);
    CHECK(noReason == 0);
    // Row 1: SketchRectArray (no guide when this was written; batch 77B gave it one, so it may be walked from either) has its steps, what each wants, and its options with values;
    // SubDLoopCut (the card's example; its guide came in batch 29D) runs at once on picked faces, and still shows the
    // prompt it gives when nothing is picked.
    if (const auto it = byName.find("sketchrectarray"); it != byName.end()) {
        const dn::CommandSchema& s = *it->second;
        CHECK(s.walkedFrom == "default inputs" || s.walkedFrom == "guide example");
        CHECK(s.steps.size() >= 3);
        for (const auto& st : s.steps) CHECK(!st.wants.empty());
        CHECK(s.options.size() >= 4);
        for (const auto& o : s.options) CHECK(!o.kind.empty() && (o.kind == "action" || !o.def.empty()));
        std::printf("  SketchRectArray: %s\n", dn::commandSchemaJson(s).substr(0, 700).c_str());
    } else
        CHECK(false);
    if (const auto it = byName.find("subdloopcut"); it != byName.end()) {
        const dn::CommandSchema& s = *it->second;
        CHECK(!s.steps.empty() && std::count(s.steps[0].wants.begin(), s.steps[0].wants.end(), "SubD faces") == 1);
        const dn::SchemaOption* d = optionNamed(s, "Direction");
        CHECK(d && d->kind == "choice" && d->values.size() == 3);
    } else
        CHECK(false);
    // A guided one (Box): walked from its example, to the end, making what the guide says.
    if (const auto it = byName.find("box"); it != byName.end()) {
        CHECK(it->second->walkedFrom == "guide example");
        CHECK(it->second->walkedToEnd);
        CHECK(it->second->madeInWalk == "1 closed polysurface");
    }
    // Selection: Move works on the selection (or asks), Delete on the selection.
    if (const auto it = byName.find("move"); it != byName.end()) CHECK(it->second->selection == "selection or asks");
    // File commands need Full.
    if (const auto it = byName.find("export"); it != byName.end()) CHECK(it->second->permission == "full");
#else
    std::printf("  command structure: not built (no DNURBS_COMMAND_SCHEMA_JSON)\n");
#endif
}

TEST(command_schema_2_round_trip)
{
    dn::CommandSchema s;
    s.name = "Probe";
    s.id = "test.probe";
    s.selection = "asks";
    s.permission = "modeling";
    s.steps.push_back({"Pick \"it\"", {"objects"}, {"curve", "SubD"}, {"Mode"}, "the 1 object of its kinds selected, then Enter", true});
    s.options.push_back({"Mode", "choice", {"A", "B"}, "A", "across runs", 0});
    s.walkedFrom = "default inputs";
    s.walkedToEnd = true;
    s.makes = "unverified";
    s.madeInWalk = "1 curve";
    const auto back = dn::parseCommandSchemas(dn::commandSchemasJson({s}));
    CHECK(back.size() == 1);
    if (back.size() == 1) CHECK(dn::commandSchemaJson(back[0]) == dn::commandSchemaJson(s));
    CHECK(dn::commandSchemaWords(s).find("Mode A B") != std::string::npos);
    CHECK(dn::isFileCommandName("Export", "file.export"));
    CHECK(dn::isFileCommandName("SaveAs", "file.save_as"));
    CHECK(!dn::isFileCommandName("SelOpenCrv", "select.open_curves"));
    CHECK(!dn::isFileCommandName("Box", "solid.box"));
}

// Row 4: the structure comes from the command: change its options and the export follows, with nothing written by hand.
TEST(command_schema_3_follows_the_command)
{
#if defined(__unix__) || defined(__APPLE__)
    // In a child: the test command is registered there only (other tests list the registered commands).
    std::fflush(stdout);
    const pid_t pid = fork();
    if (pid == 0) {
        dn::registerCommand("SchemaProbeTest", [] { return std::unique_ptr<dn::Command>(new SchemaProbeCommand()); });
        dn::SchemaWalkSettings settings;
        settings.seconds = 20;
        int bad = 0;
        auto expect = [&](bool ok, const char* what) {
            if (!ok) ++bad, std::printf("  FAIL (row 4): %s\n", what);
        };
        const dn::CommandSchema a = dn::exportCommandSchema("SchemaProbeTest", "test.schema_probe", settings);
        std::printf("  before: %s\n", dn::commandSchemaJson(a).c_str());
        expect(a.steps.size() >= 1 && a.steps[0].prompt == "Pick a point", "the first prompt");
        expect(!a.steps.empty() && std::count(a.steps[0].wants.begin(), a.steps[0].wants.end(), "point") == 1, "it wants a point");
        const dn::SchemaOption* mode = optionNamed(a, "Mode");
        expect(mode && mode->kind == "choice" && mode->values == std::vector<std::string>{"Line", "Arc"} && mode->def == "Line", "Mode: Line, Arc");
        expect(mode && mode->remembered == "across runs", "Mode is remembered");
        const dn::SchemaOption* size = optionNamed(a, "Size");
        expect(size && size->kind == "number" && size->def == "2" && size->remembered == "across runs", "Size: a number, 2, remembered");
        const dn::SchemaOption* flip = optionNamed(a, "Flip");
        expect(flip && flip->kind == "toggle" && flip->remembered == "this run", "Flip: a toggle for this run");
        expect(a.walkedToEnd && a.selection == "none", "walked to the end, takes no objects");
        // The command changes: another value for Mode, another default size, other words.
        g_modes = {"Line", "Arc", "Spline"};
        g_size = 5;
        g_prompt = "Point to start from";
        const dn::CommandSchema b = dn::exportCommandSchema("SchemaProbeTest", "test.schema_probe", settings);
        std::printf("  after:  %s\n", dn::commandSchemaJson(b).c_str());
        expect(b.steps.size() >= 1 && b.steps[0].prompt == "Point to start from", "the new prompt");
        mode = optionNamed(b, "Mode");
        expect(mode && mode->values == std::vector<std::string>{"Line", "Arc", "Spline"}, "Mode has Spline now");
        size = optionNamed(b, "Size");
        expect(size && size->def == "5", "Size's default is 5 now");
        std::fflush(stdout);
        _exit(bad ? 1 : 0);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
#endif
}
