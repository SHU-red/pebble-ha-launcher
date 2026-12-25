---
title: "Round menus use custom rows, row-aware insets, and non-animated startup"
author: Shured
date: 2026-12-25
branch: fix/round-picker-layout
id: l-1477150c
scope: repo
status: active
replaces: l-a1c48bea
src: agent
touches:
  - README.md
  - src/main.c
---

## Decided
- Round screens draw custom 40 px rows instead of `menu_cell_basic_draw`, with a 12% base inset from `bounds`.
- On wide round (>=240 px, gabbro), rows further from the vertical center widen to an 18% inset so the outer fully-visible row stays inside the bezel; selected/adjacent rows keep 12% for full text width.
- Main menu initial selection uses `animated=false` on round, and `main_window_appear` moves row 0 to row 1 if needed.
- Dialog fonts shrink on 180 px round (18/14) and stay large on 260 px round (24/18).
## Tried and ruled out
- Fixed 12% margin on gabbro: a 4-shortcut list clipped the outer row's icon and subtitle at the bezel.
- Relying on `menu_cell_basic_draw` / default cells on round: it left-aligns near the bezel and clips.
- Fixed chalk pixel coordinates: gabbro is also PBL_ROUND at 260x260.
## Watch out
- Keep draw callbacks small; chalk/basalt/diorite have a 2KB app stack, so formatting buffers stay static.
- Round MenuLayer can leave selection at row 0 during animated center-focus; select non-animated on round.

In the code: src/main.c round_side_margin, round_row_margin, main_draw_row, sub_draw_row, reorder_draw_row, dialog_layout, main_window_load, main_window_appear.
