---
title: Picker hints are fixed; picker scroll snaps one card per gesture
author: Shured
date: 2026-12-26
branch: main
id: l-29e1def8
scope: repo
status: active
replaces: l-9541ffbb
src: agent
touches:
  - CHANGELOG.md
  - package-lock.json
  - package.json
  - src/main.c
---

## Decided
- Picker hardware hints are drawn on a fixed layer above the MenuLayer, not per card: they stay at the right-edge hardware positions (Select mid-right; Up/Down upper/lower right only when another card exists). The Back hint is removed.
- Picker swipes and Up/Down buttons move exactly one full-screen card per step with animated=false; no free scrolling. Picker disables app_touch_navigation_enable and uses its own raw touch handler (30px vertical swipe / 12px tap slop) plus a custom click config. Tapping still cycles state.
- Card keeps one muted meta line (type symbol · area · tags), a taller state band, and the entity-id footer.
## Tried and ruled out
- Drawing nubs inside edit_draw_row: they scrolled with the cards and left the hardware positions; rejected after Pebble Time 2 testing.
- Back nub on the left edge: real PT2 Back sits left top; removed entirely at the user's request.
- Firmware touch bridge smooth scrolling on the picker: allowed in-between cards; rejected.
- Circular button badges, SELECT next-state hint, next-card peek: rejected. Scrollbar prototype liked but deferred.
## Watch out
- Re-enable app_touch_navigation_enable(s_touch_enabled) on picker unload and unsubscribe the raw touch handler.
- Keep draw-callback buffers static: chalk/basalt/diorite run on a 2KB app stack.

In the code: src/main.c edit_hints_update_proc, edit_touch_handler, edit_step, edit_window_load, edit_window_unload.
