# Proposal: phase6_release-folder

## Why
The painters use copies of the program inside Assets3D. They are made and renewed by hand: which files go, whether the program is running, the old executable kept beside the new one, the hashes compared. It was done several times on 2026-12-23, with a one-shot script, and nothing in the program says which version a copy is.

## What Changes
A build step that writes the folder users run, a version the program prints, and a command that renews a copy safely.

## Impact
- Affected specs: none
- Affected code: build.zig, src/main.cpp, tools
- Breaking change: no
- User benefit: every painter knows the version in use, and renewing it is one command
