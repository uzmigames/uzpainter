"""`uzpainter.resource`: reference-shaped resource ids over the native project resources
(10 §4; decision 107; `python/FACADE.md` §5).

The reference program names a project resource `resource://project<N>/<name>?version=<sha1>.image`:
- `project<N>` is the session's N-th project created or opened (`state.Session.context`);
- the version is the SHA-1 of the imported file and `.image` (Tier 0 `fill-layer-readback` s16,
  `mask-stack` s7, `textureset-project-readback` s3-s4: equal to the SHA-1 of each fixture).

The native resource is named by its name and SHA-256. The facade computes the SHA-1 when it
imports a file and keeps it in the project Metadata context `uzpainter.facade` (key
`resource_sha1`), written in the same native transaction as the import, so the version survives
save and reopen. A binding keeps, for this session, the context of the identifier it was given
(the reference program's `textureset-project-readback` s11 after reopen); a reopened project's
resources read back in the new context.

Search (phase3.1_proc-backend-seam item 2.4, decision 324): `search(query)` answers from
UzPainter's own asset library only (`src/procedural/asset_library.h`), never with an invented
reference result. `s:uzpainter` lists the library by UzPainter names; a reference shelf (or none) is
answered only for an exact name `n:<name>=` that the library's internal alias table maps to a
certified (exact) asset, and raises `UnsupportedProcedural` for any other reference name. A result
is an `AssetResource`: its identifier is `resource://uzasset/<family>/<id>?version=<version>`
(the pinned `uzasset://<family>/<id>@<version>`), its GUI name the UzPainter name, and
`provenance()` its provenance record. Any other query form, and a shelf the script added, is a
release gap.

In a project of the production profile (decisions 433, 435) `search` first answers with the assets
UzPainter made to stand in for the names production scripts ask for (smart masks, grunges, the
Ambient Occlusion generator and the Blur filter): a `ProductionResource`, whose identifier carries
the name asked for in the context `uzproduction`, and whose `asset_url()` is the own asset it binds.
The identifier a script writes itself for one of them, `ResourceID("starter_assets", "blur/blur")`,
names the same asset. They are not the reference program's assets: every node that uses one is
listed as `uncertified` in the export receipt.

Resource reload and shelves (phase1.21, decision 110):
- `reload_modified_resources_async(filter)` delivers `ReloadResourcesStarted(filter)` before it
  returns True, then reloads on a worker thread and delivers `ReloadResourcesEnded(filter,
  reloaded_resources, resource_errors)` (Tier 0 `phase1-reload-resources`). A resource is modified
  when the bytes of the file it was imported from match none of the versions its name holds; the
  reload imports them as a new version under the same name and leaves every binding as it was
  ("this does not update the resources currently used in the project document"). The recorded
  alias controls retain distinct origins during the session; aliases restored with the same
  current version share the saved origin. Repeated reloads report the latest imported version
  as `old`, including after reopening (`p22b-reload-order-*`).
- Shelves are folders of user files the script adds (`Shelves.add`). `refresh` crawls the folder
  on a worker thread between `ShelfCrawlingStarted` and `ShelfCrawlingEnded`. The application and
  user shelves, whose the reference program names are unrecorded, and the resources of a shelf are
  release gaps.
"""

from __future__ import annotations

import contextlib
import dataclasses
import enum
import hashlib
import os
import re
import threading
from collections.abc import Iterator
from pathlib import Path
from typing import Any
from urllib.parse import parse_qs, urlsplit

import uzpainter_native

from uzpainter_facade import bitmap_defaults, event
from uzpainter_facade.state import (
    RESOURCE_KEY,
    RESOURCE_METADATA,
    RESOURCE_ORIGIN_KEY,
    SESSION,
    edits,
    one_transaction,
)

MODULE = "uzpainter.resource"
Usage = uzpainter_native.resource.Usage


class ResourceID:
    """An identifier of a resource: its context, name and version."""

    __slots__ = ("context", "name", "version")

    def __init__(self, context: str, name: str, version: str | None = None) -> None:
        self.context = context
        self.name = name
        self.version = version

    @classmethod
    def from_project(cls, name: str, version: str | None = None) -> ResourceID:
        """A ResourceID for a resource located in the current project."""
        return cls(SESSION.context(), name, version)

    @classmethod
    def from_url(cls, url: str) -> ResourceID:
        """A ResourceID from its `resource://context/name?version=...` URL."""
        parts = urlsplit(url)
        if parts.scheme != "resource":
            # The reference program's refusal (`p22b-host-resources` s13: an empty scheme names
            # nothing).
            raise ValueError(
                f"Invalid resource URL scheme {parts.scheme}. Only 'resource' scheme is allowed."
            )
        if parts.netloc == "uzasset":
            native = uzpainter_native.resource.ResourceID.from_url(url)
            return cls(native.context, native.name, native.version)
        versions = parse_qs(parts.query).get("version")
        return cls(parts.netloc, parts.path.lstrip("/"), versions[0] if versions else None)

    def url(self) -> str:
        """The resource URL."""
        if self.context == "uzasset":
            return str(
                uzpainter_native.resource.ResourceID(self.context, self.name, self.version).url()
            )
        query = f"?version={self.version}" if self.version else ""
        return f"resource://{self.context}/{self.name}{query}"

    def __eq__(self, other: object) -> bool:
        return isinstance(other, ResourceID) and (
            self.context,
            self.name,
            self.version,
        ) == (other.context, other.name, other.version)

    def __hash__(self) -> int:
        return hash((self.context, self.name, self.version))

    def __repr__(self) -> str:
        return f"ResourceID(context={self.context!r}, name={self.name!r}, version={self.version!r})"


class ObservedResourceID(ResourceID):
    """The ResourceID a reference recording observed for a snapshot source (decision 361): its
    parts and URL exactly as recorded. Provenance only: no call that resolves, imports, binds,
    searches or replaces a resource accepts it (`to_native` refuses it)."""

    __slots__ = ("_url",)

    def __init__(self, native: Any) -> None:
        super().__init__(str(native.context), str(native.name), str(native.version))
        self._url = str(native.url())

    def url(self) -> str:
        """The URL the recording observed, never rebuilt from the parts."""
        return self._url


def refuse_observed(identifier: Any) -> None:
    if isinstance(identifier, ObservedResourceID):
        raise ValueError(
            "an observed reference ResourceID is provenance only: it cannot resolve, import, bind, "
            "search or replace a resource"
        )


class Type(enum.Enum):
    """The kind of data a resource holds."""

    ABR_PACKAGE = "ABR_PACKAGE"
    BRUSH = "BRUSH"
    EXPORT = "EXPORT"
    FONT = "FONT"
    IMAGE = "IMAGE"
    PRESET = "PRESET"
    RESOURCE = "RESOURCE"
    SCRIPT = "SCRIPT"
    SHADER = "SHADER"
    SMART_MASK = "SMART_MASK"
    SMART_MATERIAL = "SMART_MATERIAL"
    SUBSTANCE = "SUBSTANCE"
    SUBSTANCE_PACKAGE = "SUBSTANCE_PACKAGE"
    VECTORIAL = "VECTORIAL"


class Resource:
    """A resource of the project."""

    __slots__ = ("_id", "_usage")

    def __init__(self, identifier: ResourceID, usage: Any) -> None:
        self._id = identifier
        self._usage = usage

    def identifier(self) -> ResourceID:
        return self._id

    def gui_name(self) -> str:
        return self._id.name

    def usages(self) -> list[Any]:
        return [self._usage]

    def type(self) -> Type:
        """The kind of the resource: the project's resources are the images it imported."""
        return Type.IMAGE

    def show_in_ui(self) -> None:
        raise uzpainter_native.UnsupportedInUzPainter(
            "uzpainter.resource.Resource.show_in_ui",
            "it highlights a resource in the reference program's assets window, which "
            "changes no texture, "
            "render or script-visible state, and UzPainter has no desktop UI",
            "Resource.identifier() to address the resource",
        )

    @staticmethod
    def retrieve(identifier: ResourceID) -> list[Resource]:
        """Resources that match an identifier, as a list (Tier 0 `resource-retrieve-cached-url`,
        both recordings): in the current project's context, the one resource the project holds
        under that name and version, else an empty list (an absent name, or a version the name
        does not hold); an identifier of another project's context, such as a URL cached before
        the project was reopened, raises `ValueError("invalid resource id")`. An identifier
        without a version, outside a project context or with no open project is unrecorded and
        raises `NotYetSupported` before anything is read."""
        if isinstance(identifier, Resource) or not isinstance(identifier, ResourceID):
            raise TypeError("the identifier must be a resource.ResourceID")
        refuse_observed(identifier)
        unrecorded = (
            "no open project"
            if not uzpainter_native.project.is_open()
            else "an identifier without a version"
            if identifier.version is None
            else "an identifier outside a project context"
            if PROJECT_CONTEXT.match(identifier.context) is None
            else None
        )
        if unrecorded is not None:
            raise uzpainter_native.NotYetSupported(
                f"Resource.retrieve of {unrecorded} is not recorded "
                "(Tier 0 resource-retrieve-cached-url records versioned project identifiers)"
            )
        if identifier.context != SESSION.context():
            raise ValueError("invalid resource id")
        known = facts()
        for native in uzpainter_native.resource.list_project_resources():
            fact = known.get(native.version)
            if native.name == identifier.name and fact and f"{fact[0]}.image" == identifier.version:
                usage = uzpainter_native.resource.resource_usage(native)
                if usage is None:
                    raise uzpainter_native.NotYetSupported(
                        f"Resource.retrieve of {identifier.url()}: the entry records no usage"
                    )
                return [Resource(from_native(native), getattr(Usage, usage))]
        return []

    def __repr__(self) -> str:
        return f"Resource({self._id!r})"


for _cls in (ResourceID, Resource, Type):
    _cls.__module__ = MODULE


# ── Native <-> facade identifiers ───────────────────────────────────────────────────────────────


def facts() -> dict[str, list[Any]]:
    """`{sha256: [sha1, colour image]}` of the resources the facade imported into the project."""
    value = uzpainter_native.project.Metadata(RESOURCE_METADATA).get(RESOURCE_KEY)
    return dict(value) if isinstance(value, dict) else {}


def version_of(sha256: str) -> str | None:
    """The reference program's version of the resource stored under `sha256`, when the facade
    imported it."""
    fact = facts().get(sha256)
    return f"{fact[0]}.image" if fact else None


# `{sha256: PNG descriptor}` of the bitmaps the facade imported (bitmap_defaults.describe_png of
# the imported bytes); a resource without one is unknown to the observed default domain.
DESCRIPTOR_KEY = "bitmap_descriptors"


_DESCRIPTOR_FIELDS = tuple(f.name for f in dataclasses.fields(bitmap_defaults.PngDescriptor))


def _descriptor(sha256: str, record: Any) -> bitmap_defaults.PngDescriptor:
    """The descriptor a stored record holds; `ValueError` for anything malformed (a corrupt record
    is an error, never a miss that would select another default)."""
    malformed = ValueError(f"the bitmap descriptor recorded for {sha256} is malformed")
    if not isinstance(record, dict) or tuple(sorted(record)) != tuple(sorted(_DESCRIPTOR_FIELDS)):
        raise malformed
    chunks = record["chunks"]
    if not isinstance(chunks, list) or not all(type(c) is str for c in chunks):
        raise malformed
    numbers = [record[k] for k in _DESCRIPTOR_FIELDS if k not in ("chunks", "scanlines_verified")]
    if not all(type(v) is int for v in numbers) or type(record["scanlines_verified"]) is not bool:
        raise malformed
    return bitmap_defaults.PngDescriptor(**{**record, "chunks": tuple(chunks)})


def bitmap_descriptors() -> dict[str, dict[str, Any]]:
    """The stored descriptor map, every record validated: empty when the project holds none
    (legitimate absence); `ValueError` when the stored value or any record is malformed."""
    value = uzpainter_native.project.Metadata(RESOURCE_METADATA).get(DESCRIPTOR_KEY)
    if value is None:
        return {}
    if not isinstance(value, dict) or not all(isinstance(k, str) for k in value):
        raise ValueError("the stored bitmap descriptor map is malformed")
    for sha256, record in value.items():
        _descriptor(sha256, record)
    return dict(value)


def descriptor_of(sha256: str) -> bitmap_defaults.PngDescriptor | None:
    """The recorded PNG descriptor of the resource stored under `sha256`, or None when none was
    recorded; `ValueError` when the stored map or that record is malformed."""
    descriptors = bitmap_descriptors()
    if sha256 not in descriptors:
        return None
    return _descriptor(sha256, descriptors[sha256])


def is_colour_image(sha256: str) -> bool:
    """Whether the resource stored under `sha256` is an RGB or RGBA image."""
    fact = facts().get(sha256)
    return bool(fact and fact[1])


def from_native(native: Any, context: str | None = None) -> ResourceID:
    """The facade identifier of a native project resource id."""
    return ResourceID(context or SESSION.context(), native.name, version_of(native.version))


def to_native(identifier: Any) -> Any:
    """The native resource id a facade identifier names: by name, and by the reference program's
    version when it has one. `ResourceNotFoundError`, whose message is the identifier's URL as the
    reference program's (`p22b-host-resources` s14), when the project holds no such resource."""
    if isinstance(identifier, Resource):
        identifier = identifier.identifier()
    if not isinstance(identifier, ResourceID):
        raise TypeError("the resource must be a resource.ResourceID")
    refuse_observed(identifier)
    if identifier.context == PRODUCTION_CONTEXT:
        raise ValueError(f"{identifier.url()} is an own asset, not a project resource")
    known = facts()
    for native in uzpainter_native.resource.list_project_resources():
        if native.name != identifier.name:
            continue
        fact = known.get(native.version)
        if identifier.version is None or (fact and f"{fact[0]}.image" == identifier.version):
            return native
    raise uzpainter_native.ResourceNotFoundError(identifier.url())


# Chronological imports survive the native catalog's hash ordering and project reopen.
IMPORT_ORDER_KEY = "resource_import_order"


def reload_origins() -> dict[str, str]:
    """`{sha256: file}`: the shared origin restored when the project is reopened. The last
    import among names still holding that version supplies it; a name that advances to another
    version no longer supplies the old content's origin. Idempotent imports change nothing
    (`p22b-host-resources`: after reopen, s20 reloads `checker` and `checker-reload`, imported
    with equal bytes from two files, from the second file). Saved with the project."""
    value = uzpainter_native.project.Metadata(RESOURCE_METADATA).get(RESOURCE_ORIGIN_KEY)
    return dict(value) if isinstance(value, dict) else {}


def import_order() -> list[list[str]]:
    """`[name, sha256, file]` in import order, persisted in the import's transaction."""
    value = uzpainter_native.project.Metadata(RESOURCE_METADATA).get(IMPORT_ORDER_KEY)
    return list(value) if isinstance(value, list) else []


PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
PROCEDURAL_USAGES = (Usage.GENERATOR, Usage.SMART_MATERIAL)


# ── Module functions ────────────────────────────────────────────────────────────────────────────


@edits
def import_project_resource(
    file_path: str, resource_usage: Any, name: str | None = None, group: str | None = None
) -> Resource:
    """Import a resource into the current project."""
    if Path(file_path).suffix.lower() == ".sbsar":
        # Refused natively before the file is read: UnsupportedProcedural, reason "no runtime".
        uzpainter_native.resource.import_project_resource(file_path, resource_usage, name, group)
    try:
        data = Path(file_path).read_bytes()
    except OSError as error:
        raise uzpainter_native.ResourceNotFoundError(f"cannot read {file_path}: {error}") from error
    if resource_usage in PROCEDURAL_USAGES and data.startswith(PNG_SIGNATURE):
        # A bitmap is no procedural resource: the reference program refuses it before any change
        # (`p22b-host-resources` s6-s7). Other files of these usages stay NotYetSupported.
        usage = resource_usage.name.lower().replace("_", "")
        raise ValueError(f"Resource '{file_path}' is incompatible with usage '{usage}'.")
    sha1 = hashlib.sha1(data).hexdigest()
    sha256 = hashlib.sha256(data).hexdigest()
    colour = len(data) > 25 and data[25] in (2, 6)  # PNG IHDR colour type: RGB or RGBA
    held = {(n.name, n.version) for n in uzpainter_native.resource.list_project_resources()}
    descriptor = bitmap_defaults.describe_png(data)
    # Read and validated before anything changes: a malformed stored map refuses the import before
    # the native import, so a caught refusal leaves no committed resource.
    descriptors = bitmap_descriptors()
    with one_transaction("resource.import_project_resource"):
        native = uzpainter_native.resource.import_project_resource(
            file_path, resource_usage, name, group
        )
        # The native import reads the file again: a descriptor is recorded only when the bytes it
        # stored are the bytes described (same SHA-256), never stamped on other bytes.
        same_bytes = native.identifier().version == sha256
        metadata = uzpainter_native.project.Metadata(RESOURCE_METADATA)
        known = facts()
        if known.get(sha256) != [sha1, colour]:
            known[sha256] = [sha1, colour]
            metadata.set(RESOURCE_KEY, known)
        if descriptor is not None and same_bytes:
            # The PNG descriptor of exactly these bytes (bitmap_defaults.describe_png), by their
            # SHA-256, beside the older facts it leaves unchanged.
            record = dataclasses.asdict(descriptor)
            record["chunks"] = list(descriptor.chunks)
            if descriptors.get(sha256) != record:
                descriptors[sha256] = record
                metadata.set(DESCRIPTOR_KEY, descriptors)
        identifier = native.identifier()
        if (identifier.name, identifier.version) not in held:
            order = import_order()
            order.append([identifier.name, identifier.version, file_path])
            metadata.set(IMPORT_ORDER_KEY, order)
            latest = {name: version for name, version, _ in order}
            origins = reload_origins()
            for _, version, _ in order:
                origins.pop(version, None)
            for name, version, origin in order:
                if latest[name] == version:
                    origins[version] = origin
            metadata.set(RESOURCE_ORIGIN_KEY, origins)
    return Resource(from_native(native.identifier()), resource_usage)


def list_project_resources() -> list[ResourceID]:
    """The resources used in the current project, as the reference program documents them: those the
    layer stacks and mesh maps bind, and the environment map. An imported resource nothing uses is
    not listed (`p22b-host-resources` s9 and s31); the native `uzpainter_native.resource
    .list_project_resources` still holds every import. `ProjectError` with the reference program's
    message while no project is open (s27)."""
    if not uzpainter_native.project.is_open():
        raise uzpainter_native.ProjectError("No project loaded.")
    natives = list(uzpainter_native.resource.list_used_resources())
    environment = uzpainter_native.display.get_environment_resource()
    if environment is not None:
        natives.append(environment)
    used: dict[tuple[str, str], Any] = {}
    for native in natives:
        used.setdefault((native.name, native.version), native)
    return [from_native(native) for native in used.values()]


@edits
def update_layer_stack_resource(old_resource_id: Any, new_resource: Any) -> list[Any]:
    """Replace a resource in the layer stacks and mesh maps; returns the identifiers of the
    resources replaced, as the reference program documents and returns them
    (`phase1-resource-update` s12: the identifier given, once, when a binding used it). A mesh map
    bound to it then binds the new resource under its name (`phase1-mesh-map-update` s9-s11, both
    recordings), in the same transaction as the layer stacks; a mesh map bound to another name of
    the same bytes keeps it, and replacing a resource by itself replaces nothing
    (`p22b-mesh-map-alias-update` s8-s11, both recordings)."""
    from uzpainter_facade import textureset  # it imports this module

    old, new = to_native(old_resource_id), to_native(new_resource)
    if (old.name, old.version) == (new.name, new.version):
        return []
    with one_transaction("resource.update_layer_stack_resource"):
        mesh_maps = textureset.replace_mesh_map_resource(old, new_resource)
        changed = uzpainter_native.resource.update_layer_stack_resource(old, new)
    return [old_resource_id] if changed or mesh_maps else []


def show_resources_in_ui(resources: Any) -> None:
    raise uzpainter_native.UnsupportedInUzPainter(
        "uzpainter.resource.show_resources_in_ui",
        "it highlights resources in the reference program's assets window, which changes "
        "no texture, render or "
        "script-visible state, and UzPainter has no desktop UI",
        "resource.list_project_resources() to enumerate them",
    )


# ── Search over the asset library (decision 324) ────────────────────────────────────────────────

ASSET_CONTEXT = "uzasset"
# The terms of a query: runs of characters or backslash escapes, separated by unescaped blanks.
_QUERY_TERM = re.compile(r"(?:\\.|[^\s\\])+|\\$")
_ESCAPE = re.compile(r"\\(.)")


class AssetResource(Resource):
    """A resource of UzPainter's asset library, pinned at one version, with its provenance."""

    __slots__ = ("_record",)

    def __init__(self, record: dict[str, Any]) -> None:
        identifier = ResourceID(
            ASSET_CONTEXT, f"{record['family']}/{record['id']}", str(record["version"])
        )
        super().__init__(identifier, record["usage"])
        self._record = record

    def gui_name(self) -> str:
        return str(self._record["name"])

    def usages(self) -> list[Any]:
        member = getattr(Usage, str(self._usage), None)
        if member is None:
            raise uzpainter_native.NotYetSupported(
                f"resource.Usage.{self._usage} is a release gap (phase3.3_procedural-families)"
            )
        return [member]

    def type(self) -> Type:
        if self._usage in ("SMART_MASK", "SMART_MATERIAL"):
            return Type[str(self._usage)]
        return Type.SUBSTANCE

    def asset_url(self) -> str:
        """The pinned `uzasset://<family>/<id>@<version>` URL a project stores."""
        return str(self._record["url"])

    def parity_status(self) -> str:
        """`exact`, `calibrated` or `unavailable` (05-procedural-content.md §3)."""
        return str(self._record["status"])

    def provenance(self) -> dict[str, Any]:
        """The asset's provenance record (public sources, author, domain, corpus, parity)."""
        return dict(self._record["provenance"])

    def __repr__(self) -> str:
        return f"AssetResource({self._record['url']!r})"


# ── The production profile's own assets (decisions 433, 435) ────────────────────────────────────

PRODUCTION_CONTEXT = "uzproduction"
# The context of the resources reference ships: a script may write such an identifier itself.
STARTER_CONTEXT = "starter_assets"
# The `u:` values of a query (the reference program's documented examples) a production asset
# answers to, and the `Usage` member it has, by its own usage.
_PRODUCTION_USAGES = {
    "smartmask": ({"smartmask"}, "SMART_MASK"),
    "procedural": ({"procedural", "substance"}, "PROCEDURAL"),
    "generator": ({"generator"}, "GENERATOR"),
    "filter": ({"filter"}, "FILTER"),
}


class ProductionResource(Resource):
    """An own asset that stands in for a name a production script asks for."""

    __slots__ = ("_record",)

    def __init__(self, record: dict[str, Any]) -> None:
        super().__init__(ResourceID(PRODUCTION_CONTEXT, str(record["name"]), "1"), record["type"])
        self._record = record

    def usages(self) -> list[Any]:
        name = _PRODUCTION_USAGES[self._record["usage"]][1]
        member = getattr(Usage, name, None)
        if member is None:
            raise uzpainter_native.NotYetSupported(
                f"resource.Usage.{name} is a release gap (phase3.3_procedural-families)"
            )
        return [member]

    def type(self) -> Type:
        return Type[str(self._usage)]

    def asset_url(self) -> str:
        """The `uzasset://<family>/<id>@<version>` URL a project stores."""
        return str(self._record["url"])

    def __repr__(self) -> str:
        return f"ProductionResource({self._id.name!r}, {self.asset_url()!r})"


def production_url(identifier: Any, usage: str) -> str | None:
    """The own asset of `usage` (`_PRODUCTION_USAGES`) that `identifier` names: a production
    identifier, or a starter asset's whose name an own asset of that usage stands in for. None for
    any other identifier, and `ResourceNotFoundError` when the open project offers no such asset."""
    if not isinstance(identifier, ResourceID):
        return None
    if identifier.context == STARTER_CONTEXT and uzpainter_native.project.is_open():
        name = _starter_name(identifier.name)
        for record in uzpainter_native.resource._production_assets():
            if record["usage"] == usage and _starter_name(record["name"]) == name:
                return str(record["url"])
    if identifier.context != PRODUCTION_CONTEXT:
        return None
    for record in uzpainter_native.resource._production_assets():
        if record["name"] == identifier.name:
            if record["usage"] != usage:
                raise ValueError(f"{identifier.name} is a {record['usage']}, not a {usage}")
            return str(record["url"])
    raise uzpainter_native.ResourceNotFoundError(identifier.url())


def _starter_name(name: str) -> str:
    """A starter asset's name as its label: `mg_ambient_occlusion/mg_ambient_occlusion` (the package
    and the graph, `mg_` marking a mask generator) is "ambient occlusion"."""
    return name.rsplit("/", 1)[-1].lower().removeprefix("mg_").replace("_", " ")


def _production_search(query: str) -> list[Resource]:
    """The own assets of the open production project whose name holds every word of `query`;
    `u:` names a usage and `s:` a shelf, which they are not filed under."""
    if not uzpainter_native.project.is_open():
        return []
    words: list[str] = []
    usages: list[str] = []
    exact: list[str] = []
    for term in _QUERY_TERM.findall(query):
        prefix, value = (term[:2], term[2:]) if term[1:2] == ":" else ("", term)
        value = _ESCAPE.sub(r"\1", value).lower()
        if prefix == "u:":
            usages.append(value)
        elif prefix == "n:" and value.endswith("="):
            exact.append(value[:-1])
        elif prefix in ("", "n:"):
            words.append(value)
        elif prefix != "s:":
            return []
    return [
        ProductionResource(record)
        for record in uzpainter_native.resource._production_assets()
        if all(word in record["name"].lower() for word in words)
        and all(name == record["name"].lower() for name in exact)
        and all(usage in _PRODUCTION_USAGES[record["usage"]][0] for usage in usages)
    ]


def search(query: str) -> list[Resource]:
    """List the resources that match `query`: the own assets of a production project, else what
    UzPainter's asset library holds."""
    if not isinstance(query, str):
        raise TypeError("the query must be a str")
    if production := _production_search(query):
        return production
    for term in _QUERY_TERM.findall(query):
        shelf = _ESCAPE.sub(r"\1", term[2:]) if term.startswith("s:") else None
        if shelf is not None and shelf in _SHELVES:
            raise uzpainter_native.NotYetSupported(
                f"resource.search of the shelf {shelf!r} is a release gap ({SHELF_GAP})"
            )
    return [AssetResource(record) for record in uzpainter_native.resource._search_assets(query)]


# ── Resource reload ─────────────────────────────────────────────────────────────────────────────


class AllResourcesFilter:
    """Filter used to reload all modified resources known to UzPainter."""


class ProjectFilter:
    """Filter used to reload modified resources contained in the project context."""


class ResourcesListFilter:
    """Filter used to reload modified resources amongst a given list of resources."""

    def __init__(self, resources: list[ResourceID]) -> None:
        self.resources = list(resources)


class ResourcesUsedByProjectFilter:
    """Filter used to reload modified resources currently in use by the project."""


class SessionFilter:
    """Filter used to reload modified resources contained in the session."""


class ShelvesListFilter:
    """Filter used to reload modified resources contained in designated shelves."""

    def __init__(self, shelves: list[Any]) -> None:
        self.shelves = list(shelves)


PROJECT_CONTEXT = re.compile(r"^project\d+$")
FILTERS = (
    AllResourcesFilter,
    ProjectFilter,
    ResourcesListFilter,
    ResourcesUsedByProjectFilter,
    SessionFilter,
    ShelvesListFilter,
)
_RELOAD = {"running": False}
_RELOAD_LOCK = threading.Lock()


def is_reload_modified_resources_running() -> bool:
    """Whether a reload modified resources operation is currently running."""
    return _RELOAD["running"]


def _candidates(resource_filter: Any) -> list[Any]:
    """The imported project resources `resource_filter` names (the mesh is reloaded by
    `project.reload_mesh`; session and shelf resources are not project resources, and UzPainter
    holds none to reload)."""
    if not uzpainter_native.project.is_open():
        return []
    if isinstance(resource_filter, (AllResourcesFilter, ProjectFilter)):
        natives = list(uzpainter_native.resource.list_project_resources())
        latest = {name: version for name, version, _ in import_order()}
        natives = [n for n in natives if n.version == latest.get(n.name, n.version)]
    elif isinstance(resource_filter, ResourcesUsedByProjectFilter):
        natives = list(uzpainter_native.resource.list_used_resources())
    elif isinstance(resource_filter, ResourcesListFilter):
        natives = [to_native(identifier) for identifier in resource_filter.resources]
    else:
        return []
    imported = facts()
    return [native for native in natives if native.version in imported]


def reload_modified_resources_async(resource_filter: Any) -> bool:
    """Reload the modified resources the filter names; False when a reload already runs."""
    if not isinstance(resource_filter, FILTERS):
        raise ValueError("the resource filter is not of a known type")
    if isinstance(resource_filter, ResourcesListFilter):
        problems = []
        for identifier in resource_filter.resources:
            if (
                isinstance(identifier, ResourceID)
                and PROJECT_CONTEXT.match(identifier.context)
                and identifier.context != SESSION.context()
            ):
                # The context of a closed project is gone (`p22b-host-resources` r2 s22, s24).
                problems.append(f"For resource {identifier.url()}, context not found.")
                continue
            try:
                to_native(identifier)
            except (TypeError, uzpainter_native.ResourceNotFoundError) as error:
                problems.append(str(error))
        if problems:
            raise ValueError(problems)
    with _RELOAD_LOCK:
        if _RELOAD["running"]:
            return False
        _RELOAD["running"] = True
    returned = threading.Event()
    try:
        candidates = _candidates(resource_filter)
        context = SESSION.context()
        event.emit_sync(event.ReloadResourcesStarted(resource_filter))
        uzpainter_native.event.hold()
        worker = threading.Thread(
            target=_reload_resources,
            args=(resource_filter, candidates, context, returned),
            name="uzpainter-reload-resources",
            daemon=True,
        )
        worker.start()
        if not candidates:
            # Nothing to reload: the operation is over when the call returns, and its end is
            # still delivered after it (`p22b-host-resources` s19 and s21, both recordings).
            _RELOAD["running"] = False
    except BaseException:
        _RELOAD["running"] = False
        raise
    finally:
        returned.set()
    return True


def _reload_resources(
    resource_filter: Any, candidates: list[Any], context: str, returned: threading.Event
) -> None:
    """The reload's worker: once the starting call returned, one import per modified resource,
    then `ReloadResourcesEnded`, which the reference program never delivers during that call (its
    recordings have no step marker on it, whatever the filter)."""
    reloaded: list[event.ReloadedResourceResult] = []
    errors: list[event.ReloadedResourceError] = []
    returned.wait()
    try:
        versions: dict[str, set[str]] = {}
        for native in uzpainter_native.resource.list_project_resources():
            versions.setdefault(native.name, set()).add(native.version)
        # Within a session, names imported from distinct files keep distinct origins. Only
        # contents restored from a saved project share its captured canonical origin.
        origins = SESSION.opened_resource_origins
        ranks = {(name, version): i for i, (name, version, _) in enumerate(import_order())}
        latest: dict[tuple[str, str], Any] = {}
        for native in candidates:
            origin = origins.get(native.version) or uzpainter_native.resource.resource_origin(
                native
            )
            if origin is None:
                continue
            key = (native.name, origin)
            previous = latest.get(key)
            # Native enumeration is hash-ordered, not chronological. Each file reload starts
            # from its last imported version, including after save/reopen and prior reloads.
            if previous is None or ranks.get((native.name, native.version), -1) > ranks.get(
                (previous.name, previous.version), -1
            ):
                latest[key] = native
        for (_, origin), native in latest.items():
            old = from_native(native, context)
            try:
                data = Path(origin).read_bytes()
            except OSError as error:
                errors.append(event.ReloadedResourceError(old, f"cannot read {origin}: {error}"))
                continue
            if hashlib.sha256(data).hexdigest() in versions.get(native.name, set()):
                continue
            try:
                new = import_project_resource(origin, Usage.TEXTURE, native.name)
            except Exception as error:  # reported in the event, as the reference program
                errors.append(event.ReloadedResourceError(old, f"{type(error).__name__}: {error}"))
                continue
            reloaded.append(event.ReloadedResourceResult(old, new.identifier()))
    finally:
        _RELOAD["running"] = False
        try:
            event.emit_sync(event.ReloadResourcesEnded(resource_filter, reloaded, errors))
        finally:
            uzpainter_native.event.release()


# ── Shelves ─────────────────────────────────────────────────────────────────────────────────────

SHELF_NAME = re.compile(r"^[a-z0-9_-]+$")
SHELF_GAP = "phase3.3_procedural-families: shelf resources are procedural content"
# Shelves the script added: name -> {"path": folder, "crawling": bool}.
_SHELVES: dict[str, dict[str, Any]] = {}


@contextlib.contextmanager
def _call_returning() -> Iterator[threading.Event]:
    """An event set once the public call that starts crawls is returning: a walk starts after
    it, so `ShelfCrawlingEnded` is never delivered during that call, as in every reference
    recording (`phase1-shelves` s3 and s9, `p22b-host-resources` s16 and s17)."""
    returned = threading.Event()
    try:
        yield returned
    finally:
        returned.set()


def _crawl(name: str, returned: threading.Event) -> None:
    """Walks a shelf's folder on a worker thread between the crawling events:
    `ShelfCrawlingStarted` is delivered before the call that starts the crawl returns, and
    `ShelfCrawlingEnded` once the walk, which starts after that call returned, is done
    (`phase1-shelves` s3 and s9, both recordings; decision 319)."""
    shelf = _SHELVES[name]
    shelf["crawling"] = True
    event.emit_sync(event.ShelfCrawlingStarted(name))
    uzpainter_native.event.hold()

    def walk() -> None:
        returned.wait()
        try:
            shelf["files"] = sorted(
                os.path.relpath(os.path.join(folder, file), shelf["path"])
                for folder, _, files in os.walk(shelf["path"])
                for file in files
            )
        finally:
            shelf["crawling"] = False
            try:
                event.emit_sync(event.ShelfCrawlingEnded(name))
            finally:
                uzpainter_native.event.release()

    try:
        threading.Thread(target=walk, name=f"uzpainter-shelf-{name}", daemon=True).start()
    except BaseException:
        shelf["crawling"] = False
        uzpainter_native.event.release()
        raise


class Shelf:
    """A shelf of resources, identified by a unique name."""

    __slots__ = ("_name",)

    def __init__(self, _name: str) -> None:
        self._name = _name

    def name(self) -> str:
        return self._name

    def path(self) -> str:
        if self._name not in _SHELVES:
            raise ValueError(f"the shelf {self._name!r} doesn't exist")
        return str(_SHELVES[self._name]["path"])

    def is_crawling(self) -> bool:
        return bool(self._name in _SHELVES and _SHELVES[self._name]["crawling"])

    def refresh(self) -> None:
        """Forces discovering of resources in the shelf's folder."""
        if self._name not in _SHELVES:
            raise ValueError(f"the shelf {self._name!r} doesn't exist")
        with _call_returning() as returned:
            _crawl(self._name, returned)

    def can_import_resources(self) -> bool:
        raise uzpainter_native.NotYetSupported(
            f"Shelf.can_import_resources is a release gap ({SHELF_GAP})"
        )

    def import_resource(self, *args: Any, **kwargs: Any) -> Resource:
        raise uzpainter_native.NotYetSupported(
            f"Shelf.import_resource is a release gap ({SHELF_GAP})"
        )

    def resources(self, query: str = "") -> list[Resource]:
        raise uzpainter_native.NotYetSupported(f"Shelf.resources is a release gap ({SHELF_GAP})")

    def __eq__(self, other: object) -> bool:
        return isinstance(other, Shelf) and other._name == self._name

    def __hash__(self) -> int:
        return hash(self._name)

    def __repr__(self) -> str:
        return f"Shelf({self._name!r})"


class Shelves:
    """Collection of static methods to manipulate shelves."""

    @staticmethod
    def add(name: str, path: str) -> Shelf:
        """Add a shelf of the folder `path` for this session."""
        if not isinstance(name, str) or not SHELF_NAME.match(name):
            raise ValueError(
                f"invalid shelf name {name!r}: lowercase letters, numbers, underscores or hyphens"
            )
        if name in _SHELVES:
            raise ValueError(f"a shelf named {name!r} already exists")
        if not os.path.isdir(path):
            raise ValueError(f"the shelf folder {path!r} does not exist")
        _SHELVES[name] = {"path": os.path.abspath(path), "crawling": False, "files": []}
        with _call_returning() as returned:
            _crawl(name, returned)  # a new shelf crawls its folder, as recorded (P21-D s3)
        return Shelf(name)

    @staticmethod
    def all() -> list[Shelf]:
        return [Shelf(name) for name in _SHELVES]

    @staticmethod
    def application_shelf() -> Shelf:
        raise uzpainter_native.NotYetSupported(
            "Shelves.application_shelf is a release gap: the reference program's shelf "
            "names are unrecorded "
            "(recording P21-D, decision 110)"
        )

    @staticmethod
    def user_shelf() -> Shelf:
        raise uzpainter_native.NotYetSupported(
            "Shelves.user_shelf is a release gap: the reference program's shelf names are "
            "unrecorded "
            "(recording P21-D, decision 110)"
        )

    @staticmethod
    def exists(name: str) -> bool:
        return name in _SHELVES

    @staticmethod
    def refresh_all() -> None:
        with _call_returning() as returned:
            for name in list(_SHELVES):
                _crawl(name, returned)

    @staticmethod
    def remove(name: str) -> None:
        if uzpainter_native.project.is_open():
            # The reference program's refusal while a project is open (`p22b-host-resources` s18).
            raise uzpainter_native.ProjectError("The project is loaded.")
        if name not in _SHELVES:
            raise ValueError(f"the shelf {name!r} doesn't exist")
        del _SHELVES[name]


for _shelf_cls in (*FILTERS, Shelf, Shelves):
    _shelf_cls.__module__ = MODULE
