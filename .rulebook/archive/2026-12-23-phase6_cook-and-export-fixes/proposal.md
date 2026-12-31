# Proposal: phase6_cook-and-export-fixes

## Why
Assets3D reported three faults that stop a delivery (its tool backlog, lines of 2026-12-20 and 2026-12-22): cook-uzengine crashes on 8-bit PNGs of 256 px and up, it refuses a normal map with a few texels of negative Z and offers no other policy, and an export fails when another program holds a finished map for a moment.

## What Changes
The cook reads 8-bit PNGs of any size, takes a policy for negative Z and counts the texels, and the fixed-name copy of an export tries a held name again.

## Impact
- Affected specs: none
- Affected code: src/
- Breaking change: no
- User benefit: production of assets without the reference program
