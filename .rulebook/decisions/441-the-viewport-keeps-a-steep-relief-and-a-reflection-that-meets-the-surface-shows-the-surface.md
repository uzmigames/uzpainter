# 441. The viewport keeps a steep relief, and a reflection that meets the surface shows the surface

**Status**: accepted
**Date**: 2026-12-24
**Related Tasks**: phase6_look-keeps-relief, phase6_material-keeps-detail

## Context

The owner compared two painted creatures on 2026-12-24 and found the crust of the Abyssal Gargoyle, painted in UzPainter, less real than the one of the Abyssal Gnawer, painted in the reference program: it looked smooth, like melted plastic.

In the pictures of `look` the crust had flat grey patches with sharp edges. The maps do not have them: only 1.7 % of the crust's texels are flat in the normal map. The Gnawer's own maps, drawn by the same command, show the same patches.

The cause is decision 256. It fades the shading normal toward the interpolated one as the view's mirror reflection about it nears the tangent plane. Seen head-on, the reflection of a slope of `t` degrees stands `cos 2t` above the surface, so every slope over 45 degrees got the normal of the flat surface, in the diffuse light too, and slopes over 39 degrees part of it. A creature's crust has many such slopes; the Wand of the pilot had few.

## Decision

1. **The perturbed normal is used as it is**, in the diffuse and in the specular term.
2. **A reflection that meets the surface shows the surface.** The view mirrored about the perturbed normal can point into the model (*Physically Based Rendering*, 4th ed., §9.1.5: the shading and geometric normals define different hemispheres). The environment read there is its dark lower half, the dark lines of decision 256. What stands in the way of that reflection is the surface beside the point, so the specular term goes over to that surface's own light: its diffuse term plus `F0` times the widest prefiltered lobe about the interpolated normal, times the lower of the diffuse visibility and the cavity of decision 258.
3. **The share.** `e` is the height of the reflection over the geometric tangent plane, and `b` the lower of 0.2 and the same height about the interpolated normal. The reflection is whole at `e >= b`, gone at `e <= b - 0.2`, and blends by `smoothstep` in between. The band 0.2 is the preview's own constant, kept from decision 256.
4. **Replaces decision 256's rule.** The provenance section of decision 256 stays in force.

## Provenance

The first draft of this change, written the same day in this checkout and never committed, turned the normal back until its reflection stood at a small fixed height over the surface. It was derived from the geometry of the mirror direction, without opening any paper. It is nevertheless the design that decision 256 removed as the content of a source that is off-limits (Q-IRAY). On reading decision 256 the draft was deleted. The rule above never moves the normal nor the reflection, and has no fixed elevation. Its two parts are the criterion of P-PBRT §9.1.5, as in decision 256, and light the pass already computes.

## Evidence

- `tests/preview/test_preview_viewport.py::test_normal_tilted_past_the_horizon_shades_continuously` (native case `viewport-steep-normal`), a plane whose normal map tilts from -80 to +80 degrees. Under a uniform light the largest step between two neighbouring pixels is 0.013 (limit 0.02; the first rule jumped by 0.224). Under a sun no more than one steep pixel in ten may equal the plane without a map: the case passes, and with the rule of decision 256 it fails, with 23 of 42.
- **Viewport goldens.** The four fixtures are byte-identical to the kernel before, on DX12 and on Vulkan. Only the kernel keys change: `e4e32cc914a8da64` (CRLF) and `6f20e0f659a6ab89` (LF).
- **The two creatures.** The same maps drawn by the program before and after: the flat patches are gone on the crust of the Gargoyle and of the Gnawer, the fibre of the material shows, and no dark lines appear. Only looked at, not measured. The Wand was not drawn again.

## Alternatives Considered

- **Turn the normal until its reflection leaves the surface.** Rejected: see Provenance.
- **Keep the fade for the specular term only.** Rejected: on a dark crust the reflection carries about half of the light, so the patches stay.
- **Fade the reflection to black.** Rejected: slopes that face away from the viewer become wide dark bands, which decision 256 already rejected.
- **Lower the relief of the paint.** Rejected: the maps are right, and engines show them as they are.

## Consequences

- Pictures of `look`, `preview` and the capture change where the relief is steep, and only there. A surface without relief is drawn as before.
- Paints were judged on pictures that hid their steep relief. A recipe made to look right in them may be too strong in an engine: a new picture tells.
