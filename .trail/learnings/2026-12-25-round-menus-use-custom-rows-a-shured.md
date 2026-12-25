---
title: "Round menus use custom rows, a 12% inset, and need selection restored"
author: Shured
date: 2026-12-25
branch: fix/round-picker-layout
id: l-a1c48bea
scope: repo
status: active
src: agent
touches:
  - README.md
  - src/main.c
---

## Decided
- Every round screen (main, submenus, reorder, picker, dialogs, loading) derives horizontal insets from `bounds` via `round_side_margin` (12%).
- Round menu rows are custom-drawn at 40 px; `menu_cell_basic_draw` is kept only for rectangular watches.
- Dialog fonts shrink on 180 px round (18/14) and stay large on 260 px round (24/18).
- On round, `main_window_appear` moves selection to row 1 when MenuLayer reports row 0 (dots), so the first shortcut is selected as on rect.
## Tried and ruled out
- Relying on `menu_cell_basic_draw` / default cells on round: it left-aligns content near the bezel and clips.
- Fixed chalk pixel coordinates: gabbro is also PBL_ROUND at 260x260.
## Watch out
- Keep draw callbacks small; chalk/basalt/diorite have a 2KB app stack, so formatting buffers stay static.
- Round MenuLayer can reset selected row to 0 on reload/appear; restore it only for round.

In the code: src/main.c round_side_margin, main_draw_row, sub_draw_row, reorder_draw_row, dialog_layout, main_window_appear.
