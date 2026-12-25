# pebble-ha-launcher

One-tap Home Assistant scripts and scenes from your wrist. Stored shortcuts
launch instantly; setup auto-fetches your scripts and scenes from HA.
Per-shortcut confirmation prevents accidental triggers; touch-ready;
auto-close for a fast-launch style. Scripts and scenes do whatever HA can.
Inspired by
[home-assistant-shortcuts](https://github.com/Carles-Figuerola/home-assistant-shortcuts),
rebuilt for the newest SDKs. Built with AI, maintained with love.

> [!NOTE]  
> ☕ **Buy Me A Coffee** — These are small tools, built with AI — on purpose. There isn't enough time to learn every language and dive into every rabbit hole, so AI lets me solve real problems from my daily life and homelab — and that matters more to me than clever code.
> The AI writes most of the code; the idea, the tinkering, testing, publishing and maintenance are mine.
> Issues answered, features shipped, a few stars and downloads — does that sound like AI slop? Take a look and make your own opinion.
> If this project helps you, [buy me a coffee](https://www.buymeacoffee.com/yffbptmtaa) ☕

![Main menu](resources/store/main.png)
![Shortcut picker with OFF/ON/CONFIRM](resources/store/settings_confirm.png)
![Settings menu](resources/store/settings.png)

## Features

- **Fast by design** — your shortcuts live on the watch; launching sends one
  request to HA, no browsing, no config round-trips
- **Easy setup** — the picker fetches every available HA script and scene
  (name, area, tags, icon) automatically; pick the ones you use
- **Label filter** — one sub-menu row (`Label filter`, SELECT cycles
  All → every label your scripts and scenes carry) narrows the picker to the
  entities tagged for the watch, so a busy Home Assistant stays navigable.
  Blank lists everything, as before. The labels load themselves when the
  Shortcuts page opens — never at launch, where the watch waits for nothing
  (the main list is served from its own flash; the phone refreshes the label
  list in the background) — and they are cached on the watch, so there is
  nothing to refresh first. While a filter is active your kept-but-untagged
  shortcuts are hidden in the picker and never marked missing — clear the
  filter to manage them
- **Type at a glance** — the main list leads each shortcut's detail line with
  a symbol: `$` for scripts, a play triangle for scenes, then
  `·`-joined area, tags and icon name. The "Info line" sub-menu setting
  cycles which fields show (None / T·A·Tg·C / T·A·Tg / T·A / A·Tg·C /
  T·Tg·C / none - only name — the name alone, 24pt, centered / none - big
  name — icon plus a 24pt left-aligned name)
- **Per-shortcut confirmation** — each shortcut is OFF, ON (runs directly) or
  CONFIRM (asks before running); grey / green / orange states in the picker.
  The confirm screen shows the shortcut's icon and launches only when you
  press UP + DOWN together and release (BACK cancels), so a stray tap
  can't fire and the menu selection stays put
- **Haptic feedback** — the watch pulses on every shortcut launch and on
  every error/timeout; a "Vibrations" sub-menu setting (ON/OFF) silences
  every haptic in the app
- **Touch-ready** — on by default (switch off in the phone settings):
  swipe scrolls, single tap fires a shortcut (CONFIRM shortcuts still need
  the physical UP + DOWN), and a pull down from the very top — finger in
  the top band, 3-dot row lights up, release while lit — opens the
  sub-menu; dragging back up cancels
- **Auto-close** — set Never/3s/5s/10s/15s/30s on the watch; idle time on the
  main screen returns you to the watchface, quick-launch style
- **Anything HA can do** — scripts and scenes can orchestrate lights, locks,
  media, notifications, integrations… one tap away

## Setup

1. Install the app on your watch.
2. In the Pebble app -> HA Launcher settings: enter your Home Assistant URL
   (e.g. `http://192.168.178.55:8123`) and your long-lived access token. The
   watch flashes "Settings saved" and stores the config durably in its own
   flash — the phone's storage is only a prefill cache.
3. On the watch: open the app and pull the 3-dot row open, then
   Shortcuts → Pick shortcuts. Every
   script and scene row shows its state — grey `OFF` (not in the launcher),
   green `ON` (runs directly), orange `CONFIRM` (asks before running) — plus
   a four-region label/value table that follows the app theme (dark/light):
   banner (icon glyph + name), Type/Area split, state band, Tags/Category
   split, with muted bold labels, foreground values and `—` for empty ones;
   the full entity id as footer. (HA categories are websocket-only, so the
   Category value is `—` until HA exposes them to the app's REST/template
   API.)
   Press Select to cycle the state; the picked shortcuts then run from the
   main screen.

   The 3-dot entry row opens a two-page menu. **Shortcuts** holds Pick
   shortcuts, Change Order, Update metadata and Label filter (SELECT cycles
   All → the labels your scripts and scenes use; the list is fetched when the
   page opens, so nothing has to be refreshed first, and the picker then
   lists only the tagged entities). **Settings** holds Automatic close
   (SELECT cycles Never/3s/5s/10s/15s/30s), Info line (SELECT cycles the
   main-screen detail fields) and Vibrations (SELECT toggles every haptic
   on/off). Missing entities stay listed in the picker with a red `!` so you
   can turn them off.

## Build

Requires the Pebble SDK (v4.17+ for touch support):

```bash
pebble build
```

**After bumping `version` in package.json, run `pebble clean` first.** A plain
rebuild reuses the cached `appinfo`, so the `.pbw` keeps the previous version
label — and the store then shows the old version even though the code is new:

```bash
pebble clean && pebble build
python3 -c "import zipfile,json;print(json.loads(zipfile.ZipFile('build/pebble-ha-launcher.pbw').read('appinfo.json'))['versionLabel'])"
```

**Releasing — the repo version and the shipped version must be the same
number.** CloudPebble keeps its own copy of the version and generates
`package.json` from it, so a local bump never reaches its Release page:

1. `npm version 0.9.0 --no-git-tag-version` — writes `package.json` plus both
   version fields in `package-lock.json` in one step, so the two cannot
   disagree. Never hand-edit them.
2. `pebble clean && pebble build`, then check the label inside the `.pbw`
   (command above).
3. In CloudPebble set the project's **Settings → Version label** to that same
   number, Compile, then publish from the Release page — the Release page shows
   that Settings field, and an update submits it to the store.

Pushing from CloudPebble writes `package.json` back out from that Settings
field, so the push direction overwrites the repo's version (and anything the
generated manifest does not carry).

## Credits

- Inspired by [home-assistant-shortcuts](https://github.com/Carles-Figuerola/home-assistant-shortcuts)
- Icon glyphs from Material Design Icons (https://materialdesignicons.com),
  Apache License 2.0
- **Fair notice: built with AI, maintained with love** — this is an
  independent, original implementation, not derived from other Home Assistant
  Pebble apps

## License

MIT.
