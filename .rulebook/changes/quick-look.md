---
type: changed
---
- A look at a repainted region is faster and takes less memory: the reduced copies of the painted masks are made on every thread, a grey one is kept in one channel instead of three, those no longer read are dropped, and the padding around the UV islands is worked out once for all the files of a size. The files keep their bytes.
