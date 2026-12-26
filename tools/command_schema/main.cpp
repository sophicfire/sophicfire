// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 30A (docs/commands/ai_native_schema.md): writes every done command's structure (core/CommandSchema.h) as JSON.
// The build runs it (CMakeLists.txt) and builds the file into the app for MCP's describe_command and find_commands.
//
//   dnurbs_command_schema <registry/commands.json> <out.json> [--only Name,Name] [--jobs N] [--seconds N]
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>
#include <string>

#include "core/CommandSchema.h"
#include "core/nodes/Json.h"
#ifdef DNURBS_SCHEMA_WITH_OCCT
#include "occt/OcctExchange.h"
#include "occt/OcctFaceOps.h"
#include "occt/OcctFillet.h"
#include "occt/OcctMoveFace.h"
#include "occt/OcctRemoveFeature.h"
#include "occt/OcctStretch.h"
#endif

int main(int argc, char** argv)
{
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s <registry/commands.json> <out.json> [--only A,B] [--jobs N] [--seconds N]\n", argv[0]);
        return 2;
    }
    std::set<std::string> only;
    dn::SchemaWalkSettings settings;
    for (int i = 3; i + 1 < argc; i += 2) {
        const std::string k = argv[i], v = argv[i + 1];
        if (k == "--only") {
            std::stringstream s(v);
            for (std::string n; std::getline(s, n, ',');) only.insert(n);
        } else if (k == "--jobs") settings.jobs = std::atoi(v.c_str());
        else if (k == "--seconds") settings.seconds = std::atoi(v.c_str());
    }
#ifdef DNURBS_SCHEMA_WITH_OCCT
    // As the app installs them at start (src/main.cpp).
    settings.installOcct = [] {
        dn::occt::installEdgeRounding();
        dn::occt::installFaceOffsetting();
        dn::occt::installDirectEdit();
        dn::occt::installFaceOps();
        dn::occt::installFeatureRemoval();
        dn::occt::installCadExchange();
    };
#endif
    std::ifstream in(argv[1]);
    std::stringstream text;
    text << in.rdbuf();
    std::string why;
    const auto reg = dn::json::parse(text.str(), &why);
    if (!reg) {
        std::fprintf(stderr, "%s: not valid JSON: %s\n", argv[1], why.c_str());
        return 1;
    }
    std::vector<std::pair<std::string, std::string>> list;
    if (const auto* cmds = reg->get("commands"))
        for (const auto& c : cmds->items)
            if (c.str("status") == "done" && (only.empty() || only.count(c.str("name")))) list.push_back({c.str("name"), c.str("id")});
    size_t n = 0;
    const auto all = dn::exportCommandSchemas(list, settings, [&](const dn::CommandSchema&) {
        if (++n % 100 == 0) std::printf("  command structure: %zu of %zu walked\n", n, list.size()), std::fflush(stdout);
    });
    int ended = 0, window = 0, stopped = 0, crashed = 0;
    for (const auto& s : all) {
        if (s.runs == "window") ++window;
        else if (s.walkedToEnd) ++ended;
        else {
            ++stopped;
            if (s.stopped.find("crashed") != std::string::npos || s.stopped.find("took more than") != std::string::npos) ++crashed;
        }
    }
    std::string out = dn::commandSchemasJson(all);
    // A prompt shows a file's place under the home folder of whoever builds: "~" in what ships.
    if (const char* home = std::getenv("HOME"); home && std::string(home).size() > 1)
        for (size_t at; (at = out.find(home)) != std::string::npos;) out.replace(at, std::string(home).size(), "~");
    {
        std::ofstream f(argv[2]);
        f << out;
    }
    // Beside it: the commands not walked to the end, and why (docs/commands/ai_native_schema.md, section 6).
    {
        std::ofstream f(std::string(argv[2]) + ".stopped.txt");
        for (const auto& s : all)
            if (s.runs == "window") f << s.name << "\twindow\t" << s.stopped << "\n";
            else if (!s.walkedToEnd) f << s.name << "\tstopped\t" << s.stopped << "\n";
            else if (!s.note.empty()) f << s.name << "\tnote\t" << s.note << "\n";
    }
    std::printf("Command structure: %zu commands (%d walked to the end, %d stopped on the way, %d of them crashed or took too long, "
                "%d carried out by the window) -> %s\n",
                all.size(), ended, stopped, crashed, window, argv[2]);
    return 0;
}
