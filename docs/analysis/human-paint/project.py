"""The colour of our own approved head views, laid on the mesh per texel, without their lamp.

    python docs/analysis/human-paint/project.py cameras   writes tmp/scratch/skin_cam.json
    python docs/analysis/human-paint/project.py lay       writes tmp/scratch/skin_lay.npz

A camera is (az, el, roll, x, y, pixels a mm, 1000 / distance in mm): az 0 is the front, 90 his
left side."""

import json
import sys
from pathlib import Path
from typing import Any

import cv2
import numpy as np
from place import Array, Sheet, fragments, glb, unit
from scipy.interpolate import RBFInterpolator
from scipy.ndimage import map_coordinates
from scipy.optimize import least_squares, nnls
from scipy.spatial import cKDTree

MAN = Path("G:/UzmiGames/Assets3D/Races/Humans")
BASE = MAN / "Docs/sources/base"
VIEWS = MAN / "Concept/Parts"
OUT = Path("tmp/scratch")
MIDDLE = np.array([0, 1690.0, 0])  # the point a camera turns about, mm
START = {
    "Front-v2": (0, 0, 0, 627, 510, 4.4, 0.5),
    "ThreeQuarter-v1": (32, 0, 0, 640, 510, 4.4, 0.5),
    "Left-v2": (90, 0, 0, 640, 510, 4.4, 0.5),
    "Back-v1": (180, 0, 0, 627, 510, 4.4, 0.5),
}
# where the corners of eyes and mouth, the tip of the nose and the ears are seen in the views
SEEN = {
    "Front-v2": dict(
        eye_out_L=(822, 493), eye_in_L=(708, 507), eye_out_R=(437, 493), eye_in_R=(552, 507),
        mouth_L=(752, 799), mouth_R=(503, 799), nose=(627, 640),
    ),
    "ThreeQuarter-v1": dict(
        eye_out_L=(690, 498), eye_in_L=(562, 507), eye_out_R=(318, 498), eye_in_R=(427, 505),
        mouth_L=(608, 793), mouth_R=(372, 790), ear_L=(985, 460),
    ),
    "Left-v2": dict(
        eye_out_L=(388, 498), mouth_L=(320, 805), nose=(158, 650),
        ear_L=(800, 450),
    ),
    "Back-v1": {},
}  # fmt: skip


# where our mesh has a feature (x, y) and where the picture has it: the picture is bent by them.
# The front has them on his left half only, the other half is the mirror of it
BEND = {
    "Front-v2": [
        (698, 499, 703, 507), (727, 483, 727, 485), (759, 474, 760, 474), (792, 480, 792, 483),
        (820, 497, 819, 503), (730, 502, 730, 513), (761, 511, 760, 516), (793, 513, 793, 514),
        (785, 540, 775, 547), (782, 572, 780, 585), (716, 650, 716, 655), (680, 670, 680, 675),
        (627, 698, 627, 700), (765, 800, 753, 803), (627, 778, 627, 791), (663, 775, 663, 790),
        (697, 780, 697, 792), (732, 790, 728, 796), (627, 762, 627, 777), (664, 757, 652, 770),
        (699, 767, 697, 782), (734, 781, 730, 792), (627, 811, 627, 819), (662, 811, 662, 817),
        (697, 808, 695, 812), (731, 804, 728, 805), (627, 640, 627, 640), (770, 690, 770, 690),
    ],
    "Left-v2": [
        (435, 517, 427, 507), (332, 512, 330, 515), (347, 575, 355, 585), (277, 685, 290, 685),
        (158, 650, 158, 650), (225, 702, 222, 702), (337, 804, 327, 812), (246, 783, 230, 791),
        (222, 771, 215, 767), (234, 820, 220, 822), (245, 860, 232, 855), (400, 640, 400, 640),
    ],
    "Back-v1": [],
}  # fmt: skip
HOLD = [(x, y) for x in (0, 320, 620, 940, 1250) for y in (0, 300, 900, 1250)]  # does not move


def basis(cam: Any) -> Array:
    """Rows: right, up, back of a camera."""
    a, e, r = np.radians(cam[:3])
    back = np.array([np.sin(a) * np.cos(e), np.sin(e), np.cos(a) * np.cos(e)])
    right = np.array([np.cos(a), 0, -np.sin(a)])
    up = np.cross(back, right)
    right, up = right * np.cos(r) + up * np.sin(r), up * np.cos(r) - right * np.sin(r)
    return np.stack([right, up, back])


def seen(cam: Any, at: Array) -> Array:
    """Pixels (x, y) of points in mm, and how near they are (mm towards the camera)."""
    q = (at - MIDDLE) @ basis(cam).T
    k = cam[5] / (1 - q[:, 2] * cam[6] / 1000)
    return np.stack([cam[3] + q[:, 0] * k, cam[4] - q[:, 1] * k, q[:, 2]], 1)


def body() -> tuple[Array, Array, Array, Array, Array]:
    """The base man in mm, and which triangles lie on the sheet of the head."""
    p, n, uv, tri = glb(BASE / "base-man-2.glb", "Body")
    z = np.load(BASE / "base-uv.npz")
    return p * 1000, n, uv, tri, np.tile(z["sheet"], 32) == 0


def marks(p: Array) -> dict[str, Array]:
    """The same named points on the mesh."""
    h = np.load(BASE.parent / "body/common-head.npz")
    lid, lip = h["lid_up"] * 1000, h["lip_line"] * 1000
    head = p[p[:, 1] > 1600]
    ear = head[(head[:, 0] > 80) & (head[:, 2] < 20)]
    nose = head[(np.abs(head[:, 0]) < 10) & (head[:, 1] > 1630) & (head[:, 1] < 1680)]
    got = {
        "eye_in_L": lid[lid[:, 0].argmin()],
        "eye_out_L": lid[lid[:, 0].argmax()],
        "mouth_L": lip[lip[:, 0].argmax()],
        "nose_L": nose[nose[:, 2].argmax()] * [0, 1, 1],
        "ear_L": ear[ear[:, 1].argmax()],
    }
    got |= {k[:-1] + "R": v * [-1, 1, 1] for k, v in got.items()}
    return got | {"nose": got["nose_L"]}


def concept(name: str) -> Array:
    """One approved view, sRGB 0 to 1."""
    got: Any = cv2.imread(str(VIEWS / f"Human-Male-Common-Head-{name}.png"))
    return got[..., ::-1].astype(np.float32) / 255


def figure(view: Array) -> Array:
    """Where the head stands on the grey ground of a view."""
    lab = cv2.cvtColor(view, cv2.COLOR_RGB2LAB)
    skin: Any = ((lab[..., 1] + lab[..., 2]) > 7).astype(np.uint8)
    skin = cv2.morphologyEx(skin, cv2.MORPH_CLOSE, np.ones((25, 25), np.uint8))
    _, part, stat, _ = cv2.connectedComponentsWithStats(skin)
    return part == 1 + stat[1:, 4].argmax()


def edges(x: Array, y: Array, rows: Array) -> Array:
    """The left and right end of a cloud of points in each row (nan: none)."""
    k = np.digitize(y, rows) - 1
    good = (k >= 0) & (k < len(rows) - 1)
    low, top = np.full(len(rows) - 1, np.inf), np.full(len(rows) - 1, -np.inf)
    np.minimum.at(low, k[good], x[good])
    np.maximum.at(top, k[good], x[good])
    return np.stack([low, top], 1)


def fit(name: str, cloud: Array, point: dict[str, Array]) -> tuple[Array, Array]:
    """The camera of a view by its outline above the jaw and the named points."""
    mask = figure(concept(name))
    y, x = np.nonzero(mask)
    rows = np.arange(y.min() + 4, 860, 6)
    want = edges(x + 0.5, y + 0.5, rows)
    top = y.min()
    names = list(SEEN[name])
    at = np.array([point[k] for k in names]).reshape(-1, 3)
    to = np.array([SEEN[name][k] for k in names]).reshape(-1, 2)

    def off(c: Array) -> Array:
        far = 50 * min(c[6], 0)  # a camera has a place: no lens wider than flat
        q = seen(c, cloud)
        side = np.nan_to_num(edges(q[:, 0], q[:, 1], rows) - want, nan=0, posinf=50, neginf=-50)
        soft = np.concatenate([side.ravel() * 0.35, [q[:, 1].min() - top]])
        spot = (seen(c, at)[:, :2] - to).ravel() * 2
        return np.concatenate([soft, spot, [c[1], c[2], far]])

    step = np.array([0.3, 0.3, 0.2, 1, 1, 0.01, 0.05])
    s0 = np.array(START[name], float)
    got = least_squares(
        lambda k: off(s0 + k * step), np.zeros(7), loss="soft_l1", f_scale=6, diff_step=1, x_scale=5
    )
    cam = s0 + got.x * step
    return cam, np.c_[seen(cam, at)[:, :2] - to]


def drawn(cam: Any, p: Array, n: Array, tri: Array, size: int = 1254) -> tuple[Array, Array]:
    """Depth (-1e9: nothing) and normal of the mesh as a camera sees it."""
    q = seen(cam, p)
    a, b = (q[tri[:, i], :2] - q[tri[:, 0], :2] for i in (1, 2))
    tri = tri[a[:, 0] * b[:, 1] < a[:, 1] * b[:, 0]]
    deep, way = np.full((size, size), -1e9), np.zeros((size, size, 3), np.float32)
    for t, y, x, w in fragments(q[tri][:, :, :2], size, size):
        d = (q[tri[t], 2] * w).sum(1)
        o = np.argsort(d)
        t, y, x, w, d = t[o], y[o], x[o], w[o], d[o]
        k = d >= deep[y, x]
        deep[y[k], x[k]] = d[k]
        way[y[k], x[k]] = unit(np.einsum("nij,ni->nj", n[tri[t[k]]], w[k]))
    k = deep > -1e8
    return deep, np.where(k[..., None], way, 0)


def cameras() -> None:
    p, n, _, tri, _ = body()
    tri = tri[(p[tri][:, :, 1] > 1500).all(1)]
    head = p[tri].mean(1)
    cloud = head[head[:, 1] > 1575]
    got, row = {}, []
    for name in START:
        cam, miss = fit(name, cloud, marks(p))
        got[name] = cam.round(4).tolist()
        print(name, cam.round(2), "mm off:", (miss / cam[5]).round(1).tolist())
        _, way = drawn(cam, p, n, tri)
        clay = np.clip(way @ unit(np.array([0, 0.5, 0]) + basis(cam)[2] * 0.8), 0, 1)
        view = concept(name)
        line = cv2.Canny((clay * 255).astype(np.uint8), 60, 140) > 0
        both = view.copy()
        both[line] = [0, 1, 0]
        row.append(np.vstack([both, np.repeat(clay[..., None], 3, 2)]))
    (OUT / "skin_cam.json").write_text(json.dumps(got, indent=1))
    sheet = (np.hstack(row)[..., ::-1] * 255).astype(np.uint8)
    cv2.imwrite(str(OUT / "skin_t.jpg"), sheet[::2, ::2], [1, 90])


def bend(name: str, q: Array) -> Array:
    """Pixels of the mesh to pixels of the picture."""
    pair: list[Any] = [*BEND[name], *((x, y, x, y) for x, y in HOLD)]
    if name.startswith("Front"):
        pair += [(1254.3 - a, b, 1254.3 - c, d) for a, b, c, d in BEND[name] if a > 628]
    a = np.array(pair, float)
    move = RBFInterpolator(a[:, :2], a[:, 2:] - a[:, :2], kernel="linear", smoothing=0.5)
    grid = np.stack(np.meshgrid(np.arange(0, 1264, 8.0), np.arange(0, 1264, 8.0)), -1)
    flow = move(grid.reshape(-1, 2)).reshape(*grid.shape)
    at = [np.clip(q[:, 1], 0, 1253) / 8, np.clip(q[:, 0], 0, 1253) / 8]
    return q[:, :2] + np.stack([map_coordinates(flow[..., i], at, order=1) for i in (0, 1)], 1)


def ball(count: int) -> Array:
    """Even directions on a ball."""
    k = np.arange(count) + 0.5
    up = 1 - 2 * k / count
    turn = np.pi * (1 + 5**0.5) * k
    flat = np.sqrt(1 - up * up)
    return np.stack([flat * np.cos(turn), up, flat * np.sin(turn)], 1)


def open_sky(p: Array, n: Array, tri: Array, who: Array, way: Array) -> Array:
    """How much light each point `who` takes from each direction (n, directions), with shadow."""
    out = np.zeros((len(who), len(way)), np.float32)
    for j, d in enumerate(way):
        right = unit(np.cross([0.13, 1, 0.07], d))
        q = (p - MIDDLE) @ np.stack([right, np.cross(d, right), d]).T * [1.2, 1.2, 1] + [
            360,
            360,
            0,
        ]
        deep = np.full((720, 720), -1e9)
        for t, y, x, w in fragments(q[tri][:, :, :2], 720, 720):
            np.maximum.at(deep, (y, x), (q[tri[t], 2] * w).sum(1))
        x, y = (np.clip(q[who, i], 0, 719).astype(int) for i in (0, 1))
        free = np.clip((q[who, 2] + 4 - deep[y, x]) / 2, 0, 1)
        out[:, j] = np.clip(n[who] @ d, 0, 1) * free
    return out


def linear(a: Array) -> Array:
    return np.where(a <= 0.04045, a / 12.92, ((a + 0.055) / 1.055) ** 2.4).astype(np.float32)


def coded(a: Array) -> Array:
    a = np.clip(a, 0, 1)
    return np.where(a <= 0.0031308, a * 12.92, 1.055 * a ** (1 / 2.4) - 0.055).astype(np.float32)


def lines(light: Array) -> Array:
    """Dark lines .5 to 3 mm wide and longer than 5 mm, from the log light of a view."""
    best = np.zeros_like(light)
    for s in (1.8, 3.0, 5.0):
        g = cv2.GaussianBlur(light, (0, 0), s)
        xx, yy = cv2.Sobel(g, cv2.CV_32F, 2, 0), cv2.Sobel(g, cv2.CV_32F, 0, 2)
        xy = cv2.Sobel(g, cv2.CV_32F, 1, 1)
        root = np.sqrt((xx - yy) ** 2 / 4 + xy**2)
        best = np.maximum(best, ((xx + yy) / 2 + root - np.abs((xx + yy) / 2 - root)) * s * s / 4)
    _, part, stat, _ = cv2.connectedComponentsWithStats((best > 0.016).astype(np.uint8))
    long = np.hypot(stat[:, 2], stat[:, 3]) > 26
    keep = (long & (np.arange(len(long)) > 0))[part].astype(np.float32)
    return best * cv2.GaussianBlur(cv2.dilate(keep, np.ones((5, 5))), (0, 0), 1.5)


def high(sheet: Sheet) -> Array:
    """The sculpt our mesh was laid on, as mm above the mesh, .6 to 9 mm wide, without the ears."""
    h = np.load(BASE.parent / "body/common-head.npz")
    q, tri = (h["co"] * 1e-5 + h["origin"]) * 1000, h["tri"]
    f = np.cross(q[tri[:, 1]] - q[tri[:, 0]], q[tri[:, 2]] - q[tri[:, 0]])
    way = np.stack(
        [sum(np.bincount(tri[:, k], f[:, j], len(q)) for k in range(3)) for j in range(3)], 1
    )
    way = unit(way)
    _, i = cKDTree(q).query(sheet.at, workers=8, distance_upper_bound=4)
    good = i < len(q)
    i[~good] = 0
    cos = (way[i] * sheet.normal).sum(1)
    up = ((q[i] - sheet.at) * way[i]).sum(1) / np.maximum(cos, 0.5)
    good &= (cos > 0.6) & (np.abs(up) < 2.5) & (np.abs(sheet.at[:, 0]) < 76)
    share = sheet.blur(good.astype(np.float32), 2)
    up = np.where(good, up, 0).astype(np.float32)
    return (sheet.blur(up, 0.6) - sheet.blur(up, 9)) * np.clip(share * 4 - 3, 0, 1)


def lay() -> None:
    cams = json.loads((OUT / "skin_cam.json").read_text())
    p, n, uv, tri, mine = body()
    sheet = Sheet(p, n, uv, tri[mine], 4096)
    near_ = tri[(p[tri][:, :, 1] > 1400).all(1)]
    who = np.unique(tri[mine])
    way = ball(72)
    sky = np.zeros((len(p), len(way)), np.float32)
    sky[who] = open_sky(p, n, near_, who, way)
    whole = {
        k: np.zeros((len(sheet.t), c), np.float32)
        for k, c in (("lab", 3), ("fine", 1), ("line", 1))
    }
    much = dict.fromkeys(("lab", "fine"), 0.0)
    first: Any = None
    for name, flip in (("Front-v2", 1), ("Left-v2", 1), ("Left-v2", -1), ("Back-v1", 1)):
        cam, turn = cams[name], np.array([flip, 1, 1])
        view = concept(name)
        body_ = figure(view).astype(np.uint8)
        inner = cv2.distanceTransform(body_, cv2.DIST_L2, 5)
        out_ = cv2.distanceTransformWithLabels((inner < 5).astype(np.uint8), 2, 5, labelType=1)[1]
        table = np.zeros((out_.max() + 1, 3), np.float32)
        table[out_[inner >= 5]] = view[inner >= 5]
        view = linear(table[out_])  # the ground takes the colour of the nearest skin
        deep, _ = drawn(cam, p, n, near_)
        # the lamp: one strength a direction, so that open skin has one colour
        q = seen(cam, p[who])
        cos = n[who] @ basis(cam)[2]
        at = q[:, :2].astype(int).clip(0, 1253)
        front = (cos > 0.25) & (q[:, 2] > deep[at[:, 1], at[:, 0]] - 2)
        a = bend(name, q)
        grey = cv2.GaussianBlur(view @ np.array([0.21, 0.72, 0.07], np.float32), (0, 0), 6)
        seen_ = map_coordinates(grey, [a[:, 1], a[:, 0]], order=1, mode="nearest")
        y, x = p[who, 1], p[who, 0]
        beard = (y < 1660) & (y > 1560) & (np.abs(x) < 75) & (p[who, 2] > -20)
        clean = front & ~beard & ((y < 1755) | name.startswith("Back")) & (y > 1575)
        tie = np.sqrt(clean.sum()) * 0.08
        full = np.r_[sky[who][clean], np.eye(len(way)) * tie]
        light, _ = nnls(full.astype(float), np.r_[seen_[clean], np.zeros(len(way))])
        shade = sky @ light
        shade /= np.quantile(shade[who][clean], 0.6)
        print(
            name,
            flip,
            "light left in the skin:",
            np.std(np.log(seen_[clean] / np.maximum(shade[who][clean], 0.05))).round(3),
        )
        # every texel
        at3 = sheet.at * turn
        q = seen(cam, at3)
        cos = (sheet.normal * turn) @ basis(cam)[2]
        pix = np.clip(q[:, :2], 0, 1253).astype(int)
        free = np.clip((q[:, 2] - deep[pix[:, 1], pix[:, 0]] + 3) / 2, 0, 1)
        a = bend(name, q)
        side = p * turn
        back = shade
        if flip < 0:  # the mirror man takes the shade of the points across
            back = np.ones(len(p))
            back[who] = shade[who[cKDTree(p[who]).query(side[who])[1]]]
        dim = np.clip(sheet.lerp(back[:, None])[:, 0], 0.22, 1.35) ** 0.9

        def take(i: Array, a: Array = a) -> Array:
            return np.stack(
                [
                    map_coordinates(i[..., k], [a[:, 1], a[:, 0]], order=1, mode="nearest")
                    for k in range(i.shape[2])
                ],
                1,
            )

        log = np.log(view @ np.array([0.21, 0.72, 0.07], np.float32) + 0.01)
        band = cv2.GaussianBlur(log, (0, 0), 0.7) - cv2.GaussianBlur(log, (0, 0), 9)
        extra = take(np.dstack([band, lines(log)]).astype(np.float32))
        got = coded(take(view) / dim[:, None])
        lab = cv2.cvtColor(got[None], cv2.COLOR_RGB2LAB)[0]
        edge = np.clip((map_coordinates(inner, [a[:, 1], a[:, 0]], order=1) - 4) / 14, 0, 1)
        w = free * edge * np.clip((cos - 0.2) / 0.8, 0, 1)
        if first is None:
            first = (lab, w)
        else:
            both = (w > 0.25) & (first[1] > 0.25)
            if both.sum() > 5000:
                shift = np.median(first[0][both] - lab[both], 0)
                print("  brought to the front by", shift.round(1))
                lab += shift
        for key, value, sharp in (("lab", lab, 3), ("fine", extra[:, :1], 10)):
            v = (w**sharp)[:, None]
            whole[key] += value * v
            much[key] = much[key] + v
        whole["line"] = whole["line"] + extra[:, 1:] * (w**10)[:, None]
    for key in whole:
        whole[key] /= np.maximum(much["lab" if key == "lab" else "fine"], 1e-7)
    np.savez(
        OUT / "skin_lay.npz",
        sure=np.asarray(much["lab"])[:, 0],
        sky=sheet.lerp(sky.sum(1)[:, None])[:, 0],
        high=high(sheet),
        lab=whole["lab"],
        fine=whole["fine"][:, 0],
        line=whole["line"][:, 0],
    )
    pic = sheet.picture(np.c_[cv2.cvtColor(whole["lab"][None], cv2.COLOR_LAB2RGB)[0]])
    ink = np.dstack([sheet.picture(np.clip(whole["line"][:, 0] * 8, 0, 1))] * 3)
    cv2.imwrite(
        str(OUT / "skin_t.jpg"),
        (np.hstack([pic, ink])[1700::4, ::4, ::-1] * 255).clip(0, 255),
        [1, 92],
    )


if __name__ == "__main__":
    {"cameras": cameras, "lay": lay}[sys.argv[1]]()
