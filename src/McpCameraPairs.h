// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// Card 39Z (docs/commands/batch39_plan.md): reference_image op=camera with pairs= (model points and the photo's pixels
// showing them): the photo's camera solved from them (core/CameraFromPoints.h) and put on a view. Kept out of
// McpModelingLogic.cpp (one dispatch line there).

#include <functional>

#include <QJsonObject>

namespace dnmcp::logic {

QJsonObject cameraFromPairs(const std::function<QJsonObject(const QJsonObject&)>& ask, const QJsonObject& a);

// The words reference_image's description uses for it.
extern const char* const kCameraPairsText;

}  // namespace dnmcp::logic
