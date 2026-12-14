// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 68A (docs/commands/batch68_garments.md, "68A"): fabric presets for the cloth solve (core/Cloth.h), read from
// data/garment/fabrics.json (built in; a copy at <settings>/garment/fabrics.json wins). No Qt here.
//
// A fabric gives a pattern piece:
// - stretch stiffness along the grain line (warp), across it (weft) and at 45 degrees (bias), each 0..1: every mesh edge
//   of the piece gets the stiffness of its direction against the piece's grain line (fabricEdgeStiffness);
// - bending, as the cantilever bending length (cm): the bending goal's strength goes with its cube (a strip's bending
//   rigidity over its weight is the cube of its bending length), so a long bending length gives few large folds and a
//   short one many small ones;
// - weight (g/m2): the piece's down force when the piece has none of its own;
// - thickness (mm): how far the cloth keeps off itself and other cloth (self-collision);
// - friction (0..1) on bodies and the floor.
// Our own values and words; the measures are the public ones of textile testing (bending length, weight per area).

#include <string>
#include <vector>

namespace dn::garment {

struct Fabric {
    std::string id;  // "denim"
    std::string name, nameZh, about;
    double warp = 0.9, weft = 0.85, bias = 0.45;  // stretch stiffness 0..1 along, across and at 45 degrees to the grain
    double bendingLength = 2.2;                    // cm
    double weight = 150;                           // g/m2
    double thickness = 0.4;                        // mm
    double friction = 0.5;                         // 0..1
};

// Every preset, in the file's order (the built-in table when the user's copy is missing or broken).
const std::vector<Fabric>& fabrics();
// A preset by id, English or Chinese name, any case, "_" or " " alike; null when none.
const Fabric* findFabric(const std::string& name);
// The ids, comma-separated (for messages).
std::string fabricIds();
// The text read (the user's copy when there is one, else the built-in one), and a file to read instead (tests; "" for the
// usual places). Reloads.
std::string fabricsText();
void setFabricsFile(const std::string& path);

// The stretch stiffness (0..1) of a direction at `angle` radians from the warp: warp at 0, weft at 90 degrees, bias at 45
// (k = warp cos²θ + weft sin²θ + (bias − (warp + weft)/2) sin²2θ).
double fabricEdgeStiffness(const Fabric& f, double angle);
// The factor on the cloth's bending strength: (bending length / 2.2 cm)³, kept within 0.02..40.
double fabricBendFactor(const Fabric& f);
// The piece's down force (WEINKLE's scale, negative down) for its weight: −120 at 150 g/m2, growing with its fourth root
// (gravity pulls every cloth alike; the drape comes mostly from the bending length), within −60..−240.
double fabricForce(const Fabric& f);
// The factor on the friction goal's strength (1 at friction 0.5).
double fabricFrictionFactor(const Fabric& f);

}  // namespace dn::garment
