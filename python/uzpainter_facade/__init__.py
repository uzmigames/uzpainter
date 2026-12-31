"""The implementation of the `uzpainter` compatibility facade (task phase1.20_pyapi-facade).

`uzpainter` and `uzpainter_plugins` hold the reference program's documented symbols only: each
of their modules re-exports names from here, so no private helper is reachable through them
(`docs/architecture/10-python-api.md` §0, §4; `python/FACADE.md`). Everything runs over the
native `uzpainter_native` module (`src/python/`): this package adds the reference program's
observable behaviour (colour rules, the active-channel reset, context errors, insertion rules, inert
script state, reference-shaped resource ids, `js.evaluate`) and nothing that changes the native
contract.
"""
