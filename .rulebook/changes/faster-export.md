---
type: changed
---
- A production export takes a third of the time and of the memory, with the same bytes in its files: five maps of a creature of 62 layers at 4096 in 73 to 85 s and 9 GB, from 242 s and 32 GB.
- A production project is exported at any size, larger or smaller than its texture set (`sizeLog2`), and its set may have any size from 128 to 8192. The set is evaluated at the size of the file, with the mesh maps resampled to it; 8192 takes 226 s and 22 GB.
