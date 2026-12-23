---
type: changed
---
- A production project's bake casts its rays on the graphics card (DirectX 12 ray queries): AO and Curvature of a prop at 4096 take 36 s of processor time instead of 215 s, and half of the waiting. The maps differ from the processor's by at most 0.004 of an 8-bit step on average. With `--gpu-backend vulkan`, without such a card, or when the card fails, the processor casts them, with the bytes it always gave. The bake's receipt names the device.
