# Proposal: phase6_faster-export

## Why
A 4096 export of five maps takes 3.4 to 6.7 minutes and 34 GB of memory, so only one paint may export at a time on the machine, and 8192 was never measured (Assets3D pbr-painting skill).

## What Changes
The time and the memory of a production export are measured by stage and brought down, with the same bytes in the files.

## Impact
- Affected specs: none
- Affected code: src/
- Breaking change: no
- User benefit: production of assets without the reference program
