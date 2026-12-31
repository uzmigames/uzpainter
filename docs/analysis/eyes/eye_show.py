# ruff: noqa: E501
"""Today's eyes and the new ones on the same head, in the same light, from the same place. Assets3D is only read.
    python docs/analysis/eyes/eye_show.py maps [program] [size]   runs `eye` on assets/eyes/*.json, into tmp/scratch (no new folder)
    python docs/analysis/eyes/eye_show.py draw head [size] [today,new] [near,side,face,macro]   writes tmp/scratch/eye_show_<head>.npz and .jpg
    python docs/analysis/eyes/eye_show.py sheet              writes the pictures of this folder
numba: PYTHONPATH=<Assets3D>/Tools/uv-relax-lib; PYTHONDONTWRITEBYTECODE=1."""

import json
import os
import subprocess
import sys

import cv2
import numpy as np
from eye_draw import Glb, Part, Scene
from eye_pieces import fit
from scipy.sparse import coo_matrix
from scipy.sparse.csgraph import connected_components

HERE, A = "tmp/scratch/eye_", "G:/UzmiGames/Assets3D/Creatures/"
SETS = (
    "glutton",
    "llama",
    "goatfiend",
)  # assets/eyes/<set>.json, the only place with their settings
PROGRAM = "zig-out/bin/UzPainter.exe"
# balls: middle and radius; views: what, point off the ball's middle, yaw, pitch, height of the picture (metres)
HEADS = {
    "glutton": dict(
        file=A + "Demons/Abyssal Glutton/Final/SKM_AbyssalGlutton.glb",
        parts=["Body"],
        R=0.0327,
        balls=[(-0.0890, 2.7189, 0.1807), (0.0714, 2.7239, 0.1772)],
        spec=dict(
            yaw=10,
            pitch=-3,
            bulge=0.17,
            edge=2.8,
            flesh=(158, 60, 52),
            lash=0.7,
            knob=(0.13, 0.12, 0.07),
            flesh_knob=(190, 88, 78),
        ),
        near=0.058,
        side=(-34, 4),
        face=((-0.008, 2.70, 0.2), 0, 0, 0.74),
    ),
    "goatfiend": dict(
        file=A + "Demons/Abyssal Goatfiend/Final/SKM_AbyssalGoatfiend.glb",
        parts=["Body"],
        R=0.0219,
        balls=[(0.0963, 2.7026, 0.1395), (-0.0896, 2.7013, 0.1495)],
        spec=dict(yaw=50, pitch=2, bulge=0.13, edge=2.2, flesh=(70, 24, 20), lash=0.6, glow=0.5),
        near=0.050,
        side=(68, 3),
        front=34,
        face=((0.003, 2.68, 0.15), 0, 0, 0.62),
    ),
}


HEADS["llama"] = dict(
    folder=A + "Mounts/Llama/",
    R=0.0247,
    balls=[(0.0733, 1.6687, 0.5987), (-0.0733, 1.6687, 0.5987)],
    spec=dict(
        yaw=68,
        pitch=-6,
        bulge=0.10,
        edge=2.4,
        flesh=(58, 38, 32),
        lash=0.6,
        knob=(0.20, 0.18, 0.07),
        flesh_knob=(92, 56, 50),
    ),
    near=0.058,
    side=(38, 4),
    front=70,
    face=((0.0, 1.66, 0.62), 30, 0, 0.62),
)


def paint(program, size):
    """The maps of the C++ program."""
    for k in SETS:
        command = [
            os.path.abspath(program),
            "eye",
            f"assets/eyes/{k}.json",
            "--out",
            "tmp/scratch",
            "--size",
            str(size),
        ]
        subprocess.run(command, check=True, stdout=subprocess.DEVNULL)


def load(name):
    """The maps that `paint` wrote, and all settings of the eye: the report holds the defaults too."""
    with open(f"assets/eyes/{name}.json", encoding="utf-8") as file:
        start = "tmp/scratch/" + json.load(file)["name"]
    with open(start + "_eye-report.json", encoding="utf-8") as file:
        settings = json.load(file)["settings"]
    roles = {"colour": "BaseColor", "normal": "Normal", "orm": "ORM"}
    return {
        k: cv2.imread(f"{start}_{role}.png")[..., ::-1].copy() for k, role in roles.items()
    }, settings


def split(p, t, balls, R):
    """The triangles of the old balls, one list per ball, and all others."""
    _, w = np.unique(np.round(p, 6), axis=0, return_inverse=True)
    w = w.reshape(-1)
    q = w[t]
    c = connected_components(
        coo_matrix(
            (np.ones(len(q) * 2), (np.r_[q[:, 0], q[:, 1]], np.r_[q[:, 1], q[:, 2]])),
            shape=(w.max() + 1,) * 2,
        ),
        False,
    )[1][w][t[:, 0]]
    old = np.zeros(len(t), bool)
    for i in np.unique(c[(np.abs(p[t[:, 0], None] - np.array(balls)).max(-1) < R * 1.3).any(1)]):
        b = p[t[c == i]].reshape(-1, 3)
        size, mid = np.ptp(b, 0), (b.min(0) + b.max(0)) / 2
        if (
            np.abs(mid - np.array(balls)).max(-1).min() < R * 0.12
            and 0.75 * R < size.max() / 2 < 1.25 * R
            and size.max() < 1.6 * size.min()
        ):
            old |= c == i
    return old


def llama(folder):
    """The Llama is still being made: its mesh is taken from the kept UV files (Z up), its maps from the last paint."""
    for k in ("Head", "Eyes"):
        z = np.load(f"{folder}Docs/analysis/uv/Llama-{k}-UV-1.npz")
        co, tri = z["co"][:, [0, 2, 1]] * [1, 1, -1], z["tri"]
        n = np.zeros_like(co)
        face = np.cross(co[tri[:, 1]] - co[tri[:, 0]], co[tri[:, 2]] - co[tri[:, 0]])
        for i in range(3):
            np.add.at(n, tri[:, i], face)
        n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-20)
        uv = z["uv"].reshape(-1, 2) * [1, -1.0] + [0, 1]
        maps = {
            a: cv2.imread(f"{folder}Temp/paint/live/{k}_{b}.png")[..., ::-1]
            for a, b in (("colour", "BaseColor"), ("normal", "Normal"), ("orm", "ORM"))
        }
        yield (
            co[tri].reshape(-1, 3),
            n[tri].reshape(-1, 3),
            uv,
            np.arange(tri.size).reshape(-1, 3),
            maps,
        )


def read(name):
    H = HEADS[name]
    if "folder" in H:
        return H, list(llama(H["folder"]))
    g = Glb(H["file"])
    return H, [(p, n, uv, t, g.maps(m)) for p, n, uv, t, m in g.parts(H["parts"])]


def scenes(name):
    H, parts = read(name)
    maps, S = load(name)
    today, rest = [], []
    for p, n, uv, t, m in parts:
        old = split(p, t, H["balls"], H["R"])
        print(name, "old ball triangles", old.sum(), "of", len(t), flush=True)
        today.append(Part(p, n, uv, t, m))
        rest.append(Part(p, n, uv, t[~old], m))
    P = np.concatenate([a.p for a in rest])
    off = np.cumsum([0] + [len(a.p) for a in rest])
    T = np.concatenate([a.t + o for a, o in zip(rest, off, strict=False)])
    N = np.concatenate([a.n for a in rest])
    for i, c in enumerate(H["balls"]):
        spec = {**H["spec"], "yaw": H["spec"]["yaw"] * np.sign(c[0])}
        near = (np.abs(P[T].mean(1) - np.array(c)) < H["R"] * 10).all(1)
        more, numbers = fit(P, N, T[near], np.array(c), H["R"], spec, maps, S, bool(i))
        rest += more
        print(numbers, flush=True)
    return H, Scene(today, 1.2e-3), Scene(rest, 1.2e-3)


def sheet():
    """The pictures for the owner, from what `draw` left: before-after.jpg, one large picture per creature, and the maps."""

    def text(im, words, x=10, y=22, size=0.52):
        for c, dx, dy in ((0, -1, 0), (0, 1, 0), (0, 0, -1), (0, 0, 1), (0, 1, 1), (255, 0, 0)):
            cv2.putText(
                im,
                words,
                (x + dx, y + dy),
                cv2.FONT_HERSHEY_SIMPLEX,
                size,
                (c,) * 3,
                1,
                cv2.LINE_AA,
            )

    def save(file, im, limit=590_000):
        for q in range(93, 40, -3):
            data = cv2.imencode(".jpg", im[..., ::-1], [1, q])[1]
            if len(data) < limit:
                break
        data.tofile("docs/analysis/eyes/" + file)
        print(file, im.shape, len(data) // 1024, "KB, quality", q)

    def fit_(im, w, h):
        return cv2.resize(im, (w, h), interpolation=cv2.INTER_AREA)

    rows, W, h = [], 480, 360
    for name, middle in (("glutton", 0.5), ("goatfiend", 0.5), ("llama", 0.56)):
        z = np.load(HERE + "show_" + name + ".npz")
        x = int(W * middle) - W // 4
        far = [fit_(z[k + "_face"], W, h)[:, x : x + W // 2].copy() for k in ("today", "new")]
        far[1][:, :2] = 90
        cells = [
            fit_(z["today_near"], W, h),
            fit_(z["new_near"], W, h),
            fit_(z["new_side"], W, h),
            np.hstack(far),
        ]
        for c, t in zip(
            cells,
            (name.capitalize() + ": today", "new, close", "new, three-quarter", "at 2 m: today"),
            strict=False,
        ):
            text(c, t)
        text(cells[3], "new", W // 2 + 10)
        rows.append(np.hstack(cells))
        big = [z[k] for k in ("today_near", "new_near", "today_side", "new_side")]
        big = [fit_(b, 800, 600) for b in big]
        for c, t in zip(
            big,
            ("today, close", "new, close", "today, three-quarter", "new, three-quarter"),
            strict=False,
        ):
            text(c, t, 14, 30, 0.7)
        save(name + ".jpg", np.vstack([np.hstack(big[:2]), np.hstack(big[2:])]))
    save("before-after.jpg", np.vstack(rows))
    save("maps.jpg", np.hstack([fit_(load(k)[0]["colour"], 800, 800) for k in SETS]))


def main():
    if sys.argv[1] == "sheet":
        return sheet()
    if sys.argv[1] == "maps":
        size = [int(k) for k in sys.argv[2:] if k.isdigit()] or [1024]
        return paint(([k for k in sys.argv[2:] if not k.isdigit()] or [PROGRAM])[0], size[0])
    name, h = sys.argv[2], int(sys.argv[3]) if len(sys.argv) > 3 else 300
    H, today, new = scenes(name)
    c = np.array(H["balls"][0])
    grid = 2 if h < 400 else 3
    w = h * 4 // 3
    front = H.get("front", 0)
    f = H["face"]
    which, views = (
        (sys.argv[k].split(",") if len(sys.argv) > k else d)
        for k, d in ((4, ["today", "new"]), (5, ["near", "side", "face"]))
    )
    try:
        old = np.load(HERE + "show_" + name + ".npz")
        out = {k: old[k] for k in old.files if old[k].shape[0] == h}
    except OSError:
        out = {}
    at = dict(
        near=(c, front, 0, H["near"]),
        side=(c, *H["side"], H["near"]),
        macro=(H.get("macro", c), front, 0, H["near"] * 0.55),
        face=f,
    )
    for k, s in (("today", today), ("new", new)):
        if k in which:
            for v in views:
                out[k + "_" + v] = s.draw(*at[v], (w, h), grid)
    np.savez(HERE + "show_" + name + ".npz", **out)
    rows = [
        np.hstack([out[k + "_" + v] for v in views])
        for k in ("today", "new")
        if all(k + "_" + v in out for v in views)
    ]
    cv2.imwrite(HERE + "show_" + name + ".jpg", np.vstack(rows)[..., ::-1], [1, 93])


if __name__ == "__main__":
    main()
