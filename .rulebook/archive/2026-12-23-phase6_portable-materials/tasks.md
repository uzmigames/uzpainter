## 1. Implementation
- [x] 1.1 Export a group or a mask as a folder and insert it in another project, in Python, the facade and MCP
  - Note (2026-12-23): decision 438; tests/python/test_smart_preset.py and `tests/supervisor/test_typed_tools.py`.
- [x] 1.2 apply_smart: painter_layer_stack.py smart as one operation
  - Note (2026-12-23): `apply_smart`, in Python and MCP: the same nodes and maps as the script run through the facade.
- [x] 1.3 Slots: a layer whose mask the material leaves open has a name, and the insertion takes an image per slot; an unfilled slot stays black and is reported
  - Note (2026-12-23): a layer `[slot <key>] <label>` with an empty black mask, as the Assets3D library names them; `slots={key: png}`, `open_slots(layer)`, and `returned.slots` in MCP.
- [x] 1.4 One material of the Assets3D library inserted in a creature's project, its layers compared with the ones the creature's script makes
  - Note (2026-12-23): `Chipped_Slate_Plate` into a copy of the accepted Coilmaw project, with its seven masks as slots, beside the `Plate` group its own script made there. The same 23 layers in the same order; channels, colours, roughness, opacities and blending equal in all; the Triplanar scales within 0.35 % (the script rounds the creature to 357 cm and the library its centimetres). What differs is as the library writes it: in six layers its own grunge, generator or smart mask stands in for a mask drawn on the creature (cells, furrows, contact, ridges), and three reliefs are a mask on height 1 instead of an image. It showed that an OBJ without a unit made `keep_size` 100 times too large, so the export takes `extent_cm`.

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [x] 2.2 Write tests covering the new behavior
- [x] 2.3 Run tests and confirm they pass
