---
title: Shortcut picker marks hardware buttons with bezel nubs and one meta line
author: Shured
date: 2026-12-26
branch: main
id: l-9541ffbb
scope: repo
status: active
src: agent
touches:
  - CHANGELOG.md
  - package-lock.json
  - package.json
  - src/main.c
---

## Decided
- Mark hardware buttons on the shortcut picker with tiny filled-circle nubs centered on the screen edge: Back on the left, Select mid-right, Up/Down upper/lower right; Up/Down appear only when another card exists.
- Keep one muted meta line per card (type symbol · area · tags) and remove the always-empty Category row plus the separate Type/Area/Tags rows. The state band is taller; the entity id stays as a muted footer.
## Tried and ruled out
- Full circular button badges with arrows/OK text: too large and cluttered; rejected.
- Inline SELECT > NEXT hint under the state band: rejected; band color and label are enough.
- Next-card peek/carousel mockup: rejected.
- Thin right-edge scrollbar with track and thumb: liked visually but deferred; keep the right edge free for now.
## Watch out
- Hide Up/Down nubs on the first/last card; nubs centered on the round edge get clipped by the bezel.
- Keep draw-callback buffers static: chalk/basalt/diorite run on a 2KB app stack.

In the code: src/main.c edit_draw_row, draw_edge_nub, edit_window_load.
