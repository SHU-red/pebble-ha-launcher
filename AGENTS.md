# Agent instructions

Practical notes for coding agents working on this Pebble app. Read this
before testing in QEMU or preparing a release.

## Build

```bash
pebble build
```

After changing `package.json` `version`, run `pebble clean` before building.
Otherwise the cached `appinfo` keeps the old `.pbw` version label.

Verify the label inside the built package:

```bash
python3 -c "import zipfile,json;print(json.loads(zipfile.ZipFile('build/pebble-ha-launcher.pbw').read('appinfo.json'))['versionLabel'])"
```

## QEMU / emulator testing

Targets in this repo: `basalt`, `chalk`, `diorite`, `emery`, `gabbro`.

- `chalk` = round 180×180 (`PBL_ROUND`).
- `gabbro` = round 260×260 (`PBL_ROUND`); the issue #2 screenshot came from
  this size.
- `emery` = Pebble Time 2, rectangular 200×228 (non-round path).
- `basalt` / `diorite` use the legacy 2 KB app stack like chalk. Keep large
  formatting buffers out of draw callbacks (use `static` storage); a 2 KB
  overflow shows up as a `Memory Management Failure` / `MemManage` fault at
  app startup.

Always derive round geometry from `bounds.size` / layer bounds, not fixed
chalk pixels. Row insets need to account for vertical position on the larger
260 px round screen, not just a single percentage.

### Start, drive, screenshot

```bash
pebble install --emulator chalk --logs     # or gabbro / emery
pebble emu-button --emulator chalk click up
pebble emu-button --emulator chalk click down
pebble emu-button --emulator chalk click select
pebble emu-button --emulator chalk click back
timeout 8 pebble screenshot --emulator chalk /tmp/shot.png --no-open
```

Navigation facts:

- From the watchface/app list, `select` launches HA Launcher.
- On the main shortcut list, `back` exits the app. Open the Settings /
  Shortcuts root menu with `up` while the first shortcut is selected (or by
  selecting the top dots row).
- Root menu: `Shortcuts` → `Pick shortcuts` opens the picker card.
- Emulator flash persists across `pebble kill` / restarts. Send config again
  when you need a known state.

### Config AppMessage for emulators

The app needs a Home Assistant URL/token before it can fetch entities. Send
all values for one type under one `--string` / `--int` flag; repeating a flag
keeps only the last occurrence:

```bash
pebble send-app-message --emulator gabbro \
  --string 10013=http://127.0.0.1:8765 10014=test \
  --int 10011=1 10012=21930 10016=1 10017=0 10018=0
```

Keys: `10011=ConfirmEnabled`, `10012=AccentColor`, `10013=BaseUrl`,
`10014=Token`, `10016=DarkMode`, `10017=TouchEnabled`,
`10018=AutoClose` (seconds; `0` = Never). Use `pebble send-app-message`
against the running emulator, then wait for the green "Settings saved"
screen before navigating.

For offline testing a small mock HTTP server is enough: the phone side POSTs
to `/api/template` and expects lines shaped
`entity_id|name|area|comma,labels|icon`; other endpoints can return `[]`.
Keep the mock bound to `127.0.0.1:8765` and stop it after screenshots.

### Cleanup

Stop emulators and background mocks before finishing. `pebble kill` stops the
emulator; if a QEMU/pypkjs process lingers, stop its tracked service or kill
that specific process. Do not leave test servers or browser config windows
running.

### Visual checks

- Round fixes: verify on **both** chalk and gabbro, then smoke-test emery for
  rectangular regressions.
- Check long names, 4+ shortcuts with the full info line, missing-entity `!`,
  OFF/ON/CONFIRM, reorder hold/drop, and the confirm dialog.
- Take screenshots after the last edit; a build passing is not visual proof.

## Releases

The changelog, repo version, `.pbw` label, and CloudPebble project version
are four separate places. Keep them equal.

1. Add a `## X.Y.Z` section at the top of `CHANGELOG.md` describing user-visible
   changes (for example `## 0.9.0` for a round support feature release).
2. Bump the repo version so `package.json` and both `package-lock.json`
   version fields agree:
   ```bash
   npm version X.Y.Z --no-git-tag-version
   ```
   Never hand-edit only one of the files.
3. `pebble clean && pebble build`, then verify the `.pbw` `versionLabel`
   command above returns `X.Y.Z`.
4. Verify the changed screens in QEMU (chalk + gabbro for round changes;
   emery for rectangular changes).
5. Commit and push the repo changes.
6. **In CloudPebble**, open the project, go to **Settings → Version label**,
   change it to the same `X.Y.Z`, save, and click **Compile**. Then publish
   from the **Release** page.

### CloudPebble version errors

`Version 0.8.2 already exists. Update version number.` means the published
store already has that version. Changing `package.json` locally does not
change CloudPebble's release version: CloudPebble uses its own **Settings →
Version label** (and the manifest it generates from it). Set that field to
the new version (e.g. `0.9.0`), save, Compile, and publish again.

Do not publish the same `X.Y.Z` twice. If CloudPebble pushes back to the
repo, it regenerates `package.json` from that Settings field, so re-check the
repo version after a CloudPebble push.

Publishing is user-visible and cannot be undone; confirm with the user
before pressing publish if it is not explicitly requested. Do not close
tracking issues from release commits or comments unless asked; use plain
`Refs #N`/issue links instead of `Fixes #N` when the issue must stay open.
