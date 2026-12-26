// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "GlPrograms.h"

#include <map>
#include <mutex>
#include <utility>

#include <QOpenGLContextGroup>
#include <QOpenGLShaderProgram>

std::shared_ptr<QOpenGLShaderProgram> sharedGlProgram(const std::string& name, bool& fresh)
{
    static std::mutex lock;
    static std::map<std::pair<const void*, std::string>, std::weak_ptr<QOpenGLShaderProgram>> all;
    const std::lock_guard<std::mutex> hold(lock);
    const void* group = QOpenGLContextGroup::currentContextGroup();
    // Those nobody holds any more (a window closed, SDF shapes edited away): their names are not kept for ever.
    if (all.size() > 256)
        for (auto it = all.begin(); it != all.end();) it = it->second.expired() ? all.erase(it) : std::next(it);
    std::weak_ptr<QOpenGLShaderProgram>& slot = all[{group, name}];
    if (auto p = slot.lock()) {
        fresh = false;
        return p;
    }
    auto p = std::make_shared<QOpenGLShaderProgram>();
    slot = p;
    fresh = true;
    return p;
}
