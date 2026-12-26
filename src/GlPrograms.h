// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// The views' shader programs, one of each for all the views that share the card (roadmap item 15: the window's four views
// each compiled all fifteen of them, about 20 ms a view at start; an SDF's ray-marching program was compiled once a view
// that showed it). A program object belongs to the context group, not to one context, so the views of one window can use
// the same one: the first to ask makes it, the others find it here, and it goes when the last lets go. A view sets the
// uniforms it draws with each time it draws, so what another view left in the program does not show.
#include <memory>
#include <string>

class QOpenGLShaderProgram;

// The program called `name` of the current context group. `fresh`: it was made just now and is empty: the caller adds its
// shaders and links it. Not fresh: use it as it is (isLinked() says whether the first to make it could).
std::shared_ptr<QOpenGLShaderProgram> sharedGlProgram(const std::string& name, bool& fresh);
