// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 67E (docs/commands/batch67_vehicles.md "67E"): one sentence makes one vehicle. MCP's intent op=vehicle reads a
// sentence, Chinese or English ("a wedge two-door sports car, wheelbase 2.5 m" / "一辆楔形的两门跑车，轴距 2.5 米"), for:
//   - the category: the 24 categories of data/vehicles by name, Chinese name and alias (or a family word: "car", "plane",
//     "boat" ... taking that family's plainest category, said as assumed; "two-door" with no category: a sports car);
//   - the form language: the 16 of data/vehicles/languages by name, Chinese name and alias, if it applies to the category
//     (one that does not is said, and the category taken from the language's first test category when none was said);
//   - values: the package's fields said with a number and a unit (wheelbase, length, width, height or roof, track, wheel
//     diameter or rim inches, ground clearance, front and rear overhang, span, beam, freeboard; a person's stature):
//     "wheelbase 2.5 m", "轴距 2500 毫米", "19-inch wheels", "车长 4.6 米", "翼展 34 米".
// The result is a Vehicle command line in the model's units: the bridge runs it, then check vehicle_package,
// vehicle_surface and style_fit on what it made. Plain C++, no Qt.

#include <map>
#include <string>
#include <vector>

#include "core/Vehicle.h"

namespace dn::vehicle::intent {

struct Parsed {
    std::string sentence;
    Params params;                    // category, language, values (metres, degrees), person
    std::string categoryName, languageName;
    std::vector<std::string> heard;   // what was read ("category sports-car (\"sports car\")" ...)
    std::vector<std::string> assumed; // what was not said and the value taken
    std::vector<std::string> unused;  // said but not used (a language that does not apply, a value the category has not)
    std::string why;                  // empty when a vehicle can be made
    bool ok() const { return why.empty(); }
    // "Vehicle Type=sports-car Language=wedge Wheelbase=2500" (lengths in model units: unitsPerMetre of them a metre).
    std::string command(double unitsPerMetre) const;
    std::string summary() const;
};

// Arguments given by name (type=, language=, values in metres) win over the sentence.
struct Given {
    std::string type, language;
    std::map<std::string, double> values;
    double person = 0;
};
Parsed parse(const std::string& sentence, const Given& given = {});

}  // namespace dn::vehicle::intent
