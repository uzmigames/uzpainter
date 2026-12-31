"""Says which way the bitangent of a `.uzmesh` points in the picture: `down` wants green down.

    python -m tools.consumers.uzmesh_green <mesh.uzmesh> ...

UzEngine shades with B = cross(N, T) * w. `cook-uzengine` writes green down, so a mesh whose B goes
up shows its relief upside down. Layout: UZMS, `encode_uzmesh` in UzToolbox `src/delivery.cpp`.
"""

from __future__ import annotations

import struct
import sys
from pathlib import Path

import numpy as np


def down_share(data: bytes) -> float:
    """Share of the corners, weighed by area, whose bitangent points down in the picture."""
    if data[:4] not in (b"UZMS", b"SMZU"):
        raise ValueError("not a .uzmesh")
    head = struct.unpack_from("<16I", data, 0)
    submeshes, vertices, count, stride, index_stride, vertex_at, index_at = head[4:11]
    lods = head[3]
    rows = np.frombuffer(data, np.uint8, vertices * stride, vertex_at).reshape(vertices, stride)
    values = rows[:, :48].copy().view("<f4").astype(np.float64)
    index = np.frombuffer(data, "<u2" if index_stride == 2 else "<u4", count, index_at).astype(
        np.int64
    )
    first = 64 + lods * 16
    faces = []
    for s in range(submeshes):
        base, start, length, _ = struct.unpack_from("<4I", data, first + s * 16)
        faces.append(index[start : start + length].reshape(-1, 3) + base)
    face = np.concatenate(faces)
    at, normal, uv, tangent = values[:, :3], values[:, 3:6], values[:, 6:8], values[:, 8:12]
    e1, e2 = at[face[:, 1]] - at[face[:, 0]], at[face[:, 2]] - at[face[:, 0]]
    d1, d2 = uv[face[:, 1]] - uv[face[:, 0]], uv[face[:, 2]] - uv[face[:, 0]]
    det = d1[:, 0] * d2[:, 1] - d2[:, 0] * d1[:, 1]
    # dP/dv, v running down the picture, times |det|: only its direction counts.
    down = (e2 * d1[:, :1] - e1 * d2[:, :1]) * np.sign(det)[:, None]
    area = np.linalg.norm(np.cross(e1, e2), axis=1) * (det != 0)
    good = 0.0
    for k in range(3):
        corner = face[:, k]
        b = np.cross(normal[corner], tangent[corner, :3]) * tangent[corner, 3:4]
        good += float(area[np.einsum("ij,ij->i", b, down) > 0].sum())
    return good / (3 * float(area.sum()))


def main(paths: list[str]) -> int:
    if not paths:
        print(__doc__)
        return 2
    for path in paths:
        share = down_share(Path(path).read_bytes())
        word = "down" if share > 0.9 else "up" if share < 0.1 else "mixed"
        print(f"{word:5} {share:6.3f}  {path}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
