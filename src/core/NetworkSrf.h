// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// NetworkSrf (docs/commands/network_srf.md): a surface through a network of curves in two directions.

#include <memory>
#include <string>
#include <vector>

#include "opennurbs.h"

namespace dn {

struct NetworkResult {
    std::unique_ptr<ON_Brep> brep;  // null when it could not be made
    double deviation = 0;           // farthest any curve lies from the surface
    std::vector<size_t> bad;        // inputs that spoil the network (to select), when it failed
    std::string why;
};

// The curves are sorted into two directions (each crossing every curve of the other direction once,
// within 10 x tol; none crossing one of its own), put in order and turned to agree, then a Gordon
// surface is made through them and fitted as a cubic NURBS within tol / 2 of it.
NetworkResult networkSurface(const std::vector<const ON_Curve*>& curves, double tol);

}  // namespace dn
