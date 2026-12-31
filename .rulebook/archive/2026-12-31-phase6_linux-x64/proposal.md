# Proposal: phase6_linux-x64

## Why
The owner, 2026-12-30: "vamos adicionar suporte a linux, o amigo aki ate fez isso https://github.com/uzmigames/uzpainter/pull/2 so precisamos revisao pra ve c n tem nenhuma pegadinha".

## What Changes
Pull request 2 is reviewed, joined to main with the commits of its author, its conflicts with 0.1.0 solved, and checked on Windows with DX12. Linux counts as supported; a Linux package to download is a later step.

## Impact
- Affected specs: none
- Affected code: build.zig, src/platform, thirdparty, .github/workflows
- Breaking change: NO
- User benefit: UzPainter builds and runs on Linux x64
