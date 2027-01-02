## 1. Implementation
- [x] 1.1 Panels relaxed: true size against evenness (as rigid as possible with quadratic bending), measured on the surface without its small folds, with the length over which it evens out as a key of repeat and a default that holds on real garments
- [x] 1.2 Inside a triangle the pattern follows a curve, not a plane, that the triangle beside it shares
- [x] 1.3 Numbers before and after: the stretch, the kink of a thread from one triangle to the next, and the time (docs/analysis/stamps/README.md; the trousers take 31 s at 4K, 38 before)
- [x] 1.4 Tests: a plane and a tube stay exact, a cut that fits still fits, a crumpled sheet gets even lines, the same result with any number of threads
- [x] 1.5 The trousers again, before and after beside each other, shown to the owner
- [x] 1.6 PAINT.md, CHANGELOG and README

## 2. Tail (docs + tests — check or waive with tailWaiver)
- [x] 2.1 Update or create documentation covering the implementation (user-visible change: a `rulebook changelog add` fragment, never CHANGELOG.md edits)
- [x] 2.2 Write tests covering the new behavior
- [x] 2.3 Run tests and confirm they pass
