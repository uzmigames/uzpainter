#pragma once

// A flat panel settled as a cloth settles (`panels.h`). A UV stretches each triangle of a low mesh its own way, and a
// pattern on it breaks direction at every edge. Here each triangle comes as near to its true size and shape as the
// others allow (as rigid as possible: Sorkine and Alexa 2007; Liu and others 2008), while the change from one triangle
// to the next is spread out (the quadratic bending of Bergou and others 2006), so that a thread runs in an even line.

#include <array>
#include <vector>

#include "uv/piece.h"

namespace uzp::surface {

/// The panel without its folds that are smaller than `even`, in the unit of its points: what the eye follows a thread over.
uv::Piece Ironed(const uv::Piece& panel, double even);

/// Moves the corners `flat` of `panel`, which are seen from outside, in the unit of its points. What is smaller than
/// `even` evens out; 0 asks for the true size alone.
void Relax(const uv::Piece& panel, std::vector<uv::Vec2>& flat, double even);

/// How far the middle of each edge (from corner k to the next one) lies beside the straight line in the plane, so that
/// a curve through it goes on in the triangle beside it. Nothing on a border.
std::vector<std::array<uv::Vec2, 3>> Curves(const uv::Piece& panel, const std::vector<uv::Vec2>& flat);

}  // namespace uzp::surface
