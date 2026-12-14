// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Matching typed text against command names on the command line.
#include <algorithm>
#include <string>
#include <vector>

#include "core/Command.h"
#include "core/CommandMatch.h"
#include "testing.h"

namespace {
const std::vector<std::string> kNames = {"Array", "ArrayCrv", "ArrayCrvOnSrf", "ArrayLinear", "ArrayPolar", "ArraySrf",
                                         "BooleanDifference", "BooleanIntersection", "BooleanSplit", "BooleanUnion",
                                         "Box", "Circle", "Line", "Lines", "Polyline", "Split", "SplitIsocurve", "Rotate", "Rotate3D",
                                         "ExtractIsocurve", "ExtractSrf", "Fillet", "FilletEdge"};
std::string first(const std::string& typed, const std::map<std::string, int>& uses = {})
{
    const auto m = dn::matchNames(typed, kNames, uses);
    return m.empty() ? "" : m.front();
}
}  // namespace

TEST(command_match_prefix_first)
{
    CHECK(first("arr") == "Array");     // the name itself is shortest of those it begins
    CHECK(first("arrayc") == "ArrayCrv");
    CHECK(first("LINE") == "Line");     // whole name, any case
    CHECK(first("fil") == "Fillet");
    const auto m = dn::matchNames("bo", kNames);
    CHECK(m.size() == 5 && m[0] == "Box");  // Box is shortest; all four booleans follow
}

TEST(command_match_capitals)
{
    CHECK(first("bs") == "BooleanSplit");
    CHECK(first("bu") == "BooleanUnion");
    CHECK(first("ac") == "ArrayCrv");
    CHECK(first("acos") == "ArrayCrvOnSrf");
    CHECK(first("fe") == "FilletEdge");
    CHECK(first("r3") == "Rotate3D");
    CHECK(first("ei") == "ExtractIsocurve");
}

TEST(command_match_inner_words_and_anywhere)
{
    // "split": Split itself first, then names with a word starting so (SplitIsocurve begins it), then BooleanSplit.
    const auto m = dn::matchNames("split", kNames);
    CHECK(m.size() == 3 && m[0] == "Split" && m[1] == "SplitIsocurve" && m[2] == "BooleanSplit");
    CHECK(first("isocurve") == "ExtractIsocurve" || first("isocurve") == "SplitIsocurve");
    CHECK(first("olyli") == "Polyline");  // anywhere inside
    CHECK(dn::matchNames("zzz", kNames).empty());
    CHECK(dn::matchNames("", kNames).empty());
}

TEST(command_match_used_more_first)
{
    // Among names that begin "arr", the one used most comes first.
    CHECK(first("arr", {{"ArrayPolar", 3}, {"Array", 1}}) == "ArrayPolar");
    // But a closer kind of match still wins over use.
    CHECK(first("bs", {{"Box", 9}}) == "BooleanSplit");
    CHECK(dn::beginsName("boo", "BooleanSplit") && !dn::beginsName("bs", "BooleanSplit"));
}

TEST(command_match_real_commands)
{
    // Against the commands DNURBS has: a few common abbreviations find what is meant.
    const auto names = dn::implementedCommands();
    // "bs" fits BlendSrf and BooleanSplit alike (the shorter first); the one used more comes first.
    const auto bs = dn::matchNames("bs", names);
    // Batch 23: BricksSteps fits too, between them by length.
    CHECK(bs.size() >= 2 && bs[0] == "BlendSrf" && std::find(bs.begin(), bs.end(), "BooleanSplit") != bs.end());
    CHECK(dn::matchNames("bs", names, {{"BooleanSplit", 2}}).front() == "BooleanSplit");
    // "bu": BooleanUnion by its capitals; names that begin with "bu" (59C's BuildingFromMass) come first by the same rule
    // as AcceptOption below, so BooleanUnion is the first of the capitals matches.
    {
        const auto bu = dn::matchNames("bu", names);
        std::size_t i = 0;
        while (i < bu.size() && bu[i].size() >= 2 && (bu[i][0] == 'B' || bu[i][0] == 'b') && (bu[i][1] == 'u' || bu[i][1] == 'U')) ++i;
        CHECK(i < bu.size() && bu[i] == "BooleanUnion");
    }
    // "ac" fits ApplyCrv (batch 19) and ArrayCrv alike by their capitals, both as long: they come together; the one
    // used more comes first. Card 51C's AcceptOption starts with "ac", and a name the typed letters begin wins over
    // capitals, so it comes before them.
    const auto ac = dn::matchNames("ac", names);
    const auto at = [&](const std::vector<std::string>& v, const std::string& n) {
        return std::size_t(std::find(v.begin(), v.end(), n) - v.begin());
    };
    const std::size_t i0 = std::find(ac.begin(), ac.end(), "AcceptOption") != ac.end() ? 1 : 0;  // after prefix names
    CHECK(ac.size() >= i0 + 2 && ((ac[i0] == "ApplyCrv" && ac[i0 + 1] == "ArrayCrv") || (ac[i0] == "ArrayCrv" && ac[i0 + 1] == "ApplyCrv")));
    const auto acUsed = dn::matchNames("ac", names, {{"ArrayCrv", 1}});
    CHECK(at(acUsed, "ArrayCrv") < at(acUsed, "ApplyCrv"));
}
