#pragma once

// The iris: some thousand strands, laid from the back to the front. They run from the pupil to the rim, bend with a
// slow noise and part round hollows, so that they gather into bundles between them. Soft tissue is laid between the
// layers: here a strand lies clear on top, there it sinks into the flesh.

#include "eyes/sheet.h"

namespace uzp::eyes {

/// What the rest of the iris needs of every texel, beside the sheet.
struct Ground {
    Plane turns, depth;           ///< `Rings::Find`; not set beyond `kOuter`
    Plane slow, middle, fine;     ///< even noise with spots of about 0.04, 0.014 and 0.004 of the picture
};
inline constexpr double kOuter = 1.16;  ///< the iris is painted to here, under the edge of the white

/// Lays the strands on `sheet`, whose colour and height are empty.
void PaintStrands(const Settings& settings, const Rings& rings, const Ground& ground, Sheet& sheet);

/// Fine hair, furrows, spots, the dark rim, the pupil and its lumps. Leaves how much of each texel is the hole in `hole`
/// and how dark the rim makes it in `dark`.
void FinishIris(const Settings& settings, const Rings& rings, const Ground& ground, Sheet& sheet, Plane& hole, Plane& dark);

}  // namespace uzp::eyes
