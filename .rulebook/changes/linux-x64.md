---
type: added
---
- UzPainter builds and runs on Linux x64 (decision 443): `zig build painter` there gives the same commands, Python API, MCP tools and preview window, with Vulkan as the GPU backend (written for AMD and NVIDIA, tested on AMD only; no package to download yet). `UZP_VULKAN_SOFTWARE=1` runs the GPU work on the processor.
