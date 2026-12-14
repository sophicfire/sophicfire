// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 59D (docs/commands/batch59_curved_architecture.md "59D 风格接上"): a style's massing.form, the mass made a
// curved or broken form after its operations (59A, MassForm.h), with card 59B's generators (FlowForms.h):
//   flow      sections of the mass (the ops' result: twisted, tapered ...) rounded, swelled and swayed, skinned into one
//             smooth face (FlowLoft) and capped: a flowing mass
//   ruled     the foot and a turned, smaller top joined by straight lines (FlowLoft through two sections)
//   blob      the plan cut into a few blocks of different sizes made one soft SubD mass (FlowBlob, its softness)
//   ribbon    one band rising from the ground into a wall, over as the roof and down again (FlowRibbon) over a glass
//             body under it
//   shell     a thin shell on supports round the plan (ShellRoof) over a low glass body
//   plate     a rounded glass body with a thin plate at each floor and over the roof, standing out past the glass
//   crumple   a flowing rough form skinned with crumpled metal panels (Crumple with folds and billows)
//   shards    long blades with acute ends, leaning and with sloped tops, crossing and overshooting the plan
//   capsules  one or more cores with box capsules plugged on round them, storey by storey, each with a round window
// Pieces the storeys are cut from are kind "mass" (cut); a shell, a ribbon, panels, capsules are shown and not cut;
// a crumpled form's rough mass is cut and not shown. Lengths in the spec are metres (Request::m model units each),
// so millimetre and metre models give the same form. Plain C++ and openNURBS, no Qt.

#include <string>
#include <vector>

#include "core/arch/MassForm.h"

namespace dn::arch::mass {

using FormSpec = building::Rules::FormSpec;

// The kinds, "none" last.
const std::vector<std::string>& flowKinds();
bool isFlowKind(const std::string& kind);

// A style's massing.form object (lengths in metres).
void readFlowForm(const dn::json::Value& o, FormSpec& f);
// The spec written back as one line ("flow swell=0.15 round=6 ..."; lengths in metres).
std::string flowFormText(const FormSpec& f);
// Card 59E-2: the same line with its lengths (round, sway, panel, thickness, size) in model units, unitsPerMetre of
// them in a metre: what MassForm's Form= and the Mass Form node's Form input take.
std::string flowFormText(const FormSpec& f, double unitsPerMetre);
// Card 59E-2: that line read back: the kind first ("flow swell=0.15 round=6000 toward=E"; with no spaces commas part
// the values: "flow,swell=0.15"), lengths in model units (unitsPerMetre a metre); a JSON object is read as a style's
// massing.form (lengths in metres). Empty text or "none": no form. False with why (an unknown kind or key, a value
// that is no number); `f` is then left as it was.
bool parseFlowForm(const std::string& text, double unitsPerMetre, FormSpec& f, std::string& why);

// The form over F, the ops' result already in place (its pieces at rq.z0): F's pieces replaced (flow, ruled, blob,
// shards, crumple) or joined (ribbon, shell, capsules: their glass body or cores) by the form's. `plan` is the plan
// after the ops (MassForm's). False with why; F is then left as it was.
bool applyFlowForm(const FormSpec& f, const Request& rq, const Region& plan, Form& F, std::string& why);

}  // namespace dn::arch::mass
