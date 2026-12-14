// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 45C: section titles over a built-in node's inputs in the editor's right panel (as 44F groups a saved node's
// parameters), for kinds with many inputs (Building Rules). A kind declares where each section starts: the input that
// opens it and its title (English; the panel translates it). Kinds without sections show their inputs as before.

#include <string>
#include <utility>
#include <vector>

namespace dn::nodes {

// (first input of the section, title), in input order.
using InputSections = std::vector<std::pair<std::string, std::string>>;

void setInputSections(const std::string& kind, InputSections sections);
// The sections of a kind (empty when it has none).
const InputSections& inputSections(const std::string& kind);
// The title of the section `input` opens, or empty.
std::string sectionStartingAt(const std::string& kind, const std::string& input);

}  // namespace dn::nodes
