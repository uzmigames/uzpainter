"""Copies alphas of UzMesh into the library of the program, and writes the list of the library.

The pictures are the studio's own (`assets/alphas/library.provenance.json`) and are copied byte by
byte; the descriptions lose what only UzMesh reads. The program never looks into that folder.

    python -m tools.images.take_alphas <folder of the library> [alphas of UzMesh]

Without the second folder only `library.json` is written again: every alpha with its SHA-256.
"""

from __future__ import annotations

import hashlib
import json
import sys
from pathlib import Path

# Left out: weak pictures, edges that show where they repeat, and parts of a body to sculpt.
LEFT_OUT = {
    "Crossing_Wrinkles",
    "Eye_Inner_Corner",
    "Grained_Hide",
    "Horn_Rings",
    "Lips_Close",
    "Navel",
    "Plain_Stitches",
    "Quilted_Felt",
    "Scute_Shank",
    "Single_Scale",
    "Stitched_Seam",
}
KEYS = ("name", "title", "kind", "use", "width_mm", "length_mm", "low_mm", "high_mm", "tiles")
# Where the words of UzMesh speak of its own commands: the same for a paint plan.
USES = {
    "Laid_Rope": "A cord of laid strands along a line. Do not take it round a bend tighter than "
    "the cord is wide.",
    "Scratches": "Scratches of use on metal, horn or leather, all over a region or once at a "
    "point. They lean one way: turn it, or the same way shows everywhere.",
    "Bolt": "A hexagon bolt with its washer: on plates, hinges, machines and armour. Turn each a "
    "little, or a row of them looks copied.",
    "Rivet": "One rivet head, at a point or in a row along a line with 'step_mm'.",
    "Rivet_On_Washer": "A hammered rivet with a round head on a loose washer, at a point or in a "
    "row. Scale it to the plate.",
    "Stud_Pyramid": "A pointed square stud on its plate, at a point or in rows: gauntlets, belts, "
    "gates.",
    "Feather_Wing_Large": "A long flight feather, bent to one side, with a strong shaft and two "
    "splits in its narrow vane. For the outer rows of a wing; mirrored for the other wing.",
    "Acanthus_Half": "Half an acanthus leaf that bends away from its narrow side: along a frame or "
    "a corner, mirrored for its pair.",
    "Crescent_Moon": "A crescent moon with a sleeping face that looks to the right: a badge, a "
    "pendant, the middle of a shield.",
    "Rosette_Six": "Six curved petals that turn about a knob, each over the next: wheels, shields, "
    "the end of a hilt.",
    "Scroll_S": "One S with a volute at each end and husks that leave its back: brackets, hilts, "
    "borders.",
    "Scroll_With_Flower": "A shoot that rolls up around an open flower, on wood, stone or metal.",
    "Scroll_With_Leaves": "A carved scroll with leaves, on wood, stone or metal.",
    "Sun_With_Face": "A sun with a calm face and sixteen flames; it goes with Crescent_Moon.",
    "Row_Fin_Scales": "Scales that grow smaller and turn outward toward the root of a fin. Lay the "
    "small side on the fin.",
    "Scale_Field": "Rows of even overlapping scales, all over a region or once as a patch.",
    "Fine_Pores": "Small pores for skin that is seen close, such as a face or a hand.",
    "Coarse_Pores": "Skin with large pores and creases, over a region of a body or a face.",
    "Oak_Ridges": "Rough oak bark with ridges along the picture, over a trunk or a limb. It "
    "repeats every 120 mm, so it is too coarse for small things.",
    "Frayed_Edge": "The torn edge of woven cloth whose cross threads hang loose, along a line: "
    "banners, rags, the hem of a ghost.",
    "Lapped_Seam": "The thick cut edge of one piece lies over the other and is held by a row of "
    "stitches, along a line: leather coats, boots, sacks.",
    "Teeth_Row": "Pointed teeth, no two alike, that stand in the swollen gum, along a line: jaws, "
    "maws, traps.",
}


def take(source: Path, library: Path) -> None:
    for file in sorted(source.glob("*/*/alpha.json")):
        about = json.loads(file.read_text(encoding="utf-8"))
        name = about["name"]
        if name in LEFT_OUT:
            continue
        kept = {key: about[key] for key in KEYS}
        for key in KEYS[4:8]:
            kept[key] = round(kept[key], 4)
        kept["use"] = USES.get(
            name, kept["use"].replace("rolled along a path or a line", "along a line")
        )
        for word in ("--", "stamp.", "uzmesh"):
            if word in kept["use"]:
                raise ValueError(f"{name}: its use speaks of a command of UzMesh: {kept['use']}")
        kept["source"] = about["source"]
        folder = library / about["kind"].replace(" ", "_") / name
        folder.mkdir(parents=True, exist_ok=True)
        (folder / "height.png").write_bytes((file.parent / "height.png").read_bytes())
        (folder / "alpha.json").write_bytes((json.dumps(kept, indent=2) + "\n").encode())


def listed(library: Path) -> int:
    """Writes `library.json`: every alpha by kind and name, with the SHA-256 of its picture."""
    alphas = {
        file.parent.relative_to(library).as_posix(): hashlib.sha256(
            (file.parent / "height.png").read_bytes()
        ).hexdigest()
        for file in sorted(library.glob("*/*/alpha.json"))
    }
    names = [key.split("/")[1] for key in alphas]
    if len(set(names)) != len(names):
        raise ValueError("two alphas have the same name")
    document = {"schema": "uzpainter/alpha-library/1", "alphas": alphas}
    (library / "library.json").write_bytes((json.dumps(document, indent=2) + "\n").encode())
    return len(alphas)


def main(arguments: list[str]) -> int:
    if len(arguments) not in (1, 2):
        print(__doc__)
        return 2
    library = Path(arguments[0])
    if len(arguments) == 2:
        take(Path(arguments[1]), library)
    print(f"{listed(library)} alphas in {library}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
