# Proposal: phase7f_even-cloth

## Why
The owner, looking at the trousers of phase7b on 2027-01-02: "nao temos nada que possa suavizar esses serrilhados de distocao da malha ? pode ser uma feature interessante hem". A pattern that repeats takes the stretch of each triangle of the low mesh as it is, and its threads break direction from one triangle to the next.

## What Changes
The flat panels under a pattern are relaxed as a cloth is: each triangle as near to its true size as the others allow, and the change from one triangle to the next spread over a length, so that threads run in even lines over the folds of a low mesh. Between the corners of a triangle the pattern follows a curve that meets the next one without a kink.

## Impact
- Affected specs: none
- Affected code: src/surface/panels.cpp
- Breaking change: NO
- User benefit: Cloth, mail and scales that run evenly over a low mesh
