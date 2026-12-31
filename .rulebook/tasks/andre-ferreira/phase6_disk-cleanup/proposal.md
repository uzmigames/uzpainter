# Proposal: phase6_disk-cleanup

## Why
The owner, 2026-12-30: "vamos da um cleanup no projeto ? tem muito cache, temps antigos, arquivos de builds antigas". Build caches, scratch files and an old copy of the repository on E: took tens of gigabytes.

## What Changes
Caches, temporary files and old builds of this project are deleted, each group with the owner's yes, after what exists nowhere else was kept.

## Impact
- Affected specs: none
- Affected code: none
- Breaking change: NO
- User benefit: free disk space
