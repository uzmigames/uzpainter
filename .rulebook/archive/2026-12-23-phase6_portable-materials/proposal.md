# Proposal: phase6_portable-materials

## Why
Assets3D keeps 21 materials as UzPainter projects, but none can go into another project: every creature is painted from material.json by a script that rebuilds the layers (SmartMaterials/README.md names the gap).

## What Changes
A group or a mask goes from one project to another as a folder, sizes in centimetres included, and the masks only a creature can give are named slots filled at the insertion (decision 438).

## Impact
- Affected specs: none
- Affected code: src/
- Breaking change: no
- User benefit: production of assets without the reference program
