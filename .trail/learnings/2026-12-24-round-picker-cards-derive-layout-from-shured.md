---
title: "Round picker cards derive layout from bounds, not fixed pixels"
author: Shured
date: 2026-12-24
branch: fix/round-picker-layout
id: l-cc1cd54c
scope: repo
status: active
src: agent
touches:
  - README.md
  - src/main.c
---

## Decided
- Both chalk (180x180) and gabbro (260x260) define PBL_ROUND, so the round picker layout computes every position from `bounds.size` as percentages instead of pixels.
- On round, Type and Area share one row; a 180px circle cannot fit the rect card's banner, four 16px rows, state bar, and footer without clipping corners.
- Missing-entity badges move inside the header and shorten the name rect instead of sitting in the clipped top-right corner.
## Tried and ruled out
- Chalk-only pixel layout: misses gabbro and reintroduces clipping when bounds change.
## Watch out
- Chalk emulators (SDK 4.33, 4.33.1, 4.9.148) crash the app at launch with Memory Management Failure on baseline main too; verify round UI on gabbro or hardware, and check chalk geometry against the circle math.

In the code: src/main.c edit_draw_row, PBL_ROUND branch.
