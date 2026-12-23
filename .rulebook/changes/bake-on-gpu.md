---
type: changed
---
- A production project's bake casts its rays on the graphics card (DirectX 12 ray queries): AO and Curvature of a prop at 4096 take 36 s of processor time instead of 215 s, and half of the waiting. The maps differ from the processor's by at most 0.004 of an 8-bit step on average. With `--gpu-backend vulkan`, without such a card, or when the card fails, the processor casts them, with the bytes it always gave. The bake's receipt names the device.
- A script that bakes a prop map by map no longer repeats the same work for each: the low and high meshes are parsed once, a map is compressed once instead of three times, and files are hashed with the processor's SHA instructions. One pass of seven maps of a character at 4096, exports included, takes 138 s instead of 230 s and a fifth less processor time; five maps of a prop at 2048 take 14 s instead of 24 s. The maps, the project's recipe and the exports are the same bytes.
