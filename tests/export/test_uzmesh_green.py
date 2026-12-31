"""`tools.consumers.uzmesh_green` on a square written here: which way its bitangent points."""

import struct

import pytest

from tools.consumers.uzmesh_green import down_share


def square(sign: float) -> bytes:
    """A square facing +Z whose picture stands upright: v runs down while y runs up."""
    at = [(0, 0), (1, 0), (1, 1), (0, 1)]
    rows = b"".join(struct.pack("<12f", x, y, 0, 0, 0, 1, x, 1 - y, 1, 0, 0, sign) for x, y in at)
    head = struct.pack("<4s11I16x", b"UZMS", 2, 0, 1, 1, 4, 6, 48, 2, 128, 320, 0)
    tables = struct.pack("<3If", 0, 0, 1, 1.0) + struct.pack("<4I", 0, 0, 6, 0)
    return (head + tables).ljust(128, b"\0") + rows + struct.pack("<6H", 0, 1, 2, 0, 2, 3)


@pytest.mark.parametrize(("sign", "share"), [(1.0, 0.0), (-1.0, 1.0)])
def test_the_sign_of_the_tangent_turns_the_bitangent(sign: float, share: float) -> None:
    assert down_share(square(sign)) == share


def test_another_file_is_refused() -> None:
    with pytest.raises(ValueError, match=r"not a \.uzmesh"):
        down_share(b"glTF" + bytes(64))
