// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 67F: a vehicle package drawn shaded (a small depth-buffer renderer, flat colours by part, outlines where parts or
// depths change, panel lines on top), so the car's anatomy reads: the glass dark, the pillars and the body light, the
// lamps, grille, wipers, mirrors and handles each in their own colour. For the anatomy sheets (--anatomy), never in
// the app.

#include <QImage>

#include "core/Vehicle.h"

// `from`: the view direction (from the vehicle towards the eye). `xMin`: only what lies forward of this x (package
// metres) frames the picture (a close-up of the front); everything is still drawn.
QImage shadedVehicle(const dn::vehicle::Package& pk, const ON_3dVector& from, int w, int h, double xMin = -1e300);
