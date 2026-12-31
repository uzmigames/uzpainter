# Showcase pictures: prove which program painted the model before using it
**Source**: manual
**Date**: 2026-12-28
**Related Task**: phase6_release-folder
**Technique**: product-page
**Check**: ls Creatures/*/*/Final/*.uzp in Assets3D before choosing; render README.md through 'gh api markdown' and look at it; start the documented MCP settings and count tools/list
**Proven**: yes
Cause: the finest catalogue pictures of Assets3D include creatures painted in the reference program (Cinder Tick, Lasher, Gnawer, Shrike: a .spp in Final/). Fix: only a model with a .uzp in Final/, or whose docs say it was painted in UzPainter (Destrier: Docs/analysis/paint/coats.md), goes on the page. UzCatalog.exe --model M --mode wire|clay|cinematic --eye yaw,pitch,zoom --screenshot F gives matching views without a window in two seconds each; pictures in docs/media.
Framing: the owner refused a split picture with the figure off centre and its wings cut. Look first in the creature's Screenshots/ (ArtStation/ breakdown, channels, textures; the stable scenes of Destrier) before composing a new one: whole figure, centred, room on every side.
