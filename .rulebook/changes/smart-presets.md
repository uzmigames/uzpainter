---
type: added
---
- A group exports as a smart material and a mask as a smart mask, each a folder with its images, and goes into any project in one transaction (`insert_smart_preset`, `smart_material_insert`, `smart_mask_insert`, `smart_export`); `apply_smart` runs a smart-material configuration of `painter_layer_stack.py` in one transaction (decision 438). A material's layers named `[slot <key>] ...` take a mask of the target (`slots`), and `open_slots` lists those still empty.
