---
title: Round layout uses bounds; draw callbacks must stay under the 2KB app stack
author: Shured
date: 2026-12-24
branch: fix/round-picker-layout
id: l-0ff87a5b
scope: repo
status: active
replaces: l-cc1cd54c
src: agent
touches:
  - README.md
  - src/main.c
---

## Decided
- Round picker cards (chalk 180x180 and gabbro 260x260) derive every position from `bounds.size` percentages; Type + Area share one row on round.
- Move large text buffers (`sub`, `s2`, `tags`, `foot`) in the main and picker draw callbacks to static storage.
## Why
- App stack is 2KB on chalk/basalt/diorite and 4KB on emery/gabbro. A 468-byte `main_draw_row` frame plus the firmware text-draw stack overflowed chalk at launch (MemManage fault at the stack guard, PSTATE fault at 0x20018018).
- With static buffers the frames shrink to ~76/196 bytes and the picker launches and renders on the chalk emulator.
## Tried and ruled out
- Treating the chalk launch fault as a pre-existing emulator crash: it was an app stack overflow, reproducible on clean flash, and gone after shrinking draw frames.
- Chalk-only pixel layout: gabbro is also PBL_ROUND and uses bounds-derived geometry.
## Watch out
- Keep draw callbacks small; this app runs against the 2KB stack on non-touch platforms.

In the code: src/main.c edit_draw_row, main_draw_row, PBL_ROUND branch.
