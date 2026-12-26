/**
 * HA Launcher — watchapp (C side).
 *
 * Touch-first script launcher for Home Assistant. Main window is a
 * Settings-menu-style MenuLayer (Actions / Shortcuts sections); an edit
 * window browses HA scripts via AppMessage and builds the shortcut list;
 * executing a shortcut runs the script through the phone JS with a
 * confirm-before-run prompt and colored result dialogs.
 */

#include <pebble.h>

// ---------------------------------------------------------------------------
// Constants
// ---------------------------------------------------------------------------

#define MAX_SHORTCUTS 32

#define PERSIST_KEY_COUNT 1          // int32: number of stored shortcuts
#define PERSIST_KEY_CONFIRM 2        // int32: 0/1 confirm-before-execute
#define PERSIST_KEY_BASEURL 3        // string: Home Assistant base URL
#define PERSIST_KEY_TOKEN 4          // string: long-lived access token
#define PERSIST_KEY_ACCENT 5         // int32: GColor8 argb value of the accent color
#define PERSIST_KEY_DARKMODE 6       // int32: 1 = dark, 0 = light
#define PERSIST_KEY_TOUCH 7          // int32: 1 = native touch navigation enabled
#define PERSIST_KEY_AUTOCLOSE 8      // int32: seconds after success before auto-close (0 = never)
#define PERSIST_KEY_SUBTITLE 9       // int32: main-screen info-line field mask (SUBTITLE_*)
#define PERSIST_KEY_VIBRATE 10       // int32: 1 = haptics on (watch-menu setting)
#define PERSIST_KEY_LABELFILTER 11   // string: only this HA label ("" = show all)
#define PERSIST_KEY_LABELLIST 12     // string: '\n'-joined labels from the last browse
#define PERSIST_KEY_SHORTCUT_BASE 100 // + i: shortcut structs

#define MAX_FILTER_LABELS 8          // labels offered by the Filter row (SELECT cycles)
#define LABEL_NAME_LEN 24            // stored label name, including the NUL
// Picker/metadata fetch watchdog. Sits above the JS browse timeout (20s), so
// it only fires when the phone stopped answering altogether.
#define FETCH_TIMEOUT_MS 25000

#define DEFAULT_ACCENT_HEX 0x0055AA  // GColorCobaltBlue (24-bit RGB)

// ---------------------------------------------------------------------------
// Main-screen info line: which fields the shortcut subtitle shows, in fixed
// order (symbol · area · tags · category). A lean bitmask, cycled in the
// sub-menu exactly like Automatic close; 0 hides the line entirely.
// ---------------------------------------------------------------------------

#define SUBTITLE_SYMBOL   0x01
#define SUBTITLE_AREA     0x02
#define SUBTITLE_TAGS     0x04
#define SUBTITLE_CATEGORY 0x08

#define SUBTITLE_NONE 0x00
#define SUBTITLE_FULL (SUBTITLE_SYMBOL | SUBTITLE_AREA | SUBTITLE_TAGS | SUBTITLE_CATEGORY)
#define SUBTITLE_NAME 0x10     // special: name only, big and centered, no icon
#define SUBTITLE_BIGNAME 0x20  // special: icon + left-aligned name, big, no subtitle

static const uint8_t SUBTITLE_PRESETS[] = {
  SUBTITLE_NONE,                                           // none
  SUBTITLE_FULL,                                           // symbol · area · tags · category
  SUBTITLE_SYMBOL | SUBTITLE_AREA | SUBTITLE_TAGS,         // symbol · area · tags
  SUBTITLE_SYMBOL | SUBTITLE_AREA,                         // symbol · area
  SUBTITLE_AREA | SUBTITLE_TAGS | SUBTITLE_CATEGORY,       // area · tags · category
  SUBTITLE_SYMBOL | SUBTITLE_TAGS | SUBTITLE_CATEGORY,     // symbol · tags · category
  SUBTITLE_NAME,                                           // none - only name (big, centered)
  SUBTITLE_BIGNAME,                                        // none - big name (icon + big, left)
};
#define SUBTITLE_PRESET_COUNT ((uint8_t)(sizeof(SUBTITLE_PRESETS) / sizeof(SUBTITLE_PRESETS[0])))

static bool subtitle_preset_valid(uint8_t fields) {
  for (uint8_t i = 0; i < SUBTITLE_PRESET_COUNT; i++) {
    if (SUBTITLE_PRESETS[i] == fields) {
      return true;
    }
  }
  return false;
}

#define REQUEST_TIMEOUT_MS 10000     // execute request timeout
#define RESULT_DISMISS_MS 1500       // final result auto-dismiss
#define PULSE_INTERVAL_MS 250        // "Sending..." animated ellipsis

// Confirmation dialog layout: shortcut icon centered above the title
// (prompt), hint lines below. Sizes are the native icon size and 2 lines
// of GOTHIC_24 / GOTHIC_18.
#define DIALOG_ICON_SIZE 32
#define DIALOG_ICON_GAP 10
#define DIALOG_TITLE_H 58
#define DIALOG_HINT_GAP 2
#define DIALOG_HINT_H 54

#if defined(PBL_ROUND)
// Horizontal inset keeping round-screen content inside the bezel at the
// narrowest row position the user reads (selected row and its neighbors).
static int16_t round_side_margin(int16_t width) {
  return (int16_t)((width * 12 + 50) / 100);
}

// Rows further from the vertical center sit on a narrower chord; on 260px
// round watches widen their inset so the outer fully-visible row stays inside
// the bezel too.
static int16_t round_row_margin(const Layer *cell_layer, int16_t width) {
  GRect r = layer_convert_rect_to_screen(cell_layer, layer_get_bounds(cell_layer));
  int16_t dy = (int16_t)(r.origin.y + r.size.h / 2) - width / 2;
  if (dy < 0) {
    dy = -dy;
  }
  if (width >= 240 && dy > (width * 23 + 50) / 100) {
    return (int16_t)((width * 18 + 50) / 100);
  }
  return round_side_margin(width);
}
#endif

// ---------------------------------------------------------------------------
// Icon table: index == pebble.resources.media order in package.json.
// Index 0 is the generic icon (ICON_SCRIPT_TEXT); unknown/empty -> 0.
// ---------------------------------------------------------------------------

static const uint32_t ICONS[] = {
  RESOURCE_ID_ICON_SCRIPT_TEXT,
  RESOURCE_ID_ICON_LIGHTBULB,
  RESOURCE_ID_ICON_LIGHTBULB_ON,
  RESOURCE_ID_ICON_LOCK,
  RESOURCE_ID_ICON_LOCK_OPEN,
  RESOURCE_ID_ICON_HOME,
  RESOURCE_ID_ICON_POWER,
  RESOURCE_ID_ICON_PLAY,
  RESOURCE_ID_ICON_PAUSE,
  RESOURCE_ID_ICON_STOP,
  RESOURCE_ID_ICON_BELL,
  RESOURCE_ID_ICON_BELL_RING,
  RESOURCE_ID_ICON_ALARM,
  RESOURCE_ID_ICON_TIMER,
  RESOURCE_ID_ICON_CLOCK,
  RESOURCE_ID_ICON_CALENDAR,
  RESOURCE_ID_ICON_CALENDAR_CHECK,
  RESOURCE_ID_ICON_DOOR,
  RESOURCE_ID_ICON_GARAGE,
  RESOURCE_ID_ICON_GARAGE_OPEN,
  RESOURCE_ID_ICON_CAMERA,
  RESOURCE_ID_ICON_VIDEO,
  RESOURCE_ID_ICON_MOTION_SENSOR,
  RESOURCE_ID_ICON_THERMOMETER,
  RESOURCE_ID_ICON_WEATHER_SUNNY,
  RESOURCE_ID_ICON_WEATHER_NIGHT,
  RESOURCE_ID_ICON_WATER,
  RESOURCE_ID_ICON_WATER_OUTLINE,
  RESOURCE_ID_ICON_FIRE,
  RESOURCE_ID_ICON_FAN,
  RESOURCE_ID_ICON_AIR_CONDITIONER,
  RESOURCE_ID_ICON_RADIATOR,
  RESOURCE_ID_ICON_SPEAKER,
  RESOURCE_ID_ICON_TELEVISION,
  RESOURCE_ID_ICON_VOLUME_HIGH,
  RESOURCE_ID_ICON_MUSIC_NOTE,
  RESOURCE_ID_ICON_PHONE,
  RESOURCE_ID_ICON_MESSAGE,
  RESOURCE_ID_ICON_EMAIL,
  RESOURCE_ID_ICON_ACCOUNT,
  RESOURCE_ID_ICON_KEY,
  RESOURCE_ID_ICON_SHIELD,
  RESOURCE_ID_ICON_SHIELD_CHECK,
  RESOURCE_ID_ICON_EYE,
  RESOURCE_ID_ICON_CHECK,
  RESOURCE_ID_ICON_CLOSE,
  RESOURCE_ID_ICON_PLUS,
  RESOURCE_ID_ICON_MINUS,
  RESOURCE_ID_ICON_STAR,
  RESOURCE_ID_ICON_HEART,
  RESOURCE_ID_ICON_LEAF,
  RESOURCE_ID_ICON_CAR,
  RESOURCE_ID_ICON_LIGHT_SWITCH,
  RESOURCE_ID_ICON_POWER_PLUG,
  RESOURCE_ID_ICON_REMOTE,
  RESOURCE_ID_ICON_BLUETOOTH,
  RESOURCE_ID_ICON_WIFI,
  RESOURCE_ID_ICON_CLOUD,
  RESOURCE_ID_ICON_REFRESH,
  RESOURCE_ID_ICON_COG,
  RESOURCE_ID_ICON_ALERT,
  RESOURCE_ID_ICON_INFORMATION,
  RESOURCE_ID_ICON_FLASH,
  RESOURCE_ID_ICON_PIN,
  RESOURCE_ID_ICON_MAP_MARKER,
  RESOURCE_ID_ICON_ROBOT,
  RESOURCE_ID_ICON_LAMP,
  RESOURCE_ID_ICON_WINDOW_CLOSED,
  RESOURCE_ID_ICON_BLINDS,
  RESOURCE_ID_ICON_WASHING_MACHINE,
  RESOURCE_ID_ICON_FRIDGE,
  RESOURCE_ID_ICON_COFFEE,
  RESOURCE_ID_ICON_DOORBELL,
  RESOURCE_ID_ICON_CCTV,
  RESOURCE_ID_ICON_ALARM_LIGHT_OUTLINE,
  RESOURCE_ID_ICON_SMOKE_DETECTOR,
  RESOURCE_ID_ICON_SOLAR_POWER,
  RESOURCE_ID_ICON_BANK,
  RESOURCE_ID_ICON_CURRENCY_EUR,
};

// White-glyph variants of the same table, used on dark backgrounds. The
// 1-bit decode of grayscale PNGs paints white with GCompOpSet; these RGBA
// glyphs composite their own color, so dark rows pick the white variant.
static const uint32_t ICONS_WHITE[] = {
  RESOURCE_ID_ICON_SCRIPT_TEXT_WHITE,
  RESOURCE_ID_ICON_LIGHTBULB_WHITE,
  RESOURCE_ID_ICON_LIGHTBULB_ON_WHITE,
  RESOURCE_ID_ICON_LOCK_WHITE,
  RESOURCE_ID_ICON_LOCK_OPEN_WHITE,
  RESOURCE_ID_ICON_HOME_WHITE,
  RESOURCE_ID_ICON_POWER_WHITE,
  RESOURCE_ID_ICON_PLAY_WHITE,
  RESOURCE_ID_ICON_PAUSE_WHITE,
  RESOURCE_ID_ICON_STOP_WHITE,
  RESOURCE_ID_ICON_BELL_WHITE,
  RESOURCE_ID_ICON_BELL_RING_WHITE,
  RESOURCE_ID_ICON_ALARM_WHITE,
  RESOURCE_ID_ICON_TIMER_WHITE,
  RESOURCE_ID_ICON_CLOCK_WHITE,
  RESOURCE_ID_ICON_CALENDAR_WHITE,
  RESOURCE_ID_ICON_CALENDAR_CHECK_WHITE,
  RESOURCE_ID_ICON_DOOR_WHITE,
  RESOURCE_ID_ICON_GARAGE_WHITE,
  RESOURCE_ID_ICON_GARAGE_OPEN_WHITE,
  RESOURCE_ID_ICON_CAMERA_WHITE,
  RESOURCE_ID_ICON_VIDEO_WHITE,
  RESOURCE_ID_ICON_MOTION_SENSOR_WHITE,
  RESOURCE_ID_ICON_THERMOMETER_WHITE,
  RESOURCE_ID_ICON_WEATHER_SUNNY_WHITE,
  RESOURCE_ID_ICON_WEATHER_NIGHT_WHITE,
  RESOURCE_ID_ICON_WATER_WHITE,
  RESOURCE_ID_ICON_WATER_OUTLINE_WHITE,
  RESOURCE_ID_ICON_FIRE_WHITE,
  RESOURCE_ID_ICON_FAN_WHITE,
  RESOURCE_ID_ICON_AIR_CONDITIONER_WHITE,
  RESOURCE_ID_ICON_RADIATOR_WHITE,
  RESOURCE_ID_ICON_SPEAKER_WHITE,
  RESOURCE_ID_ICON_TELEVISION_WHITE,
  RESOURCE_ID_ICON_VOLUME_HIGH_WHITE,
  RESOURCE_ID_ICON_MUSIC_NOTE_WHITE,
  RESOURCE_ID_ICON_PHONE_WHITE,
  RESOURCE_ID_ICON_MESSAGE_WHITE,
  RESOURCE_ID_ICON_EMAIL_WHITE,
  RESOURCE_ID_ICON_ACCOUNT_WHITE,
  RESOURCE_ID_ICON_KEY_WHITE,
  RESOURCE_ID_ICON_SHIELD_WHITE,
  RESOURCE_ID_ICON_SHIELD_CHECK_WHITE,
  RESOURCE_ID_ICON_EYE_WHITE,
  RESOURCE_ID_ICON_CHECK_WHITE,
  RESOURCE_ID_ICON_CLOSE_WHITE,
  RESOURCE_ID_ICON_PLUS_WHITE,
  RESOURCE_ID_ICON_MINUS_WHITE,
  RESOURCE_ID_ICON_STAR_WHITE,
  RESOURCE_ID_ICON_HEART_WHITE,
  RESOURCE_ID_ICON_LEAF_WHITE,
  RESOURCE_ID_ICON_CAR_WHITE,
  RESOURCE_ID_ICON_LIGHT_SWITCH_WHITE,
  RESOURCE_ID_ICON_POWER_PLUG_WHITE,
  RESOURCE_ID_ICON_REMOTE_WHITE,
  RESOURCE_ID_ICON_BLUETOOTH_WHITE,
  RESOURCE_ID_ICON_WIFI_WHITE,
  RESOURCE_ID_ICON_CLOUD_WHITE,
  RESOURCE_ID_ICON_REFRESH_WHITE,
  RESOURCE_ID_ICON_COG_WHITE,
  RESOURCE_ID_ICON_ALERT_WHITE,
  RESOURCE_ID_ICON_INFORMATION_WHITE,
  RESOURCE_ID_ICON_FLASH_WHITE,
  RESOURCE_ID_ICON_PIN_WHITE,
  RESOURCE_ID_ICON_MAP_MARKER_WHITE,
  RESOURCE_ID_ICON_ROBOT_WHITE,
  RESOURCE_ID_ICON_LAMP_WHITE,
  RESOURCE_ID_ICON_WINDOW_CLOSED_WHITE,
  RESOURCE_ID_ICON_BLINDS_WHITE,
  RESOURCE_ID_ICON_WASHING_MACHINE_WHITE,
  RESOURCE_ID_ICON_FRIDGE_WHITE,
  RESOURCE_ID_ICON_COFFEE_WHITE,
  RESOURCE_ID_ICON_DOORBELL_WHITE,
  RESOURCE_ID_ICON_CCTV_WHITE,
  RESOURCE_ID_ICON_ALARM_LIGHT_OUTLINE_WHITE,
  RESOURCE_ID_ICON_SMOKE_DETECTOR_WHITE,
  RESOURCE_ID_ICON_SOLAR_POWER_WHITE,
  RESOURCE_ID_ICON_BANK_WHITE,
  RESOURCE_ID_ICON_CURRENCY_EUR_WHITE,
};

#define ICON_COUNT ((uint8_t)(sizeof(ICONS) / sizeof(ICONS[0])))

//! Map a curated icon index to a resource id; out-of-range clamps to index 0.
static uint32_t icon_resource(uint8_t idx) {
  if (idx >= ICON_COUNT) {
    return ICONS[0];
  }
  return ICONS[idx];
}

//! Same, for the white-glyph variant set (dark backgrounds).
static uint32_t icon_resource_white(uint8_t idx) {
  if (idx >= ICON_COUNT) {
    return ICONS_WHITE[0];
  }
  return ICONS_WHITE[idx];
}

// ---------------------------------------------------------------------------
// Type symbols: '$' (script, a plain ASCII glyph) and a filled play triangle
// (scene, drawn via GPath — U+25B6 is not covered by the system fonts).
// One shared path, repositioned with gpath_move_to per draw.
// ---------------------------------------------------------------------------

static const GPathInfo SCENE_TRI_PATH_INFO = {
  .num_points = 3,
  .points = (GPoint[]) { { 0, -4 }, { 0, 4 }, { 8, 0 } },
};

static GPath *s_scene_tri = NULL;

// ---------------------------------------------------------------------------
// Persisted shortcut storage
// ---------------------------------------------------------------------------

typedef struct {
  char key[64];
  uint8_t type;     // 0 = script, 1 = scene (HA domain of the shortcut)
  char name[48];
  char area[32];
  uint8_t icon_idx;
  uint8_t missing;  // 1 = entity no longer exists in Home Assistant
  uint8_t confirm;  // 1 = require approval before executing
  char labels[64];  // HA entity labels (tags), comma-joined
  char icon_name[40]; // mdi icon name without prefix (category line)
} Shortcut;

static Shortcut s_shortcuts[MAX_SHORTCUTS];
static uint16_t s_shortcut_count;
static bool s_confirm_enabled;
static char s_base_url[256];
static char s_token[256];
static GColor s_accent;
static uint8_t s_accent_argb;
static uint32_t s_accent_hex;
static bool s_dark_mode;
static bool s_touch_enabled;
static int32_t s_autoclose_seconds; // 0 = never close automatically
static uint8_t s_subtitle_fields = SUBTITLE_FULL; // main-screen info line mask
static bool s_vibrate_enabled = true; // 1 = haptics on (watch-menu setting)
// Label filter: show only entities carrying this HA label ("" = every label).
// Chosen from the watch menu; the JS applies it to the browse response.
static char s_label_filter[LABEL_NAME_LEN];
static char s_label_names[MAX_FILTER_LABELS][LABEL_NAME_LEN]; // labels of the last fetch
static uint8_t s_label_name_count;
static char s_label_list_raw[200]; // last '\n'-joined list, as received (persisted)

static void label_list_update(const char *joined);

static AppTimer *s_autoclose_timer;

//! Haptic helpers: every vibration in the app goes through these, so the
//! watch-menu "Vibrations" ON/OFF setting silences all of them.
static void vibe_pulse(void) { if (s_vibrate_enabled) vibes_short_pulse(); }
static void vibe_double(void) { if (s_vibrate_enabled) vibes_double_pulse(); }

//! A shortcut's identity is (type, key): scene.pebble_test and
//! script.pebble_test coexist as distinct shortcuts.
static const char *TYPE_DOMAIN(uint8_t type) {
  return type ? "scene" : "script";
}

//! Write the full entity id ("script.<key>" / "scene.<key>") of a shortcut.
static void shortcut_entity_id(const Shortcut *sc, char *buf, size_t len) {
  snprintf(buf, len, "%s.%s", TYPE_DOMAIN(sc->type), sc->key);
}

static int32_t shortcut_index_for_type(uint8_t type, const char *key) {
  if (!key || !key[0]) {
    return -1;
  }
  for (uint16_t i = 0; i < s_shortcut_count; i++) {
    if (s_shortcuts[i].type == type && strcmp(s_shortcuts[i].key, key) == 0) {
      return (int32_t)i;
    }
  }
  return -1;
}

//! Look up a shortcut by its full entity id ("script.<key>" / "scene.<key>").
static int32_t shortcut_index_for_entity(const char *entity_id) {
  if (!entity_id || !entity_id[0]) {
    return -1;
  }
  const char *dot = strchr(entity_id, '.');
  if (!dot || dot == entity_id || !dot[1]) {
    return -1;
  }
  uint8_t type = (strncmp(entity_id, "scene.", 6) == 0) ? 1 : 0;
  return shortcut_index_for_type(type, dot + 1);
}

static void persist_save(void) {
  persist_write_int(PERSIST_KEY_COUNT, (int32_t)s_shortcut_count);
  for (uint16_t i = 0; i < s_shortcut_count; i++) {
    persist_write_data(PERSIST_KEY_SHORTCUT_BASE + i, &s_shortcuts[i], sizeof(Shortcut));
  }
  // Delete stale keys when the list shrank.
  for (uint16_t i = s_shortcut_count; i < MAX_SHORTCUTS; i++) {
    if (persist_exists(PERSIST_KEY_SHORTCUT_BASE + i)) {
      persist_delete(PERSIST_KEY_SHORTCUT_BASE + i);
    }
  }
}

static void persist_load(void) {
  int32_t count = persist_read_int(PERSIST_KEY_COUNT);
  if (count < 0 || count > MAX_SHORTCUTS) {
    count = 0;
  }
  s_shortcut_count = (uint16_t)count;
  for (uint16_t i = 0; i < s_shortcut_count; i++) {
    Shortcut *sc = &s_shortcuts[i];
    memset(sc, 0, sizeof(Shortcut)); // new fields (labels/icon_name) must be clean
    int n = persist_read_data(PERSIST_KEY_SHORTCUT_BASE + i, sc, sizeof(Shortcut));
    if (n < (int)sizeof(Shortcut)) {
      sc->type = 0;    // pre-scene blobs are all scripts
      sc->missing = 0; // pre-missing / missing-era blobs lack these bytes
      sc->confirm = 0;
    }
  }
  s_confirm_enabled = persist_read_int(PERSIST_KEY_CONFIRM) != 0;

  persist_read_string(PERSIST_KEY_BASEURL, s_base_url, sizeof(s_base_url));
  persist_read_string(PERSIST_KEY_TOKEN, s_token, sizeof(s_token));

  s_accent_hex = (uint32_t)persist_read_int(PERSIST_KEY_ACCENT);
  if (s_accent_hex <= 255) {
    // 0 = unset; <=255 = the legacy broken GColor8-byte value -> use the default.
    s_accent_hex = DEFAULT_ACCENT_HEX;
  }
  s_accent = GColorFromHEX(s_accent_hex);
  s_accent_argb = s_accent.argb;
  s_dark_mode = persist_read_int(PERSIST_KEY_DARKMODE) != 0;
  // Touch navigation ON by default (the toggle is an escape hatch); only an
  // explicit stored OFF disables it.
  s_touch_enabled = !persist_exists(PERSIST_KEY_TOUCH) ||
                    persist_read_int(PERSIST_KEY_TOUCH) != 0;
  s_autoclose_seconds = persist_read_int(PERSIST_KEY_AUTOCLOSE);
  // Whitelist: only the settings-page choices are valid; anything else = never.
  if (s_autoclose_seconds != 3 && s_autoclose_seconds != 5 && s_autoclose_seconds != 10 &&
      s_autoclose_seconds != 15 && s_autoclose_seconds != 30) {
    s_autoclose_seconds = 0;
  }
  s_subtitle_fields = (uint8_t)persist_read_int(PERSIST_KEY_SUBTITLE);
  if (!subtitle_preset_valid(s_subtitle_fields)) {
    s_subtitle_fields = SUBTITLE_FULL; // unset/corrupt -> full line
  }
  // Haptics default ON; only an explicit stored OFF disables them.
  s_vibrate_enabled = !persist_exists(PERSIST_KEY_VIBRATE) ||
                      persist_read_int(PERSIST_KEY_VIBRATE) != 0;
  // Label filter default: no filter (every label listed).
  s_label_filter[0] = '\0';
  if (persist_exists(PERSIST_KEY_LABELFILTER)) {
    persist_read_string(PERSIST_KEY_LABELFILTER, s_label_filter, sizeof(s_label_filter));
  }
  // The offered label names come from the last browse and are cached in
  // flash, so the Filter row cycles correctly on the first open, before any
  // fetch has had a chance to answer.
  s_label_list_raw[0] = '\0';
  if (persist_exists(PERSIST_KEY_LABELLIST)) {
    persist_read_string(PERSIST_KEY_LABELLIST, s_label_list_raw, sizeof(s_label_list_raw));
  }
  label_list_update(s_label_list_raw);
}

static void persist_save_config(const char *base_url, const char *token, bool confirm,
                                uint32_t accent_hex, bool dark_mode, bool touch_enabled,
                                int32_t autoclose_seconds) {
  if (base_url) {
    strncpy(s_base_url, base_url, sizeof(s_base_url) - 1);
    s_base_url[sizeof(s_base_url) - 1] = '\0';
    persist_write_string(PERSIST_KEY_BASEURL, s_base_url);
  }
  if (token) {
    strncpy(s_token, token, sizeof(s_token) - 1);
    s_token[sizeof(s_token) - 1] = '\0';
    persist_write_string(PERSIST_KEY_TOKEN, s_token);
  }
  s_confirm_enabled = confirm;
  persist_write_int(PERSIST_KEY_CONFIRM, s_confirm_enabled ? 1 : 0);
  if (accent_hex != 0) {
    s_accent_hex = accent_hex;
    s_accent = GColorFromHEX(s_accent_hex);
    s_accent_argb = s_accent.argb;
    persist_write_int(PERSIST_KEY_ACCENT, (int32_t)s_accent_hex);
  }
  s_dark_mode = dark_mode;
  persist_write_int(PERSIST_KEY_DARKMODE, s_dark_mode ? 1 : 0);
  s_touch_enabled = touch_enabled;
  persist_write_int(PERSIST_KEY_TOUCH, s_touch_enabled ? 1 : 0);
  if (autoclose_seconds != 3 && autoclose_seconds != 5 && autoclose_seconds != 10 &&
      autoclose_seconds != 15 && autoclose_seconds != 30) {
    autoclose_seconds = 0;
  }
  s_autoclose_seconds = autoclose_seconds;
  persist_write_int(PERSIST_KEY_AUTOCLOSE, s_autoclose_seconds);
}

// ---------------------------------------------------------------------------
// Result dialog (built from scratch: colored background + centered text +
// slide-in + animated ellipsis while working; auto-dismiss for finals)
// ---------------------------------------------------------------------------

static Window *s_dialog_window;
static Layer *s_dialog_bg;
static TextLayer *s_dialog_text;    // title: prompt name / status (GOTHIC_24)
static TextLayer *s_dialog_hint;    // button hints (GOTHIC_18), confirm/delete only
static BitmapLayer *s_dialog_icon;  // shortcut icon, centered above the title
static GBitmap *s_dialog_icon_bmp;
static AppTimer *s_timeout_timer;
static AppTimer *s_dismiss_timer;
static AppTimer *s_pulse_timer;
static bool s_dialog_active;
static bool s_dialog_confirm;
static bool s_dialog_delete;
static char s_dialog_text_buf[128];
static char s_dialog_hint_buf[64];
static uint8_t s_pulse_phase;
static GColor s_dialog_color;

// Raw press state for the UP+DOWN confirm chord. Pressing both arms the
// confirmation; it executes only once both buttons are released, so no
// held button is delivered to the main window's click recognizers when
// the dialog pops (which would nudge the menu selection one row).
static bool s_chord_up;
static bool s_chord_down;
static bool s_chord_armed;

static void start_execute(const char *entity_id);

typedef struct {
  char entity_id[72]; // full entity id ("script.<key>" / "scene.<key>")
  char name[48];
  uint8_t icon_idx;
} ConfirmCtx;

static ConfirmCtx s_confirm_ctx;

// Row-level execution feedback: the executing shortcut's row turns green
// ('LAUNCHED') while sending and after success, red ('FAILED') on error.
static MenuLayer *s_main_menu;

typedef enum {
  EXEC_NONE = 0,
  EXEC_LAUNCHING = 1,
  EXEC_DONE = 2,
  EXEC_FAILED = 3,
} ExecState;

static int32_t s_exec_row = -1;
static ExecState s_exec_state = EXEC_NONE;
static char s_exec_error[32];
static AppTimer *s_exec_revert_timer;

#define EXEC_REVERT_DONE_MS 1200
#define EXEC_REVERT_FAILED_MS 2200

static void arm_exec_revert(void);
static void exec_revert_cb(void *data) {
  s_exec_revert_timer = NULL;
  s_exec_row = -1;
  s_exec_state = EXEC_NONE;
  menu_layer_reload_data(s_main_menu);
}

static void arm_exec_revert(void) {
  if (s_exec_revert_timer) { app_timer_cancel(s_exec_revert_timer); s_exec_revert_timer = NULL; }
  s_exec_revert_timer = app_timer_register(
      s_exec_state == EXEC_FAILED ? EXEC_REVERT_FAILED_MS : EXEC_REVERT_DONE_MS,
      exec_revert_cb, NULL);
}

static void clear_exec_overlay(void) {
  if (s_exec_revert_timer) { app_timer_cancel(s_exec_revert_timer); s_exec_revert_timer = NULL; }
  s_exec_row = -1;
  s_exec_state = EXEC_NONE;
}

// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// Automatic close: an idle timeout on the main screen. Armed when the main
// window appears and reset on every interaction; when it fires the app
// returns to the watchface. Never fires while an execution overlay is up or
// while the user is in any other window (those cancel the timer).
// ---------------------------------------------------------------------------

static void cancel_autoclose(void) {
  if (s_autoclose_timer) {
    app_timer_cancel(s_autoclose_timer);
    s_autoclose_timer = NULL;
  }
}

static void cancel_autoclose(void);
static void arm_autoclose(void);

static void autoclose_cb(void *data) {
  s_autoclose_timer = NULL;
  if (s_exec_row >= 0 && s_exec_state != EXEC_NONE) {
    // An execution is still in flight: re-arm instead of closing.
    arm_autoclose();
    return;
  }
  // Pop every window: the watchface reappears, i.e. the app "closes".
  window_stack_pop_all(true);
}

static void arm_autoclose(void) {
  cancel_autoclose();
  if (s_autoclose_seconds > 0) {
    s_autoclose_timer = app_timer_register((uint32_t)s_autoclose_seconds * 1000,
                                           autoclose_cb, NULL);
  }
}

static MenuLayer *s_main_menu;

static GColor theme_bg(void);
static GColor theme_fg(void);
static GColor theme_muted(void);
static void apply_theme(void);

//! Fill the dialog background with the current color.
static void dialog_bg_update_proc(Layer *layer, GContext *ctx) {
  graphics_context_set_fill_color(ctx, s_dialog_color);
  graphics_fill_rect(ctx, layer_get_bounds(layer), 0, GCornerNone);
}

static void dialog_show_final(bool success, const char *text);
static void dialog_unload(Window *window);
static void dialog_dismiss_cb(void *data);
static void delete_shortcut_idx(int32_t idx);

static void dialog_confirm_select(ClickRecognizerRef rec, void *ctx) {
  if (!s_dialog_delete) {
    return; // confirmation mode: SELECT is inert, UP+DOWN together confirms
  }
  // Missing-in-HA prompt: SELECT deletes the shortcut.
  dialog_dismiss_cb(NULL);
  delete_shortcut_idx(shortcut_index_for_entity(s_confirm_ctx.entity_id));
}

static void dialog_confirm_cancel(ClickRecognizerRef rec, void *ctx) {
  if (s_dialog_delete) {
    // Missing-in-HA prompt: BACK keeps the shortcut (HA may be
    // temporarily unreachable or the script only momentarily gone).
    dialog_dismiss_cb(NULL);
    return;
  }
  if (!s_dialog_confirm) return;
  s_dialog_confirm = false;
  dialog_dismiss_cb(NULL);
}

//! Pressing both UP and DOWN at once arms the confirmation; execution
//! happens in dialog_chord_release_check once both buttons are released.
static void dialog_chord_check(void) {
  if (!s_dialog_confirm || !s_chord_up || !s_chord_down) {
    return;
  }
  s_dialog_confirm = false;
  s_chord_armed = true;
}

//! Both buttons were held; now that both are up, dismiss the dialog and
//! run the standard execute flow so the main menu shows the exec overlay
//! exactly as when executing without confirmation. Waiting for the full
//! release keeps the pop from delivering a held button to the main menu
//! (which would move its selection one row up/down).
static void dialog_chord_release_check(void) {
  if (!s_chord_armed || s_chord_up || s_chord_down) {
    return;
  }
  s_chord_armed = false;
  dialog_dismiss_cb(NULL);
  start_execute(s_confirm_ctx.entity_id);
}

//! Raw UP/DOWN chord: the *_down handlers fire on press, the *_up handlers
//! on release. A stray tap on either button alone (or on SELECT) never
//! arms the confirm; execution waits for the release of both.
static void dialog_chord_up_down(ClickRecognizerRef rec, void *ctx) {
  s_chord_up = true;
  dialog_chord_check();
}

static void dialog_chord_up_up(ClickRecognizerRef rec, void *ctx) {
  s_chord_up = false;
  dialog_chord_release_check();
}

static void dialog_chord_down_down(ClickRecognizerRef rec, void *ctx) {
  s_chord_down = true;
  dialog_chord_check();
}

static void dialog_chord_down_up(ClickRecognizerRef rec, void *ctx) {
  s_chord_down = false;
  dialog_chord_release_check();
}

static void dialog_click_config_provider(void *ctx) {
  window_raw_click_subscribe(BUTTON_ID_UP, dialog_chord_up_down, dialog_chord_up_up, NULL);
  window_raw_click_subscribe(BUTTON_ID_DOWN, dialog_chord_down_down, dialog_chord_down_up, NULL);
  window_single_click_subscribe(BUTTON_ID_SELECT, dialog_confirm_select);
  window_single_click_subscribe(BUTTON_ID_BACK, dialog_confirm_cancel);
}

static void dialog_dismiss_cb(void *data) {
  s_dismiss_timer = NULL;
  // Pop only the dialog: the app stays alive (exiting mid-AppMessage-stream
  // crashed on use-after-free of windows/animation objects).
  if (s_dialog_window) {
    window_stack_remove(s_dialog_window, true);
  }
}

static void request_timeout_cb(void *data) {
  s_timeout_timer = NULL;
  if (s_exec_row >= 0) {
    s_exec_state = EXEC_FAILED;
    snprintf(s_exec_error, sizeof(s_exec_error), "Timeout");
    vibe_double();
    arm_exec_revert();
    menu_layer_reload_data(s_main_menu);
  }
}

static void pulse_tick_cb(void *data) {
  static const char *phases[] = {
    "Sending", "Sending.", "Sending..", "Sending...",
  };
  s_pulse_phase = (uint8_t)((s_pulse_phase + 1) % 4);
  text_layer_set_text(s_dialog_text, phases[s_pulse_phase]);
}

static void dialog_cancel_timers(void) {
  if (s_timeout_timer) {
    app_timer_cancel(s_timeout_timer);
    s_timeout_timer = NULL;
  }
  if (s_dismiss_timer) {
    app_timer_cancel(s_dismiss_timer);
    s_dismiss_timer = NULL;
  }
  if (s_pulse_timer) {
    app_timer_cancel(s_pulse_timer);
    s_pulse_timer = NULL;
  }
}

//! Position the dialog layers. With the shortcut icon: the whole block
//! (icon | title | hint) is vertically centered. Without it (working /
//! final dialogs) the title alone is centered; the hint stays hidden.
static void dialog_layout(void) {
  GRect b = layer_get_bounds(s_dialog_bg);
#if defined(PBL_ROUND)
  const int16_t side = round_side_margin(b.size.w);
#else
  const int16_t side = 8;
#endif
  if (!layer_get_hidden(bitmap_layer_get_layer(s_dialog_icon))) {
    int16_t top = (b.size.h - (DIALOG_ICON_SIZE + DIALOG_ICON_GAP +
                                DIALOG_TITLE_H + DIALOG_HINT_GAP + DIALOG_HINT_H)) / 2;
    layer_set_frame(bitmap_layer_get_layer(s_dialog_icon),
                    GRect((b.size.w - DIALOG_ICON_SIZE) / 2, top,
                          DIALOG_ICON_SIZE, DIALOG_ICON_SIZE));
    layer_set_frame(text_layer_get_layer(s_dialog_text),
                    GRect(side, top + DIALOG_ICON_SIZE + DIALOG_ICON_GAP,
                          b.size.w - 2 * side, DIALOG_TITLE_H));
    layer_set_frame(text_layer_get_layer(s_dialog_hint),
                    GRect(side, top + DIALOG_ICON_SIZE + DIALOG_ICON_GAP +
                              DIALOG_TITLE_H + DIALOG_HINT_GAP,
                          b.size.w - 2 * side, DIALOG_HINT_H));
  } else {
    int16_t top = (b.size.h - DIALOG_TITLE_H) / 2;
    layer_set_frame(text_layer_get_layer(s_dialog_text),
                    GRect(side, top, b.size.w - 2 * side, DIALOG_TITLE_H));
  }
}

//! Show the shortcut's white glyph centered above the title (confirm /
//! delete prompts). The bitmap is (re)created lazily — dialog_prepare
//! destroyed the previous one.
static void dialog_show_icon(void) {
  if (!s_dialog_icon_bmp) {
    s_dialog_icon_bmp = gbitmap_create_with_resource(
        icon_resource_white(s_confirm_ctx.icon_idx));
    bitmap_layer_set_bitmap(s_dialog_icon, s_dialog_icon_bmp);
  }
  layer_set_hidden(bitmap_layer_get_layer(s_dialog_icon), false);
  dialog_layout();
}

static void dialog_create(void) {
  if (s_dialog_active) {
    return;
  }
  s_dialog_window = window_create();
  window_set_window_handlers(s_dialog_window, (WindowHandlers){
    .unload = dialog_unload,
  });
  window_set_click_config_provider(s_dialog_window, dialog_click_config_provider);

  Layer *root = window_get_root_layer(s_dialog_window);
  GRect bounds = layer_get_bounds(root);

  s_dialog_bg = layer_create(bounds);
  layer_set_update_proc(s_dialog_bg, dialog_bg_update_proc);
  s_dialog_color = GColorGreen;
  layer_add_child(root, s_dialog_bg);

  s_dialog_icon = bitmap_layer_create(GRect(0, 0, DIALOG_ICON_SIZE, DIALOG_ICON_SIZE));
  bitmap_layer_set_background_color(s_dialog_icon, GColorClear);
  bitmap_layer_set_compositing_mode(s_dialog_icon, GCompOpSet);
  bitmap_layer_set_alignment(s_dialog_icon, GAlignCenter);
  layer_set_hidden(bitmap_layer_get_layer(s_dialog_icon), true);
  layer_add_child(s_dialog_bg, bitmap_layer_get_layer(s_dialog_icon));

  s_dialog_text = text_layer_create(GRect(8, 0, bounds.size.w - 16, DIALOG_TITLE_H));
#if defined(PBL_ROUND)
  // Round 180px screens need the narrower copy; 260px keeps the large type.
  text_layer_set_font(s_dialog_text, fonts_get_system_font(
      bounds.size.w >= 240 ? FONT_KEY_GOTHIC_24_BOLD : FONT_KEY_GOTHIC_18_BOLD));
#else
  text_layer_set_font(s_dialog_text, fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD));
#endif
  text_layer_set_text_alignment(s_dialog_text, GTextAlignmentCenter);
  text_layer_set_overflow_mode(s_dialog_text, GTextOverflowModeWordWrap);
  text_layer_set_background_color(s_dialog_text, GColorClear);
  text_layer_set_text_color(s_dialog_text, GColorWhite);
  layer_add_child(s_dialog_bg, text_layer_get_layer(s_dialog_text));

  s_dialog_hint = text_layer_create(GRect(8, 0, bounds.size.w - 16, DIALOG_HINT_H));
#if defined(PBL_ROUND)
  text_layer_set_font(s_dialog_hint, fonts_get_system_font(
      bounds.size.w >= 240 ? FONT_KEY_GOTHIC_18_BOLD : FONT_KEY_GOTHIC_14_BOLD));
#else
  text_layer_set_font(s_dialog_hint, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD));
#endif
  text_layer_set_text_alignment(s_dialog_hint, GTextAlignmentCenter);
  text_layer_set_overflow_mode(s_dialog_hint, GTextOverflowModeWordWrap);
  text_layer_set_background_color(s_dialog_hint, GColorClear);
  text_layer_set_text_color(s_dialog_hint, GColorWhite);
  layer_set_hidden(text_layer_get_layer(s_dialog_hint), true);
  layer_add_child(s_dialog_bg, text_layer_get_layer(s_dialog_hint));

  s_dialog_active = true;
  dialog_layout();
  window_stack_push(s_dialog_window, false);
}

//! Orange approval screen: UP+DOWN together confirms, BACK cancels.
//! Shared dialog setup: cancel timers, reset the interaction modes, paint
//! the background color, show white title text and pulse, hide the icon
//! and hint layers. The caller sets its mode flag and any extra layers
//! afterwards.
static void dialog_prepare(GColor color, const char *text) {
  dialog_cancel_timers();
  s_dialog_confirm = false;
  s_dialog_delete = false;
  s_chord_armed = false;
  s_dialog_color = color;
  layer_mark_dirty(s_dialog_bg);
  text_layer_set_text_color(s_dialog_text, GColorWhite);
  text_layer_set_text(s_dialog_text, text);
  if (s_dialog_icon) {
    layer_set_hidden(bitmap_layer_get_layer(s_dialog_icon), true);
    if (s_dialog_icon_bmp) {
      gbitmap_destroy(s_dialog_icon_bmp);
      s_dialog_icon_bmp = NULL;
    }
    layer_set_hidden(text_layer_get_layer(s_dialog_hint), true);
  }
  dialog_layout();
  vibe_pulse();
}

//! Remember the shortcut the dialog is about (name for the prompt, key for
//! the action, icon) — shared by the confirm and delete prompts.
static void dialog_capture(const Shortcut *sc) {
  // Precision-bound: the key fallback can exceed the name buffer.
  snprintf(s_confirm_ctx.name, sizeof(s_confirm_ctx.name), "%.*s",
           (int)sizeof(s_confirm_ctx.name) - 1, sc->name[0] ? sc->name : sc->key);
  shortcut_entity_id(sc, s_confirm_ctx.entity_id, sizeof(s_confirm_ctx.entity_id));
  s_confirm_ctx.icon_idx = sc->icon_idx;
}

static void dialog_show_confirm(const Shortcut *sc) {
  if (!s_dialog_active) {
    dialog_create();
  }
  dialog_capture(sc);
  snprintf(s_dialog_text_buf, sizeof(s_dialog_text_buf),
           "Run %s?", s_confirm_ctx.name);
  dialog_prepare(GColorOrange, s_dialog_text_buf);
  s_dialog_confirm = true;
  snprintf(s_dialog_hint_buf, sizeof(s_dialog_hint_buf),
           "UP + DOWN: confirm\nBACK: cancel");
  text_layer_set_text(s_dialog_hint, s_dialog_hint_buf);
  layer_set_hidden(text_layer_get_layer(s_dialog_hint), false);
  dialog_show_icon();
}

//! Red prompt for a shortcut marked missing in Home Assistant: SELECT
//! deletes it from the launcher, BACK keeps it (HA may be temporarily
//! unreachable or the script only momentarily gone).
static void dialog_show_delete(const Shortcut *sc) {
  if (!s_dialog_active) {
    dialog_create();
  }
  dialog_capture(sc);
  snprintf(s_dialog_text_buf, sizeof(s_dialog_text_buf),
           "Delete %s?", s_confirm_ctx.name);
  dialog_prepare(GColorRed, s_dialog_text_buf);
  s_dialog_delete = true;
  snprintf(s_dialog_hint_buf, sizeof(s_dialog_hint_buf),
           "SELECT: delete\nBACK: keep");
  text_layer_set_text(s_dialog_hint, s_dialog_hint_buf);
  layer_set_hidden(text_layer_get_layer(s_dialog_hint), false);
  dialog_show_icon();
}

//! Green working dialog (auto_dismiss = false, animated ellipsis).
static void dialog_show_working(const char *text) {
  if (!s_dialog_active) {
    dialog_create();
  }
  dialog_prepare(GColorGreen, text);
  s_pulse_phase = 3;
  s_pulse_timer = app_timer_register(PULSE_INTERVAL_MS, pulse_tick_cb, NULL);
}

//! Green (success) or red (failure) final dialog, auto-dismissed after 1.5s.
static void dialog_show_final(bool success, const char *text) {
  if (!s_dialog_active) {
    return;
  }
  dialog_prepare(success ? GColorGreen : GColorRed, text);
  if (!success) {
    vibe_double();
  }
  s_dismiss_timer = app_timer_register(RESULT_DISMISS_MS, dialog_dismiss_cb, NULL);
}

static void dialog_unload(Window *window) {
  dialog_cancel_timers();
  text_layer_destroy(s_dialog_hint);
  bitmap_layer_destroy(s_dialog_icon);
  if (s_dialog_icon_bmp) {
    gbitmap_destroy(s_dialog_icon_bmp);
    s_dialog_icon_bmp = NULL;
  }
  text_layer_destroy(s_dialog_text);
  layer_destroy(s_dialog_bg);
  window_destroy(s_dialog_window);
  s_dialog_window = NULL;
  s_dialog_active = false;
}

// ---------------------------------------------------------------------------
// Execute flow
// ---------------------------------------------------------------------------

static void start_execute(const char *entity_id);

static void execute_shortcut(const Shortcut *sc) {
  if (sc->confirm) {
    dialog_show_confirm(sc);
  } else {
    char entity_id[72];
    shortcut_entity_id(sc, entity_id, sizeof(entity_id));
    start_execute(entity_id);
  }
}

//! Kick off an execution by full entity id. The type is derived from the
//! domain prefix and forwarded so the JS posts to the right turn_on service.
static void start_execute(const char *entity_id) {
  cancel_autoclose(); // a new execution supersedes any pending auto-close
  int32_t idx = shortcut_index_for_entity(entity_id);
  if (idx >= 0) {
    clear_exec_overlay();
    s_exec_row = 1 + (int32_t)idx;
    s_exec_state = EXEC_LAUNCHING;
    s_exec_error[0] = '\0';
    menu_layer_reload_data(s_main_menu);
  }
  const char *dot = strchr(entity_id, '.');
  const char *key = dot ? dot + 1 : entity_id;
  uint8_t type = (strncmp(entity_id, "scene.", 6) == 0) ? 1 : 0;
  DictionaryIterator *iter;
  AppMessageResult res = app_message_outbox_begin(&iter);
  if (res == APP_MSG_OK) {
    dict_write_cstring(iter, MESSAGE_KEY_ScriptKey, key);
    dict_write_cstring(iter, MESSAGE_KEY_ScriptType, TYPE_DOMAIN(type));
    res = app_message_outbox_send();
  }
  if (res != APP_MSG_OK) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "Failed to send ScriptKey (%d)", (int)res);
    if (s_exec_row >= 0) {
      s_exec_state = EXEC_FAILED;
      vibe_double();
      menu_layer_reload_data(s_main_menu);
    }
    return;
  }
  vibe_pulse(); // launch feedback: the request went out
  s_timeout_timer = app_timer_register(REQUEST_TIMEOUT_MS, request_timeout_cb, NULL);
}

// ---------------------------------------------------------------------------
// Edit window (browse scripts on Home Assistant)
// ---------------------------------------------------------------------------

typedef struct {
  char key[64];
  uint8_t type;     // 0 = script, 1 = scene
  char name[48];
  char area[32];
  char labels[64];
  uint8_t icon_idx;
  char icon_name[40];
  uint8_t cycle;  // 0 = OFF, 1 = ON, 2 = CONFIRM (transient, from confirm flag)
  uint8_t missing; // 1 = entity no longer exists in Home Assistant
} ScriptEntry;

static ScriptEntry s_scripts[MAX_SHORTCUTS];
static uint16_t s_script_count;
static uint16_t s_script_expected;
static ScriptEntry s_pending;
static bool s_pending_active;

static Window *s_edit_window;
static MenuLayer *s_edit_menu;
static TextLayer *s_edit_status;
static Layer *s_edit_hints;
static bool s_edit_visible;
static void edit_hints_refresh(void);

static void edit_render(void);
static void edit_fetch_done(void);
static void metadata_apply(void);
static void fetch_timer_cancel(void);
static bool s_edit_update_mode;

static void edit_begin_collect(int32_t count) {
  s_script_count = 0;
  s_script_expected = (uint16_t)(count < 0 ? 0 : (count > MAX_SHORTCUTS ? MAX_SHORTCUTS : count));
  memset(&s_pending, 0, sizeof(s_pending));
  s_pending_active = false;
}

//! Split the '\n'-joined label list of the incoming browse header into
//! s_label_names, which the Filter row cycles through. The extra entries
//! beyond MAX_FILTER_LABELS are dropped (a SELECT cycle through more than 8 is
//! useless anyway) and names that do not fit are skipped rather than clipped:
//! the JS matches the filter against the full HA label name, so a clipped
//! name would select nothing and empty the picker with no visible reason.
static void label_list_update(const char *joined) {
  s_label_name_count = 0;
  const char *p = joined;
  while (*p && s_label_name_count < MAX_FILTER_LABELS) {
    const char *end = strchr(p, '\n');
    size_t len = end ? (size_t)(end - p) : strlen(p);
    if (len > 0 && len < LABEL_NAME_LEN) {
      memcpy(s_label_names[s_label_name_count], p, len);
      s_label_names[s_label_name_count][len] = '\0';
      s_label_name_count++;
    }
    if (!end) {
      break;
    }
    p = end + 1;
  }
}

//! Accept a label list from either fetch path (the browse header or a
//! labels-only reply): cache it in flash and rebuild the cycle list. Nothing
//! is waiting on this, so there is no loading state to clear.
static void label_list_store(const char *joined) {
  char incoming[sizeof(s_label_list_raw)];
  snprintf(incoming, sizeof(incoming), "%s", joined);
  // The list only changes when HA does; skip the flash write (and the record
  // churn behind it) when this is the same list the page just re-requested.
  if (strcmp(incoming, s_label_list_raw) != 0) {
    snprintf(s_label_list_raw, sizeof(s_label_list_raw), "%s", incoming);
    label_list_update(s_label_list_raw);
    persist_write_string(PERSIST_KEY_LABELLIST, s_label_list_raw);
  }
}

static void edit_commit_pending(void) {
  if (s_script_count >= MAX_SHORTCUTS) {
    s_pending_active = false;
    memset(&s_pending, 0, sizeof(s_pending));
    return;
  }
  // Picked shortcuts show ON (runs directly) or CONFIRM (asks first); others OFF.
  int32_t idx = shortcut_index_for_type(s_pending.type, s_pending.key);
  s_pending.cycle = (idx >= 0) ? (s_shortcuts[idx].confirm ? 2 : 1) : 0;
  s_scripts[s_script_count++] = s_pending;
  memset(&s_pending, 0, sizeof(s_pending));
  s_pending_active = false;
}

//! Collect one script/scene entry from an incoming message. Entries arrive as
//! {ScriptName, ScriptKey, ScriptType, ScriptArea, ScriptLabels, ScriptIcon};
//! a new ScriptName commits the previous entry and starts the next one.
static void edit_collect_script(DictionaryIterator *iter) {
  Tuple *t;
  if ((t = dict_find(iter, MESSAGE_KEY_ScriptName))) {
    if (s_pending_active) {
      edit_commit_pending();
    }
    s_pending_active = true;
    memset(&s_pending, 0, sizeof(s_pending));
    snprintf(s_pending.name, sizeof(s_pending.name), "%s", t->value->cstring);
  }
  if ((t = dict_find(iter, MESSAGE_KEY_ScriptKey))) {
    snprintf(s_pending.key, sizeof(s_pending.key), "%s", t->value->cstring);
  }
  if ((t = dict_find(iter, MESSAGE_KEY_ScriptType))) {
    s_pending.type = (strcmp(t->value->cstring, "scene") == 0) ? 1 : 0;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_ScriptArea))) {
    snprintf(s_pending.area, sizeof(s_pending.area), "%s", t->value->cstring);
  }
  if ((t = dict_find(iter, MESSAGE_KEY_ScriptLabels))) {
    snprintf(s_pending.labels, sizeof(s_pending.labels), "%s", t->value->cstring);
  }
  if ((t = dict_find(iter, MESSAGE_KEY_ScriptIcon))) {
    s_pending.icon_idx = (uint8_t)t->value->int32;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_ScriptIconName))) {
    snprintf(s_pending.icon_name, sizeof(s_pending.icon_name), "%s", t->value->cstring);
  }
  if (!s_pending_active || s_script_expected == 0) {
    return;
  }
  uint16_t have = (uint16_t)(s_script_count + 1);
  if (have >= s_script_expected) {
    edit_commit_pending();
    if (s_edit_update_mode) {
      metadata_apply();
    } else {
      edit_fetch_done();
    }
  }
}

//! Refresh stored shortcut metadata from the fetched list: names, areas,
//! labels, icon names, icons. Scripts absent from the fetch are marked
//! missing. Never adds/removes/reorders. Persists. Returns updated count.
static uint16_t refresh_shortcut_metadata(void) {
  // With a label filter active the fetch only covers the tagged subset, so a
  // shortcut that is merely untagged must not read as "gone from Home
  // Assistant": clear the flag for what came back, never raise it.
  if (!s_label_filter[0]) {
    for (uint16_t i = 0; i < s_shortcut_count; i++) {
      s_shortcuts[i].missing = 1;
    }
  }
  uint16_t updated = 0;
  for (uint16_t j = 0; j < s_script_count; j++) {
    int32_t idx = shortcut_index_for_type(s_scripts[j].type, s_scripts[j].key);
    if (idx >= 0) {
      Shortcut *sc = &s_shortcuts[idx];
      snprintf(sc->name, sizeof(sc->name), "%s",
               s_scripts[j].name[0] ? s_scripts[j].name : s_scripts[j].key);
      snprintf(sc->area, sizeof(sc->area), "%s", s_scripts[j].area);
      snprintf(sc->labels, sizeof(sc->labels), "%s", s_scripts[j].labels);
      snprintf(sc->icon_name, sizeof(sc->icon_name), "%s", s_scripts[j].icon_name);
      sc->icon_idx = s_scripts[j].icon_idx;
      sc->missing = 0;
      updated++;
    }
  }
  persist_save();
  return updated;
}

//! Update-only pass (sub-menu "Update metadata"): refresh + result dialog.
static void metadata_apply(void) {
  fetch_timer_cancel();
  uint16_t updated = refresh_shortcut_metadata();
  uint16_t missing = 0;
  for (uint16_t i = 0; i < s_shortcut_count; i++) {
    if (s_shortcuts[i].missing) {
      missing++;
    }
  }
  s_edit_update_mode = false;
  char msg[64];
  if (missing > 0) {
    snprintf(msg, sizeof(msg), "Updated %u, %u missing", updated, missing);
    dialog_show_final(false, msg);
  } else {
    snprintf(msg, sizeof(msg), "Updated %u shortcuts", updated);
    dialog_show_final(true, msg);
  }
}

static void edit_show_status(const char *text, GColor color) {
  if (!s_edit_status) {
    return;
  }
  text_layer_set_text_color(s_edit_status, color);
  text_layer_set_text(s_edit_status, text);
  layer_set_hidden(text_layer_get_layer(s_edit_status), false);
  edit_hints_refresh();
}

static void edit_hide_status(void) {
  if (s_edit_status) {
    layer_set_hidden(text_layer_get_layer(s_edit_status), true);
    edit_hints_refresh();
  }
}

static void edit_show_status_error(const char *text) {
  edit_show_status(text, GColorRed);
}

// ---------------------------------------------------------------------------
// Browse watchdog. The phone reports every failed hop (HTTP error, timeout,
// send failure), but if its JS dies mid-chain nothing ever comes back and the
// picker would sit on "Fetching..." for good. The timer is armed when the
// request goes out and cancelled by every completion path, so it only fires
// when the reply really stopped; it then checks the entry counters, which is
// the same condition the chain itself waits on.
// ---------------------------------------------------------------------------

static AppTimer *s_fetch_timer;

static void fetch_timer_cancel(void) {
  if (s_fetch_timer) {
    app_timer_cancel(s_fetch_timer);
    s_fetch_timer = NULL;
  }
}

static void fetch_timeout_cb(void *context) {
  s_fetch_timer = NULL;
  // The timer is armed only when the request goes out and cancelled by every
  // completion path, so a firing timer means one thing: the fetch never
  // finished. (Checking the entry counters instead would bail out exactly when
  // the phone died before sending the count, which is the worst stall.)
  if (s_edit_update_mode) {
    dialog_show_final(false, "Fetch error");
  } else if (s_edit_visible) {
    edit_show_status_error("Fetch error");
  }
}

static void fetch_timer_arm(void) {
  fetch_timer_cancel();
  s_fetch_timer = app_timer_register(FETCH_TIMEOUT_MS, fetch_timeout_cb, NULL);
}

// ---------------------------------------------------------------------------
// Outbox retry. Opening the Shortcuts page asks the phone for the label list,
// and tapping "Pick shortcuts" or "Update metadata" right after asks for the
// entity list; two outbox_begin calls that close together make the second
// return APP_MSG_BUSY. That is a timing artifact, not an error, so it is
// retried once instead of failing the screen the user just opened. One retry
// only: a busy outbox inside the retry is a real failure.
// ---------------------------------------------------------------------------

#define SEND_RETRY_MS 300
#define SEND_RETRY_SCRIPTS 1
#define SEND_RETRY_LABELS 2

static AppTimer *s_send_retry_timer;
static uint8_t s_send_retry_kind;
static bool s_send_retry_active; // true while the retry callback is running

static void sub_request_labels(void);
static void send_retry_cb(void *context);

static void send_retry_schedule(uint8_t kind) {
  s_send_retry_kind = kind;
  if (s_send_retry_timer) {
    app_timer_cancel(s_send_retry_timer);
  }
  s_send_retry_timer = app_timer_register(SEND_RETRY_MS, send_retry_cb, NULL);
}

static void send_retry_cancel(void) {
  if (s_send_retry_timer) {
    app_timer_cancel(s_send_retry_timer);
    s_send_retry_timer = NULL;
  }
}

//! Ask the phone for the entity list. Returns false only when the request
//! could not be sent at all; a busy outbox is queued for one retry and counts
//! as sent, since there is nothing to show the user yet.
static bool edit_request_scripts(void) {
  DictionaryIterator *iter;
  AppMessageResult res = app_message_outbox_begin(&iter);
  if (res == APP_MSG_OK) {
    dict_write_int32(iter, MESSAGE_KEY_FetchScripts, 1);
    dict_write_cstring(iter, MESSAGE_KEY_LabelFilter, s_label_filter);
    dict_write_end(iter);
    res = app_message_outbox_send();
  }
  if (res == APP_MSG_BUSY) {
    if (!s_send_retry_active) {
      send_retry_schedule(SEND_RETRY_SCRIPTS);
    }
    return true;
  }
  if (res != APP_MSG_OK) {
    return false;
  }
  fetch_timer_arm();
  return true;
}

static void send_retry_cb(void *context) {
  s_send_retry_timer = NULL;
  s_send_retry_active = true;
  if (s_send_retry_kind == SEND_RETRY_LABELS) {
    sub_request_labels();
  } else if (!edit_request_scripts()) {
    if (s_edit_update_mode) {
      dialog_show_final(false, "Send failed");
    } else if (s_edit_visible) {
      edit_show_status_error("Send failed");
    }
  }
  s_send_retry_active = false;
}

static void edit_render(void) {
  if (!s_edit_window) {
    return;
  }
  menu_layer_reload_data(s_edit_menu);
  edit_hints_refresh();
}

//! The picker fetch completed: refresh the stored shortcut metadata (same as
//! "Update metadata") and append shortcuts that no longer exist in HA, marked
//! missing, so the user can still see them and turn them off like any other.
//! With a label filter active the missing re-append is skipped: the picker is
//! meant to show the tagged subset, and every untagged shortcut would come
//! right back as a red row. Clear the filter to manage those.
static void edit_fetch_done(void) {
  if (!s_edit_window) {
    return;
  }
  fetch_timer_cancel();
  edit_hide_status();
  refresh_shortcut_metadata();

  if (s_label_filter[0]) {
    menu_layer_reload_data(s_edit_menu);
    edit_hints_refresh();
    return;
  }

  for (uint16_t i = 0; i < s_shortcut_count; i++) {
    if (!s_shortcuts[i].missing) {
      continue;
    }
    bool present = false;
    for (uint16_t j = 0; j < s_script_count; j++) {
      // Type matters: a scene with the same key does not resurrect a
      // missing script shortcut (and vice versa).
      if (s_scripts[j].type == s_shortcuts[i].type &&
          strcmp(s_scripts[j].key, s_shortcuts[i].key) == 0) {
        present = true;
        break;
      }
    }
    if (present || s_script_count >= MAX_SHORTCUTS) {
      continue;
    }
    ScriptEntry e;
    memset(&e, 0, sizeof(e));
    snprintf(e.key, sizeof(e.key), "%s", s_shortcuts[i].key);
    e.type = s_shortcuts[i].type;
    snprintf(e.name, sizeof(e.name), "%s",
             s_shortcuts[i].name[0] ? s_shortcuts[i].name : s_shortcuts[i].key);
    snprintf(e.area, sizeof(e.area), "%s", s_shortcuts[i].area);
    snprintf(e.labels, sizeof(e.labels), "%s", s_shortcuts[i].labels);
    snprintf(e.icon_name, sizeof(e.icon_name), "%s", s_shortcuts[i].icon_name);
    e.icon_idx = s_shortcuts[i].icon_idx;
    e.cycle = s_shortcuts[i].confirm ? 2 : 1; // still picked: show its stored mode
    e.missing = 1;
    s_scripts[s_script_count++] = e;
  }
  menu_layer_reload_data(s_edit_menu);
  edit_hints_refresh();
}

// ---- pick / unpick ----

// Remember where shortcuts were removed, so a re-pick (cycling through OFF)
// restores the previous launcher position instead of appending at the end —
// the user's set order must never change outside the Change Order screen.
// Keyed by full entity id so a scene and a script sharing a key name each
// restore their own slot.
static char s_removed_entities[8][72];
static int32_t s_removed_pos[8];
static uint8_t s_removed_next;

static int32_t removed_position(const char *entity_id) {
  for (uint8_t i = 0; i < 8; i++) {
    if (s_removed_entities[i][0] && strcmp(s_removed_entities[i], entity_id) == 0) {
      return s_removed_pos[i];
    }
  }
  return -1;
}

static void remember_removed(const char *entity_id, int32_t pos) {
  uint8_t slot = s_removed_next++ % 8;
  snprintf(s_removed_entities[slot], sizeof(s_removed_entities[slot]), "%s", entity_id);
  s_removed_pos[slot] = pos;
}

//! Remove a shortcut from the launcher (SELECT on a missing row): remember
//! its position for re-pick restoration, shift the rest down, persist.
static void delete_shortcut_idx(int32_t idx) {
  if (idx < 0 || idx >= s_shortcut_count) {
    return;
  }
  char entity_id[72];
  shortcut_entity_id(&s_shortcuts[idx], entity_id, sizeof(entity_id));
  remember_removed(entity_id, idx);
  memmove(&s_shortcuts[idx], &s_shortcuts[idx + 1],
          (size_t)(s_shortcut_count - (uint16_t)idx - 1) * sizeof(Shortcut));
  s_shortcut_count--;
  persist_save();
  menu_layer_reload_data(s_main_menu);
}

static void pick_script(uint16_t row, uint8_t confirm) {
  ScriptEntry *e = &s_scripts[row];
  if (!e->key[0] || shortcut_index_for_type(e->type, e->key) >= 0) {
    return;
  }
  if (s_shortcut_count >= MAX_SHORTCUTS) {
    edit_show_status("Max 32 shortcuts", GColorRed);
    return;
  }
  char entity_id[72];
  snprintf(entity_id, sizeof(entity_id), "%s.%s", TYPE_DOMAIN(e->type), e->key);
  Shortcut *sc;
  int32_t restore = removed_position(entity_id);
  if (restore >= 0) {
    if (restore > (int32_t)s_shortcut_count) {
      restore = s_shortcut_count;
    }
    memmove(&s_shortcuts[restore + 1], &s_shortcuts[restore],
            (size_t)(s_shortcut_count - (uint16_t)restore) * sizeof(Shortcut));
    sc = &s_shortcuts[restore];
    s_shortcut_count++;
  } else {
    sc = &s_shortcuts[s_shortcut_count++];
  }
  snprintf(sc->key, sizeof(sc->key), "%s", e->key);
  sc->type = e->type;
  snprintf(sc->name, sizeof(sc->name), "%s", e->name[0] ? e->name : e->key);
  snprintf(sc->area, sizeof(sc->area), "%s", e->area);
  snprintf(sc->labels, sizeof(sc->labels), "%s", e->labels);
  snprintf(sc->icon_name, sizeof(sc->icon_name), "%s", e->icon_name);
  sc->icon_idx = e->icon_idx;
  sc->missing = e->missing;
  sc->confirm = confirm;
  persist_save();
  edit_render();
}

static void unpick_script(uint16_t row) {
  ScriptEntry *e = &s_scripts[row];
  int32_t idx = shortcut_index_for_type(e->type, e->key);
  if (idx < 0) {
    return;
  }
  char entity_id[72];
  snprintf(entity_id, sizeof(entity_id), "%s.%s", TYPE_DOMAIN(e->type), e->key);
  remember_removed(entity_id, idx);
  memmove(&s_shortcuts[idx], &s_shortcuts[idx + 1],
          (size_t)(s_shortcut_count - (uint16_t)idx - 1) * sizeof(Shortcut));
  s_shortcut_count--;
  persist_save();
  edit_render();
}

// ---- menu callbacks ----

static uint16_t edit_get_num_sections(MenuLayer *menu_layer, void *callback_context) {
  return 1;
}

static uint16_t edit_get_num_rows(MenuLayer *menu_layer, uint16_t section_index,
                                  void *callback_context) {
  return s_script_count;
}

// Full-screen notification-style card per script (one card per screen).
static int16_t edit_get_cell_height(MenuLayer *menu_layer, MenuIndex *cell_index,
                                    void *callback_context) {
  return layer_get_bounds(menu_layer_get_layer(menu_layer)).size.h;
}

// ---------------------------------------------------------------------------
// State bar: full-width color band at the select-button level. The state
// transition is cross-faded with the firmware's native Animation API
// (property_animation has no color property, so the 2-bit channels of the
// GColor8 palette are interpolated per frame — cheap, no float math).
// ---------------------------------------------------------------------------

static GColor cycle_color(uint8_t cycle) {
  return (cycle == 1) ? GColorGreen : (cycle == 2) ? GColorOrange : GColorDarkGray;
}

static GColor s_bar_color;   // currently drawn bar color
static uint16_t s_bar_row = 0xFFFF; // row it belongs to (cells are full-screen)
static Animation *s_bar_anim;
static GColor s_bar_from;
static GColor s_bar_to;

static GColor bar_color_lerp(GColor from, GColor to, uint32_t num, uint32_t den) {
  uint8_t fr = (from.argb >> 4) & 0x3, fg = (from.argb >> 2) & 0x3, fb = from.argb & 0x3;
  uint8_t tr = (to.argb >> 4) & 0x3, tg = (to.argb >> 2) & 0x3, tb = to.argb & 0x3;
  uint8_t r = (uint8_t)((fr * (den - num) + tr * num + den / 2) / den);
  uint8_t g = (uint8_t)((fg * (den - num) + tg * num + den / 2) / den);
  uint8_t b = (uint8_t)((fb * (den - num) + tb * num + den / 2) / den);
  return (GColor){ .argb = (uint8_t)(0xC0 | (r << 4) | (g << 2) | b) };
}

static void bar_anim_update(Animation *anim, const AnimationProgress progress) {
  s_bar_color = bar_color_lerp(s_bar_from, s_bar_to, progress, ANIMATION_NORMALIZED_MAX);
  layer_mark_dirty(menu_layer_get_layer(s_edit_menu));
}

static void bar_anim_stopped(Animation *anim, bool finished, void *context) {
  if (anim != s_bar_anim) {
    return; // superseded by a newer animation
  }
  s_bar_anim = NULL; // completed animations are freed by the system
  s_bar_color = s_bar_to;
  layer_mark_dirty(menu_layer_get_layer(s_edit_menu));
}

static const AnimationImplementation BAR_ANIM_IMPL = {
  .update = bar_anim_update,
};

static void bar_animate_to(GColor to) {
  if (s_bar_anim) {
    Animation *old = s_bar_anim;
    s_bar_anim = NULL; // the unscheduled old animation must not win
    animation_unschedule(old);
  }
  s_bar_from = s_bar_color;
  s_bar_to = to;
  s_bar_anim = animation_create();
  animation_set_duration(s_bar_anim, 220);
  animation_set_curve(s_bar_anim, AnimationCurveEaseInOut);
  animation_set_implementation(s_bar_anim, &BAR_ANIM_IMPL);
  animation_set_handlers(s_bar_anim, (AnimationHandlers){
    .stopped = bar_anim_stopped,
  }, NULL);
  animation_schedule(s_bar_anim);
}

// Small bezel nub: a filled circle centered on the screen edge, so the
// screen clips it to a subtle bump where the hardware button sits.
static void draw_edge_nub(GContext *ctx, int16_t x, int16_t y, int16_t r) {
  graphics_context_set_fill_color(ctx, theme_fg());
  graphics_fill_circle(ctx, GPoint(x, y), r);
}

// Fixed button hints live on their own layer above the menu, so they stay at
// the hardware-button positions while cards scroll underneath. Only Select
// and Up/Down are shown; Up/Down hide at the first/last card.
static void edit_hints_update_proc(Layer *layer, GContext *ctx) {
  if (s_script_count == 0) {
    return;
  }
  if (s_edit_status && !layer_get_hidden(text_layer_get_layer(s_edit_status))) {
    return;
  }
  GRect bounds = layer_get_bounds(layer);
  const int16_t center = bounds.size.h / 2;
  const int16_t up_y = (bounds.size.h * 22 + 50) / 100;
  const int16_t down_y = (bounds.size.h * 78 + 50) / 100;
  int16_t nub_r = bounds.size.w / 30;
  if (nub_r < 5) {
    nub_r = 5;
  }
#if defined(PBL_ROUND)
  const int16_t side_x = (bounds.size.w * 91 + 50) / 100;
#else
  const int16_t side_x = bounds.size.w;
#endif
  uint16_t row = 0;
  if (s_edit_menu) {
    row = menu_layer_get_selected_index(s_edit_menu).row;
  }
  if (row > 0) {
    draw_edge_nub(ctx, side_x, up_y, nub_r);
  }
  if (row + 1 < s_script_count) {
    draw_edge_nub(ctx, side_x, down_y, nub_r);
  }
  draw_edge_nub(ctx, bounds.size.w, center, nub_r);
}

static void edit_hints_refresh(void) {
  if (s_edit_hints) {
    layer_mark_dirty(s_edit_hints);
  }
}

//! Full-screen picker card in the style of the native Pebble notification
//! page: accent banner with the entity icon/name, one muted meta line
//! (type symbol · area · tags), a full-width OFF/ON/CONFIRM state band at
//! the select-button level, and a muted entity-id footer.
static void edit_draw_row(GContext *ctx, const Layer *cell_layer, MenuIndex *cell_index,
                          void *callback_context) {
  ScriptEntry *e = &s_scripts[cell_index->row];
  GRect bounds = layer_get_bounds(cell_layer);
  const int16_t center = bounds.size.h / 2; // physical select-button level

  // Rectangular watches keep the original full-bleed card. Round watches
  // (chalk 180x180, gabbro 260x260) derive every position from bounds so the
  // whole card stays inside the visible circle and scales between both.
#if defined(PBL_ROUND)
  const int16_t margin = (bounds.size.w * 11 + 50) / 100;
  const int16_t row_right = bounds.size.w - margin;
  const int16_t banner_h = (bounds.size.h * 30 + 50) / 100;
  const int16_t header_cy = (bounds.size.h * 20 + 50) / 100;
  const int16_t icon_x = (bounds.size.w * 20 + 50) / 100;
  const int16_t icon_y = header_cy - 16;
  const int16_t name_x = icon_x + 36;
  const int16_t name_y = header_cy - 11;
  const int16_t header_right = (bounds.size.w * 84 + 50) / 100;
  int16_t name_w = header_right - name_x;
  const int16_t badge_cx = header_right - 8;
  const int16_t badge_cy = header_cy;
  const int16_t row_top1 = (bounds.size.h * 31 + 50) / 100;
  const int16_t row_h = (bounds.size.h * 9 + 50) / 100;
  const int16_t bar_h = (bounds.size.h * 16 + 50) / 100;
  const int16_t footer_x = (bounds.size.w * 17 + 50) / 100;
  const int16_t footer_y = (bounds.size.h * 77 + 50) / 100;
  const int16_t footer_w = (bounds.size.w * 66 + 50) / 100;
  const int16_t footer_h = (bounds.size.h * 8 + 50) / 100;
#else
  const int16_t margin = 10;
  const int16_t row_right = bounds.size.w - margin;
  const int16_t banner_h = 32;
  const int16_t icon_x = margin;
  const int16_t icon_y = 0;
  const int16_t name_x = margin + 36;
  const int16_t name_y = 6;
  int16_t name_w = bounds.size.w - margin - 42;
  const int16_t badge_cx = bounds.size.w - 16;
  const int16_t badge_cy = 16;
  const int16_t row_top1 = banner_h + 1;              // 33
  const int16_t row_h = 16;
  const int16_t bar_h = 38;
  const int16_t footer_x = margin;
  const int16_t footer_y = bounds.size.h - 22;
  const int16_t footer_w = bounds.size.w - 2 * margin;
  const int16_t footer_h = 18;
#endif
#if defined(PBL_ROUND)
  if (e->missing) {
    int16_t shortened = badge_cx - 9 - name_x;
    if (shortened < name_w) {
      name_w = shortened;
    }
  }
#endif

  // Full-screen card, colored with the app theme (dark/light).
  graphics_context_set_fill_color(ctx, theme_bg());
  graphics_fill_rect(ctx, bounds, 0, GCornerNone);

  // Accent banner: icon far left, entity name right after it.
  GRect banner = GRect(0, 0, bounds.size.w, banner_h);
  graphics_context_set_fill_color(ctx, s_accent);
  graphics_fill_rect(ctx, banner, 0, GCornerNone);
  GBitmap *icon = gbitmap_create_with_resource(icon_resource_white(e->icon_idx));
  // White-glyph RGBA variant at native 32x32, composited over the accent
  // banner (GCompOpSet alpha-composites the glyph's own color).
  graphics_context_set_compositing_mode(ctx, GCompOpSet);
  graphics_draw_bitmap_in_rect(ctx, icon, GRect(icon_x, icon_y, 32, 32));
  gbitmap_destroy(icon);
  graphics_context_set_text_color(ctx, GColorWhite);
  graphics_draw_text(ctx, e->name[0] ? e->name : e->key,
                     fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                     GRect(name_x, name_y, name_w, 22),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);

  // Missing-upstream badge: red circle with '!', like the main screen.
  if (e->missing) {
    graphics_context_set_fill_color(ctx, GColorRed);
    graphics_fill_circle(ctx, GPoint(badge_cx, badge_cy), 8);
    graphics_context_set_text_color(ctx, GColorWhite);
    graphics_draw_text(ctx, "!", fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
                       GRect(badge_cx - 8, badge_cy - 8, 16, 16),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
  }

  // Whole-width state bar at the select-button level; the color cross-fades
  // on toggle. New row: snap to its static state color, no animation.
  if (s_bar_row != cell_index->row) {
    s_bar_row = cell_index->row;
    s_bar_color = cycle_color(e->cycle);
  }
  GRect bar = GRect(0, center - bar_h / 2, bounds.size.w, bar_h);
  graphics_context_set_fill_color(ctx, s_bar_color);
  graphics_fill_rect(ctx, bar, 0, GCornerNone);
  const char *st = (e->cycle == 1) ? "ON" : (e->cycle == 2) ? "CONFIRM" : "OFF";
  graphics_context_set_text_color(ctx, GColorWhite);
  graphics_draw_text(ctx, st, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                     GRect(0, center - 14, bounds.size.w, 28),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);

  // Single muted meta line under the banner: type symbol + area + tags.
  // Static buffers keep the draw callback's frame small.
  static char meta[160];
  static char meta_line[176];
  meta[0] = '\0';
  if (e->area[0]) {
    snprintf(meta, sizeof(meta), "%s", e->area);
  }
  const char *p = e->labels;
  while (p && p[0]) {
    const char *comma = strchr(p, ',');
    size_t len = comma ? (size_t)(comma - p) : strlen(p);
    while (len > 0 && p[len - 1] == ' ') {
      len--;
    }
    size_t l = strlen(meta);
    snprintf(meta + l, sizeof(meta) - l, "%s%.*s", l ? " · " : "", (int)len, p);
    p = comma ? comma + 1 : NULL;
  }
  const GColor muted = theme_muted();
  graphics_context_set_text_color(ctx, muted);
  if (e->type) {
    // Scene: drawn play triangle, same legend as the main screen.
    if (s_scene_tri) {
      graphics_context_set_fill_color(ctx, muted);
      gpath_move_to(s_scene_tri, GPoint(margin + 1, row_top1 + row_h / 2));
      gpath_draw_filled(ctx, s_scene_tri);
    }
    if (meta[0]) {
      snprintf(meta_line, sizeof(meta_line), "· %s", meta);
      graphics_draw_text(ctx, meta_line, fonts_get_system_font(FONT_KEY_GOTHIC_14),
                         GRect(margin + 13, row_top1, row_right - margin - 13, row_h),
                         GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
    }
  } else {
    snprintf(meta_line, sizeof(meta_line), meta[0] ? "$ · %s" : "$", meta);
    graphics_draw_text(ctx, meta_line, fonts_get_system_font(FONT_KEY_GOTHIC_14),
                       GRect(margin, row_top1, row_right - margin, row_h),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
  }

  // Footer: the full entity id (script.<key> / scene.<key>, like the
  // notification timestamp line) — distinguishes same-named scene/script
  // rows at a glance.
  static char foot[72];
  snprintf(foot, sizeof(foot), "%s.%s", TYPE_DOMAIN(e->type), e->key);
  graphics_context_set_text_color(ctx, muted);
  graphics_draw_text(ctx, foot, fonts_get_system_font(FONT_KEY_GOTHIC_14),
                     GRect(footer_x, footer_y, footer_w, footer_h),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
}

static void edit_select_cb(MenuLayer *menu_layer, MenuIndex *cell_index, void *callback_context) {
  if (cell_index->row >= s_script_count) {
    return;
  }
  ScriptEntry *e = &s_scripts[cell_index->row];
  e->cycle = (uint8_t)((e->cycle + 1) % 3);
  int32_t idx = shortcut_index_for_type(e->type, e->key);
  switch (e->cycle) {
    case 0:  // OFF: remove from the launcher
      if (idx >= 0) {
        unpick_script(cell_index->row);
      }
      break;
    case 1:  // ON: picked, runs directly
      if (idx >= 0) {
        s_shortcuts[idx].confirm = 0;
        persist_save();
      } else {
        pick_script(cell_index->row, 0);
      }
      break;
    default: // CONFIRM: picked, asks before running
      if (idx >= 0) {
        s_shortcuts[idx].confirm = 1;
        persist_save();
      } else {
        pick_script(cell_index->row, 1);
      }
      break;
  }
  bar_animate_to(cycle_color(e->cycle));
  menu_layer_reload_data(s_edit_menu);
  edit_hints_refresh();
}

static void edit_step(int16_t delta) {
  if (!s_edit_menu || s_script_count == 0) {
    return;
  }
  MenuIndex idx = menu_layer_get_selected_index(s_edit_menu);
  int32_t row = (int32_t)idx.row + delta;
  if (row < 0 || row >= (int32_t)s_script_count) {
    return;
  }
  idx.row = (uint16_t)row;
  menu_layer_set_selected_index(s_edit_menu, idx, MenuRowAlignCenter, false);
  edit_hints_refresh();
}

static void edit_trigger_select(void) {
  if (!s_edit_menu || s_script_count == 0) {
    return;
  }
  MenuIndex idx = menu_layer_get_selected_index(s_edit_menu);
  edit_select_cb(s_edit_menu, &idx, NULL);
}

static void edit_selection_changed(MenuLayer *menu_layer, MenuIndex new_index,
                                   MenuIndex old_index, void *callback_context) {
  (void)menu_layer;
  (void)new_index;
  (void)old_index;
  (void)callback_context;
  edit_hints_refresh();
}

static void edit_click_up(ClickRecognizerRef recognizer, void *context) {
  (void)recognizer;
  (void)context;
  edit_step(-1);
}

static void edit_click_down(ClickRecognizerRef recognizer, void *context) {
  (void)recognizer;
  (void)context;
  edit_step(1);
}

static void edit_click_select(ClickRecognizerRef recognizer, void *context) {
  (void)recognizer;
  (void)context;
  edit_trigger_select();
}

static void edit_click_config_provider(void *context) {
  (void)context;
  window_single_click_subscribe(BUTTON_ID_UP, edit_click_up);
  window_single_click_subscribe(BUTTON_ID_DOWN, edit_click_down);
  window_single_click_subscribe(BUTTON_ID_SELECT, edit_click_select);
}

#if defined(PBL_PLATFORM_EMERY) || defined(PBL_PLATFORM_GABBRO)
#define EDIT_SWIPE_DIST 30
#define EDIT_TAP_SLOP 12

static bool s_edit_touch_active;
static bool s_edit_gest_active;
static GPoint s_edit_touch_start;
static GPoint s_edit_touch_last;

// Picker touch is page-based, not a free scroll: no content movement while
// dragging, then one instant card step on liftoff. A short tap still cycles
// the state like SELECT.
static void edit_touch_handler(const TouchEvent *event, void *context) {
  (void)context;
  if (!s_edit_menu || !s_touch_enabled || !s_edit_visible) {
    return;
  }
  if (event->type == TouchEvent_Touchdown) {
    s_edit_touch_start = GPoint(event->x, event->y);
    s_edit_touch_last = s_edit_touch_start;
    s_edit_gest_active = true;
    return;
  }
  if (!s_edit_gest_active) {
    return;
  }
  if (event->type == TouchEvent_PositionUpdate) {
    s_edit_touch_last = GPoint(event->x, event->y);
    return;
  }
  s_edit_gest_active = false;
  int16_t dx = (int16_t)(s_edit_touch_last.x - s_edit_touch_start.x);
  int16_t dy = (int16_t)(s_edit_touch_last.y - s_edit_touch_start.y);
  int16_t adx = dx < 0 ? -dx : dx;
  int16_t ady = dy < 0 ? -dy : dy;
  if (ady >= EDIT_SWIPE_DIST && ady > adx) {
    edit_step(dy < 0 ? 1 : -1);
  } else if (adx < EDIT_TAP_SLOP && ady < EDIT_TAP_SLOP) {
    edit_trigger_select();
  }
}

static void edit_touch_arm(void) {
  if (!s_edit_touch_active && s_touch_enabled && touch_service_is_enabled()) {
    touch_service_subscribe(edit_touch_handler, NULL);
    s_edit_touch_active = true;
    s_edit_gest_active = false;
  }
}

static void edit_touch_disarm(void) {
  if (s_edit_touch_active) {
    touch_service_unsubscribe();
    s_edit_touch_active = false;
    s_edit_gest_active = false;
  }
}
#endif

// ---- window handlers ----

static void edit_window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);

  // Full-bleed picker page colored with the app theme (dark/light).
  window_set_background_color(window, theme_bg());

  // No action bar: the picker is a full-bleed native-notification page.
  s_edit_menu = menu_layer_create(bounds);
  menu_layer_set_callbacks(s_edit_menu, NULL, (MenuLayerCallbacks){
    .get_num_sections = edit_get_num_sections,
    .get_num_rows = edit_get_num_rows,
    .get_cell_height = edit_get_cell_height,
    .draw_row = edit_draw_row,
    .select_click = edit_select_cb,
    .selection_changed = edit_selection_changed,
  });
  window_set_click_config_provider(window, edit_click_config_provider);
  menu_layer_pad_bottom_enable(s_edit_menu, true);
  // Theme + accent highlight.
  menu_layer_set_normal_colors(s_edit_menu, theme_bg(), theme_fg());
  menu_layer_set_highlight_colors(s_edit_menu, s_accent, GColorBlack);
  layer_add_child(root, menu_layer_get_layer(s_edit_menu));

#if defined(PBL_ROUND)
  {
    const int16_t side = round_side_margin(bounds.size.w);
    s_edit_status = text_layer_create(GRect(side, (bounds.size.h - 80) / 2,
                                            bounds.size.w - 2 * side, 80));
  }
#else
  s_edit_status = text_layer_create(GRect(8, (bounds.size.h - 60) / 2, bounds.size.w - 20, 60));
#endif
  text_layer_set_font(s_edit_status, fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD));
  text_layer_set_text_alignment(s_edit_status, GTextAlignmentCenter);
  text_layer_set_overflow_mode(s_edit_status, GTextOverflowModeWordWrap);
  text_layer_set_background_color(s_edit_status, GColorClear);
  text_layer_set_text_color(s_edit_status, theme_fg());
  layer_add_child(root, text_layer_get_layer(s_edit_status));

  s_edit_hints = layer_create(bounds);
  layer_set_update_proc(s_edit_hints, edit_hints_update_proc);
  layer_add_child(root, s_edit_hints);

#if defined(PBL_PLATFORM_EMERY) || defined(PBL_PLATFORM_GABBRO)
  // Picker owns its touch gestures (one card per swipe); keep the firmware
  // gesture bridge off so it cannot free-scroll between full-screen cards.
  app_touch_navigation_enable(false);
  edit_touch_arm();
#endif
}

static void edit_window_unload(Window *window) {
  fetch_timer_cancel();
  send_retry_cancel();
  if (s_bar_anim) {
    Animation *a = s_bar_anim;
    s_bar_anim = NULL; // stopped handler sees the mismatch and bails
    animation_unschedule(a);
  }
  s_bar_row = 0xFFFF;
#if defined(PBL_PLATFORM_EMERY) || defined(PBL_PLATFORM_GABBRO)
  edit_touch_disarm();
  app_touch_navigation_enable(s_touch_enabled);
#endif
  if (s_edit_hints) {
    layer_destroy(s_edit_hints);
    s_edit_hints = NULL;
  }
  menu_layer_destroy(s_edit_menu);
  text_layer_destroy(s_edit_status);
  s_edit_menu = NULL;
  s_edit_status = NULL;
  window_destroy(s_edit_window);
  s_edit_window = NULL;
}

static void edit_window_appear(Window *window) {
  s_edit_visible = true;
  edit_begin_collect(0);
  edit_show_status(s_edit_update_mode ? "Updating..." : "Fetching...",
                   theme_fg());

  if (!edit_request_scripts()) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "Failed to send FetchScripts");
    edit_show_status_error("Send failed");
  }
}

static void edit_window_disappear(Window *window) {
  s_edit_visible = false;
}

static void push_edit_window(void) {
  s_edit_update_mode = false;
  if (!s_edit_window) {
    s_edit_window = window_create();
    window_set_window_handlers(s_edit_window, (WindowHandlers){
      .load = edit_window_load,
      .appear = edit_window_appear,
      .disappear = edit_window_disappear,
      .unload = edit_window_unload,
    });
  }
  window_stack_push(s_edit_window, true);
}

static void push_update_window(void) {
  // Fullscreen loading indicator (working dialog) while the fetch streams;
  // metadata_apply() then shows the result and the dialog dismisses back to
  // the main menu, which redraws with the updated data.
  s_edit_update_mode = true;
  s_edit_visible = false;
  edit_begin_collect(0);
  dialog_show_working("Updating...");
  if (!edit_request_scripts()) {
    dialog_show_final(false, "Send failed");
  }
}

static void push_submenu_window(void);
static void push_reorder_window(void);

//! Ask the phone for the label list and nothing else: same browse template,
//! but the reply carries only LabelList. Cheap enough to send whenever a
//! shortcut-side screen opens, so the Filter row is never cold and the user
//! never has to run a metadata refresh to make it usable. Fire and forget —
//! nothing waits on it and no screen state depends on the reply.
static void sub_request_labels(void) {
  if (!s_base_url[0] || !s_token[0]) {
    return; // unconfigured: nothing to ask for
  }
  DictionaryIterator *iter;
  AppMessageResult res = app_message_outbox_begin(&iter);
  if (res == APP_MSG_OK) {
    dict_write_int32(iter, MESSAGE_KEY_FetchLabels, 1);
    dict_write_end(iter);
    res = app_message_outbox_send();
  }
  if (res == APP_MSG_BUSY && !s_send_retry_active) {
    send_retry_schedule(SEND_RETRY_LABELS);
  }
}

// ---------------------------------------------------------------------------
// Sub-menu: two pages behind the entry row, so everything that shapes the
// shortcut list sits together and the display/haptics settings sit together -
//   Shortcuts: pick / order / update metadata / label filter
//   Settings:  automatic close / info line / vibrations
// Opening the Shortcuts page also asks the phone for the label list, so the
// Filter row is filled without the user having to browse (or know to) first.
// Reorder mode follows below.
// ---------------------------------------------------------------------------

#define SUB_PAGE_ROOT 0
#define SUB_PAGE_SHORTCUTS 1
#define SUB_PAGE_SETTINGS 2
#define SUB_PAGE_COUNT 3

typedef struct {
  Window *window;
  MenuLayer *menu;
  uint8_t page;        // == the array index, doubles as the callback context
  bool fetch_labels;   // page needs the label list as soon as it opens
} SubPage;

static SubPage s_pages[SUB_PAGE_COUNT];
static Window *s_reorder_window;
static MenuLayer *s_reorder_menu;
static int32_t s_reorder_held = -1;

static const char *autoclose_label(int32_t seconds);
static void autoclose_cycle(void);
static const char *subtitle_label(uint8_t fields);
static void subtitle_cycle(void);
static void vibration_cycle(void);
static void label_filter_cycle(void);
static void push_shortcuts_page(void);
static void push_settings_page(void);

static uint8_t sub_page_id(void *callback_context) {
  return *(const uint8_t *)callback_context;
}

//! Repaint a page's rows if that page has ever been created. Safe when the
//! page is not on screen: an arriving label list must not assume any page is
//! showing, it just keeps whatever exists in sync.
static void sub_page_reload(uint8_t page_id) {
  if (s_pages[page_id].menu) {
    menu_layer_reload_data(s_pages[page_id].menu);
  }
}

static uint16_t sub_get_num_rows(MenuLayer *menu_layer, uint16_t section_index,
                                 void *callback_context) {
  uint8_t page = sub_page_id(callback_context);
  if (page == SUB_PAGE_ROOT) {
    return 2;
  }
  return page == SUB_PAGE_SHORTCUTS ? 4 : 3;
}

#if defined(PBL_ROUND)
static int16_t sub_get_cell_height(MenuLayer *menu_layer, MenuIndex *cell_index,
                                   void *callback_context) {
  (void)menu_layer;
  (void)cell_index;
  (void)callback_context;
  return 40;
}
#endif

static void sub_draw_row(GContext *ctx, const Layer *cell_layer, MenuIndex *cell_index,
                         void *callback_context) {
  uint8_t page = sub_page_id(callback_context);
  uint16_t row = cell_index->row;
  // Static: the draw callback runs against a 2KB stack on chalk/basalt/diorite.
  static char sub[48];
  const char *title;
  const char *subtitle = NULL;

  if (page == SUB_PAGE_ROOT) {
    if (row == 0) {
      title = "Shortcuts";
      subtitle = "Pick, order, update, filter";
    } else {
      title = "Settings";
      subtitle = "Auto close, info line, vibrations";
    }
  } else if (page == SUB_PAGE_SHORTCUTS) {
    if (row == 0) {
      title = "Pick shortcuts";
      subtitle = "Choose scripts and scenes from Home Assistant";
    } else if (row == 1) {
      title = "Change Order";
      subtitle = "Select, move with up/down, select to drop";
    } else if (row == 2) {
      title = "Update metadata";
      subtitle = "Refresh names, icons and labels from Home Assistant";
    } else {
      snprintf(sub, sizeof(sub), "%s - SELECT cycles",
               s_label_filter[0] ? s_label_filter : "All");
      title = "Label filter";
      subtitle = sub;
    }
  } else if (row == 0) {
    snprintf(sub, sizeof(sub), "%s - SELECT cycles", autoclose_label(s_autoclose_seconds));
    title = "Automatic close";
    subtitle = sub;
  } else if (row == 1) {
    // The preset names ('none - only name', ...) are longer than the
    // autoclose labels, so no ' - SELECT cycles' hint here.
    title = "Info line";
    subtitle = subtitle_label(s_subtitle_fields);
  } else {
    snprintf(sub, sizeof(sub), "%s - SELECT cycles", s_vibrate_enabled ? "ON" : "OFF");
    title = "Vibrations";
    subtitle = sub;
  }

#if defined(PBL_ROUND)
  GRect b = layer_get_bounds(cell_layer);
  bool selected = menu_cell_layer_is_highlighted(cell_layer);
  const int16_t side = round_row_margin(cell_layer, b.size.w);
  graphics_context_set_fill_color(ctx, selected ? s_accent : theme_bg());
  graphics_fill_rect(ctx, b, 0, GCornerNone);
  graphics_context_set_text_color(ctx, selected ? GColorBlack : theme_fg());
  graphics_draw_text(ctx, title, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                     GRect(side, 2, b.size.w - 2 * side, 22),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
  if (subtitle) {
    graphics_context_set_text_color(ctx, selected ? GColorBlack : theme_muted());
    graphics_draw_text(ctx, subtitle, fonts_get_system_font(FONT_KEY_GOTHIC_14),
                       GRect(side, 22, b.size.w - 2 * side, 18),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
  }
#else
  menu_cell_basic_draw(ctx, cell_layer, title, subtitle, NULL);
#endif
}

static void sub_select_cb(MenuLayer *menu_layer, MenuIndex *cell_index, void *callback_context) {
  uint8_t page = sub_page_id(callback_context);
  uint16_t row = cell_index->row;

  if (page == SUB_PAGE_ROOT) {
    if (row == 0) {
      push_shortcuts_page();
    } else {
      push_settings_page();
    }
  } else if (page == SUB_PAGE_SHORTCUTS) {
    if (row == 0) {
      push_edit_window();
    } else if (row == 1) {
      push_reorder_window();
    } else if (row == 2) {
      push_update_window();
    } else {
      label_filter_cycle();
    }
  } else {
    if (row == 0) {
      autoclose_cycle();
    } else if (row == 1) {
      subtitle_cycle();
    } else {
      vibration_cycle();
    }
  }
}

//! Window handlers are shared by all pages; the page is found by identity, so
//! the struct stays the single source of truth for its own menu.
static SubPage *sub_page_for_window(Window *window) {
  for (uint8_t i = 0; i < SUB_PAGE_COUNT; i++) {
    if (s_pages[i].window == window) {
      return &s_pages[i];
    }
  }
  return NULL;
}

static void sub_window_load(Window *window) {
  SubPage *page = sub_page_for_window(window);
  if (!page) {
    return;
  }
  Layer *root = window_get_root_layer(window);
  window_set_background_color(window, theme_bg());
  page->menu = menu_layer_create(layer_get_bounds(root));
  menu_layer_set_callbacks(page->menu, &page->page, (MenuLayerCallbacks){
    .get_num_rows = sub_get_num_rows,
#if defined(PBL_ROUND)
    .get_cell_height = sub_get_cell_height,
#endif
    .draw_row = sub_draw_row,
    .select_click = sub_select_cb,
  });
  menu_layer_set_click_config_onto_window(page->menu, window);
  menu_layer_pad_bottom_enable(page->menu, true);
  menu_layer_set_normal_colors(page->menu, theme_bg(), theme_fg());
  menu_layer_set_highlight_colors(page->menu, s_accent, GColorBlack);
  layer_add_child(root, menu_layer_get_layer(page->menu));
  if (page->fetch_labels) {
    sub_request_labels();
  }
}

static void sub_window_unload(Window *window) {
  SubPage *page = sub_page_for_window(window);
  if (!page) {
    return;
  }
  menu_layer_destroy(page->menu);
  page->menu = NULL;
  window_destroy(page->window);
  page->window = NULL;
}

static void sub_page_push(uint8_t page_id, bool fetch_labels) {
  SubPage *page = &s_pages[page_id];
  page->page = page_id;
  page->fetch_labels = fetch_labels;
  page->window = window_create();
  window_set_window_handlers(page->window, (WindowHandlers){
    .load = sub_window_load,
    .unload = sub_window_unload,
  });
  window_stack_push(page->window, true);
}

static void push_shortcuts_page(void) {
  sub_page_push(SUB_PAGE_SHORTCUTS, true);
}

static void push_settings_page(void) {
  sub_page_push(SUB_PAGE_SETTINGS, false);
}

static void push_submenu_window(void) {
  sub_page_push(SUB_PAGE_ROOT, false);
}

// ---------------------------------------------------------------------------
// Automatic close: cycles through the options on SELECT, directly in the
// sub-menu (no extra settings screen).
// ---------------------------------------------------------------------------

static const int32_t AUTOCLOSE_OPTIONS[] = { 0, 3, 5, 10, 15, 30 };
#define AUTOCLOSE_OPTION_COUNT ((int32_t)(sizeof(AUTOCLOSE_OPTIONS) / sizeof(AUTOCLOSE_OPTIONS[0])))

static const char *autoclose_label(int32_t seconds) {
  switch (seconds) {
    case 3: return "3s";
    case 5: return "5s";
    case 10: return "10s";
    case 15: return "15s";
    case 30: return "30s";
    default: return "Never";
  }
}

static void autoclose_cycle(void) {
  int32_t idx = 0;
  for (int32_t i = 0; i < AUTOCLOSE_OPTION_COUNT; i++) {
    if (AUTOCLOSE_OPTIONS[i] == s_autoclose_seconds) {
      idx = (i + 1) % AUTOCLOSE_OPTION_COUNT;
      break;
    }
  }
  s_autoclose_seconds = AUTOCLOSE_OPTIONS[idx];
  persist_write_int(PERSIST_KEY_AUTOCLOSE, s_autoclose_seconds);
  vibe_pulse();
  sub_page_reload(SUB_PAGE_SETTINGS);
}

// ---------------------------------------------------------------------------
// Info line: which fields the main shortcut subtitle shows, cycled on SELECT
// in the sub-menu (no extra settings screen), like Automatic close.
// ---------------------------------------------------------------------------

//! Compact preset label: T = type symbol, A = area, Tg = tags, C = category.
static const char *subtitle_label(uint8_t fields) {
  switch (fields) {
    case SUBTITLE_FULL: return "T·A·Tg·C";
    case SUBTITLE_SYMBOL | SUBTITLE_AREA | SUBTITLE_TAGS: return "T·A·Tg";
    case SUBTITLE_SYMBOL | SUBTITLE_AREA: return "T·A";
    case SUBTITLE_AREA | SUBTITLE_TAGS | SUBTITLE_CATEGORY: return "A·Tg·C";
    case SUBTITLE_SYMBOL | SUBTITLE_TAGS | SUBTITLE_CATEGORY: return "T·Tg·C";
    case SUBTITLE_NAME: return "none - only name";
    case SUBTITLE_BIGNAME: return "none - big name";
    default: return "none";
  }
}

static void subtitle_cycle(void) {
  uint8_t idx = 0;
  for (uint8_t i = 0; i < SUBTITLE_PRESET_COUNT; i++) {
    if (SUBTITLE_PRESETS[i] == s_subtitle_fields) {
      idx = (uint8_t)((i + 1) % SUBTITLE_PRESET_COUNT);
      break;
    }
  }
  s_subtitle_fields = SUBTITLE_PRESETS[idx];
  persist_write_int(PERSIST_KEY_SUBTITLE, (int32_t)s_subtitle_fields);
  vibe_pulse();
  sub_page_reload(SUB_PAGE_SETTINGS);
}

// ---------------------------------------------------------------------------
// Vibrations: watch-menu ON/OFF master switch for every haptic in the app
// (launch/error feedback, dialog pulses, menu feedback). Same level as
// Automatic close / Info line; persisted on the watch.
// ---------------------------------------------------------------------------

static void vibration_cycle(void) {
  s_vibrate_enabled = !s_vibrate_enabled;
  persist_write_int(PERSIST_KEY_VIBRATE, s_vibrate_enabled ? 1 : 0);
  if (s_vibrate_enabled) {
    vibe_pulse(); // feedback only while haptics are on
  }
  sub_page_reload(SUB_PAGE_SETTINGS);
}

// ---------------------------------------------------------------------------
// Label filter: show only scripts/scenes carrying one Home Assistant label.
// SELECT cycles All -> every label the last browse reported (the list is a
// snapshot, refreshed by the picker or "Update metadata"; a stored label that
// has since disappeared from HA stays in the cycle so it can still be cleared,
// and after a restart the row cycles All <-> the stored label until the next
// fetch). Persisted on the watch; the JS filters the browse response, so the
// picker only ever sees the tagged subset.
// ---------------------------------------------------------------------------

static void label_filter_cycle(void) {
  uint8_t idx = 0; // 0 = All
  for (uint8_t i = 0; i < s_label_name_count; i++) {
    if (strcmp(s_label_names[i], s_label_filter) == 0) {
      idx = (uint8_t)(i + 1);
      break;
    }
  }
  uint8_t next;
  // Stored label that HA no longer offers (renamed or deleted): sit on it for
  // one more press, then cycle on to All, so it stays visible and clearable
  // instead of silently jumping to whichever label happens to be first.
  if (s_label_filter[0] && idx == 0) {
    idx = s_label_name_count;
  }
  next = (uint8_t)((idx + 1) % (s_label_name_count + 1));
  if (next == 0) {
    s_label_filter[0] = '\0';
    persist_delete(PERSIST_KEY_LABELFILTER);
  } else {
    snprintf(s_label_filter, sizeof(s_label_filter), "%s", s_label_names[next - 1]);
    persist_write_string(PERSIST_KEY_LABELFILTER, s_label_filter);
  }
  vibe_pulse();
  sub_page_reload(SUB_PAGE_SHORTCUTS);
}

// ---- reorder mode ----

// Reordering works on a scratch copy: up/down shifts mutate the scratch
// only; SELECT on the held row ("DROP") commits it to the real list and
// persists. BACK discards the pending moves, so leaving without an explicit
// drop never changes the stored order.
static Shortcut s_reorder_scratch[MAX_SHORTCUTS];

static uint16_t reorder_get_num_rows(MenuLayer *menu_layer, uint16_t section_index,
                                     void *callback_context) {
  return s_shortcut_count;
}

#if defined(PBL_ROUND)
static int16_t reorder_get_cell_height(MenuLayer *menu_layer, MenuIndex *cell_index,
                                       void *callback_context) {
  (void)menu_layer;
  (void)cell_index;
  (void)callback_context;
  return 40;
}
#endif

static void reorder_draw_row(GContext *ctx, const Layer *cell_layer, MenuIndex *cell_index,
                             void *callback_context) {
  if (cell_index->row >= s_shortcut_count) {
    return;
  }
  Shortcut *sc = &s_reorder_scratch[cell_index->row];
  GRect b = layer_get_bounds(cell_layer);
  bool selected = menu_layer_is_index_selected(s_reorder_menu, (MenuIndex *)cell_index);
  bool held = (s_reorder_held == (int32_t)cell_index->row);

#if defined(PBL_ROUND)
  const int16_t side = round_row_margin(cell_layer, b.size.w);
  const int16_t icon_x = side;
  const int16_t text_x = side + 36;
  const int16_t text_w = b.size.w - side - text_x;
  const int16_t title_y = 2;
  const int16_t sub_y = 22;
#else
  const int16_t icon_x = 6;
  const int16_t text_x = 44;
  const int16_t text_w = b.size.w - 50;
  const int16_t title_y = 4;
  const int16_t sub_y = 27;
#endif

  // Row background: accent when selected, theme otherwise.
  graphics_context_set_fill_color(ctx, selected ? s_accent : theme_bg());
  graphics_fill_rect(ctx, b, 0, GCornerNone);

  // Icon at native 32x32; black glyphs on light/selected rows, white on
  // dark rows (RGBA glyphs composite their own color via GCompOpSet).
  uint32_t icon_res = (selected || !s_dark_mode) ? icon_resource(sc->icon_idx)
                                                 : icon_resource_white(sc->icon_idx);
  GBitmap *icon = gbitmap_create_with_resource(icon_res);
  graphics_context_set_compositing_mode(ctx, GCompOpSet);
  graphics_draw_bitmap_in_rect(ctx, icon, GRect(icon_x, (b.size.h - 32) / 2, 32, 32));
  gbitmap_destroy(icon);

  graphics_context_set_text_color(ctx, selected ? GColorBlack : theme_fg());
  graphics_draw_text(ctx, sc->name[0] ? sc->name : sc->key,
                     fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                     GRect(text_x, title_y, text_w, 22),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);

  // The subtitle tells what the next SELECT press does: grab this row
  // (MOVE), or commit it at the current position (DROP).
  const char *subtitle = held ? "DROP" : "MOVE";
  graphics_context_set_text_color(ctx, selected ? GColorBlack : theme_muted());
  graphics_draw_text(ctx, subtitle, fonts_get_system_font(FONT_KEY_GOTHIC_14),
                     GRect(text_x, sub_y, text_w, 18),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
}

static void reorder_toggle_hold(void) {
  MenuIndex idx = menu_layer_get_selected_index(s_reorder_menu);
  int32_t row = idx.row;
  if (row < 0 || row >= s_shortcut_count) {
    return;
  }
  if (s_reorder_held < 0) {
    // Grab.
    s_reorder_held = row;
    vibe_pulse();
  } else if (row == s_reorder_held) {
    // Drop: commit the scratch order to the real list and persist.
    memcpy(s_shortcuts, s_reorder_scratch, (size_t)s_shortcut_count * sizeof(Shortcut));
    persist_save();
    s_reorder_held = -1;
    vibe_pulse();
  }
  menu_layer_reload_data(s_reorder_menu);
}

static void reorder_select_click(ClickRecognizerRef rec, void *ctx) {
  reorder_toggle_hold();
}

static void reorder_move(int32_t delta) {
  if (s_reorder_held < 0) {
    return;
  }
  int32_t target = s_reorder_held + delta;
  if (target < 0 || target >= s_shortcut_count) {
    return;
  }
  Shortcut tmp = s_reorder_scratch[s_reorder_held];
  s_reorder_scratch[s_reorder_held] = s_reorder_scratch[target];
  s_reorder_scratch[target] = tmp;
  s_reorder_held = target;
  MenuIndex idx = { .section = 0, .row = (uint16_t)target };
  // Instant jump (no scroll animation): rapid up/down presses would cancel
  // the animation mid-flight and leave the held row half off-screen.
  menu_layer_set_selected_index(s_reorder_menu, idx, MenuRowAlignCenter, false);
  menu_layer_reload_data(s_reorder_menu);
}

static void reorder_up_click(ClickRecognizerRef rec, void *ctx) {
  if (s_reorder_held >= 0) {
    reorder_move(-1);
    return;
  }
  MenuIndex idx = menu_layer_get_selected_index(s_reorder_menu);
  if (idx.row > 0) {
    idx.row--;
    menu_layer_set_selected_index(s_reorder_menu, idx, MenuRowAlignCenter, true);
  }
}

static void reorder_down_click(ClickRecognizerRef rec, void *ctx) {
  if (s_reorder_held >= 0) {
    reorder_move(1);
    return;
  }
  MenuIndex idx = menu_layer_get_selected_index(s_reorder_menu);
  if (idx.row + 1 < s_shortcut_count) {
    idx.row++;
    menu_layer_set_selected_index(s_reorder_menu, idx, MenuRowAlignCenter, true);
  }
}

static void reorder_back_click(ClickRecognizerRef rec, void *ctx) {
  // Discard pending moves: nothing was committed unless SELECT dropped the
  // held shortcut. The scratch copy is simply dropped with the window.
  s_reorder_held = -1;
  window_stack_pop(true);
}

static void reorder_click_config_provider(void *ctx) {
  window_single_click_subscribe(BUTTON_ID_SELECT, reorder_select_click);
  window_single_click_subscribe(BUTTON_ID_UP, reorder_up_click);
  window_single_click_subscribe(BUTTON_ID_DOWN, reorder_down_click);
  window_single_click_subscribe(BUTTON_ID_BACK, reorder_back_click);
}

static void reorder_window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);
  // Snapshot the current order; moves only mutate the scratch until a drop.
  memcpy(s_reorder_scratch, s_shortcuts, (size_t)s_shortcut_count * sizeof(Shortcut));
  window_set_background_color(window, theme_bg());
  s_reorder_menu = menu_layer_create(bounds);
  menu_layer_set_callbacks(s_reorder_menu, NULL, (MenuLayerCallbacks){
    .get_num_rows = reorder_get_num_rows,
#if defined(PBL_ROUND)
    .get_cell_height = reorder_get_cell_height,
#endif
    .draw_row = reorder_draw_row,
  });
  menu_layer_pad_bottom_enable(s_reorder_menu, true);
  menu_layer_set_normal_colors(s_reorder_menu, theme_bg(), theme_fg());
  menu_layer_set_highlight_colors(s_reorder_menu, s_accent, GColorBlack);
  layer_add_child(root, menu_layer_get_layer(s_reorder_menu));
}

static void reorder_window_unload(Window *window) {
  menu_layer_destroy(s_reorder_menu);
  s_reorder_menu = NULL;
  s_reorder_held = -1;
  window_destroy(s_reorder_window);
  s_reorder_window = NULL;
}

static void push_reorder_window(void) {
  s_reorder_window = window_create();
  window_set_window_handlers(s_reorder_window, (WindowHandlers){
    .load = reorder_window_load,
    .unload = reorder_window_unload,
  });
  window_set_click_config_provider(s_reorder_window, reorder_click_config_provider);
  window_stack_push(s_reorder_window, true);
}

// ---------------------------------------------------------------------------
// Main window
// ---------------------------------------------------------------------------

static Window *s_main_window;

static uint16_t main_get_num_sections(MenuLayer *menu_layer, void *callback_context) {
  return 1;
}

static uint16_t main_get_num_rows(MenuLayer *menu_layer, uint16_t section_index,
                                  void *callback_context) {
  // Row 0 = narrow entry row (up-arrow -> Shortcuts / Change order sub-menu);
  // then one row per shortcut; a hint row when empty.
  return 1 + (s_shortcut_count > 0 ? s_shortcut_count : 1);
}

//! Row 0 is a narrow accent entry row (indicates "more above"); shortcuts
//! keep a comfortable touch target.
static int16_t main_get_cell_height(MenuLayer *menu_layer, MenuIndex *cell_index,
                                    void *callback_context) {
#if defined(PBL_ROUND)
  return cell_index->row == 0 ? 15 : 40;
#else
  return cell_index->row == 0 ? 15 : 48;
#endif
}

// ---------------------------------------------------------------------------
// Main-menu pull-down gesture (touch). The sub-menu can only be entered by a
// pull that STARTED with the menu CONTENT at its very top (the real scroll
// offset — the touch bridge scrolls the content without moving the selection
// on this firmware, so the selection index is not a reliable signal) and the
// finger in the top band of the screen, and was RELEASED while armed: once
// the downward drag crosses PULL_ARM_DIST the narrow 3-dot row inverts to
// the accent fill — the "releasing now opens the sub-menu" cue — and
// dragging back up below the distance un-arms it again (highlight off, no
// sub-menu on release). Only a release with the row lit pushes the sub-menu,
// exactly like pressing UP on the top entry. The raw subscription is scoped
// by window appear/disappear: it is live only while the main window is the
// top window, so it never reads touches meant for covered windows. Platform
// scope: emery/gabbro only, like the reader touch layer in HeadeRSS.
// ---------------------------------------------------------------------------

#if defined(PBL_PLATFORM_EMERY) || defined(PBL_PLATFORM_GABBRO)

#define PULL_ARM_DIST 45   // px of downward travel that arms the settings pull
#define PULL_ENGAGE 8      // px before the rubber band engages (tap dead zone)
#define PULL_BAND_MAX 16   // px the sheet may shift (rubber-band feel)
#define PULL_BAND_FACTOR 2 // resistance: shift = pull / 2
// The pull must START physically in the top band of the screen — the 3-dot
// row plus the first shortcut row (~70 px) — so a scroll gesture that begins
// mid-list (wherever the finger lands) can never arm the settings pull.
#define PULL_TOP_ZONE 70
// The menu CONTENT must be at its very top (offset 0); selection index is
// not reliable here (see section comment).
#define PULL_TOP_OFFSET_TOL 4 // px of tolerance around offset 0

static bool s_pull_active;       // raw subscription live (main window is top)
static bool s_pull_down_at_top;  // menu at the top + finger in the band at touchdown
static bool s_pull_gest_active;  // a Touchdown was seen for the current touch
static bool s_pull_armed;        // the pull crossed the arm distance (row lit)
static GPoint s_pull_down;       // touchdown point
static Animation *s_pull_anim;   // snap-back animation

//! Is the main menu's content scrolled to its very top?
static bool menu_at_top(void) {
  ScrollLayer *sl = menu_layer_get_scroll_layer(s_main_menu);
  if (!sl) {
    return false;
  }
  return scroll_layer_get_content_offset(sl).y >= -PULL_TOP_OFFSET_TOL;
}

//! Raw touch stream: watches for the rubber-band pull only. All other
//! gestures (swipe scroll, tap select) stay with the touch bridge. The
//! s_pull_gest_active guard drops orphan events (a subscription can start
//! mid-gesture when the window appears during a pop), so a stray liftoff
//! with a stale anchor never reads as a pull.
//! Arming contract: the pull may only arm when it STARTED at the very top
//! with the finger in the top band (latched at touchdown), the menu is still
//! at the top, and the drag has travelled past PULL_ARM_DIST. Crossing that
//! distance lights the 3-dot row; dragging back below it un-arms. Only a
//! release while armed enters the sub-menu.
static void main_touch_handler(const TouchEvent *event, void *context) {
  if (!s_main_menu || !s_touch_enabled) {
    return;
  }
  if (event->type == TouchEvent_Touchdown) {
    s_pull_down = GPoint(event->x, event->y);
    // "At the very top" = the menu CONTENT is at offset 0 AND the finger
    // lands in the top band of the screen. Both are latched for the gesture.
    s_pull_down_at_top = menu_at_top() && (event->y <= PULL_TOP_ZONE);
    s_pull_gest_active = true;
    s_pull_armed = false; // a fresh touch starts unarmed
    arm_autoclose();      // any touch is an interaction
    ScrollLayer *sl = menu_layer_get_scroll_layer(s_main_menu);
    APP_LOG(APP_LOG_LEVEL_INFO, "touch: pull down y=%d off=%ld top=%d",
            (int)event->y,
            (long)(sl ? scroll_layer_get_content_offset(sl).y : 0),
            (int)s_pull_down_at_top);
    if (s_pull_anim) {
      Animation *old = s_pull_anim;
      s_pull_anim = NULL;
      animation_unschedule(old);
    }
    return;
  }
  if (!s_pull_gest_active) {
    return; // orphan MOVE/liftoff: not our touch
  }
  Layer *ml = menu_layer_get_layer(s_main_menu);
  GRect f = layer_get_frame(ml);
  if (event->type == TouchEvent_PositionUpdate) {
    int16_t dy = (int16_t)(event->y - s_pull_down.y);
    bool at_top_now = menu_at_top();
    // Arm/disarm: only a pull that started at the very top and is still at
    // the top crosses the arm distance. The lit row is the "releasing now
    // opens the sub-menu" cue, so it must mirror the trigger exactly.
    bool armed = s_pull_down_at_top && at_top_now && dy >= PULL_ARM_DIST;
    if (armed != s_pull_armed) {
      s_pull_armed = armed;
      layer_mark_dirty(ml); // the 3-dot row highlight follows the state
      APP_LOG(APP_LOG_LEVEL_INFO, "touch: pull %s (dy=%d)",
              armed ? "armed" : "disarmed", (int)dy);
    }
    // Rubber band: shift the sheet down (resisted) while pulling down at the
    // top; dragging back up lets the sheet follow back to rest.
    int16_t frame_y = 0;
    if (s_pull_down_at_top && at_top_now && dy >= PULL_ENGAGE) {
      frame_y = (dy - PULL_ENGAGE) / PULL_BAND_FACTOR;
      if (frame_y > PULL_BAND_MAX) {
        frame_y = PULL_BAND_MAX;
      }
    }
    if (f.origin.y != frame_y) {
      layer_set_frame(ml, GRect(0, frame_y, f.size.w, f.size.h));
    }
    return;
  }
  // Liftoff: enter the sub-menu only when the armed state was actually shown
  // (release-while-armed is the contract the highlight promised).
  s_pull_gest_active = false;
  bool at_top = menu_at_top();
  if (s_pull_down_at_top && at_top && s_pull_armed) {
    APP_LOG(APP_LOG_LEVEL_INFO, "touch: pull down -> sub-menu");
    s_pull_armed = false;
    if (f.origin.y != 0) { // put the sheet back before it gets covered
      layer_set_frame(ml, GRect(0, 0, f.size.w, f.size.h));
    }
    push_submenu_window();
    return;
  }
  // No trigger: clear the highlight and snap the sheet back.
  if (s_pull_armed) {
    s_pull_armed = false;
    layer_mark_dirty(ml);
  }
  if (f.origin.y != 0) {
    GRect from = f;
    GRect to = GRect(0, 0, f.size.w, f.size.h);
    s_pull_anim = (Animation *)property_animation_create_layer_frame(ml,
                                                                     &from, &to);
    animation_set_duration(s_pull_anim, 150);
    animation_set_curve(s_pull_anim, AnimationCurveEaseOut);
    animation_schedule(s_pull_anim);
  }
}

//! Arm the pull-down gesture while the main window is the top window.
static void pull_arm(void) {
  if (!s_pull_active && s_touch_enabled && touch_service_is_enabled()) {
    touch_service_subscribe(main_touch_handler, NULL);
    s_pull_active = true;
    s_pull_gest_active = false; // a fresh subscription sees no in-flight touch
  }
}

//! Disarm it when another window covers the main window.
static void pull_disarm(void) {
  if (s_pull_active) {
    touch_service_unsubscribe();
    s_pull_active = false;
  }
  if (s_pull_armed) { // never leave the 3-dot row lit while covered
    s_pull_armed = false;
    if (s_main_menu) {
      layer_mark_dirty(menu_layer_get_layer(s_main_menu));
    }
  }
}

#endif // touch-capable platforms

static void main_draw_row(GContext *ctx, const Layer *cell_layer, MenuIndex *cell_index,
                          void *callback_context) {
  uint16_t row = cell_index->row;
  GRect bounds = layer_get_bounds(cell_layer);

#if defined(PBL_ROUND)
  const int16_t side = round_row_margin(cell_layer, bounds.size.w);
  const int16_t icon_x = side;
  const int16_t text_x = side + 36;
  const int16_t text_right = bounds.size.w - side;
  const int16_t text_w = text_right - text_x;
  const int16_t badge_cx = bounds.size.w - side - 8;
  const int16_t badge_cy = 20;
  const int16_t title_y = 2;
  const int16_t sub_y = 22;
  const int16_t big_x = side;
  const int16_t big_w = bounds.size.w - 2 * side;
  const int16_t big_y = 5;
  const int16_t name_err_y = 26;
  const int16_t name_err_h = 14;
  const int16_t big_err_y = 26;
  const int16_t big_err_h = 14;
#else
  const int16_t icon_x = 6;
  const int16_t text_x = 44;
  const int16_t text_right = bounds.size.w - 6;
  const int16_t text_w = bounds.size.w - 50;
  const int16_t badge_cx = bounds.size.w - 16;
  const int16_t badge_cy = 16;
  const int16_t title_y = 4;
  const int16_t sub_y = 27;
  const int16_t big_x = 8;
  const int16_t big_w = bounds.size.w - 16;
  const int16_t big_y = 5;
  const int16_t name_err_y = 31;
  const int16_t name_err_h = 16;
  const int16_t big_err_y = 33;
  const int16_t big_err_h = 14;
#endif

  if (row == 0) {
    // Narrow entry row: three horizontal accent dots, centered. While the
    // pull-down gesture is armed the row INVERTS (accent fill, black dots)
    // — the cue that releasing the pull opens the sub-menu.
#if defined(PBL_PLATFORM_EMERY) || defined(PBL_PLATFORM_GABBRO)
    bool armed = s_pull_armed;
#else
    bool armed = false;
#endif
    graphics_context_set_fill_color(ctx, armed ? s_accent : theme_bg());
    graphics_fill_rect(ctx, bounds, 0, GCornerNone);
    int16_t cx = bounds.size.w / 2;
    int16_t cy = bounds.size.h / 2;
    graphics_context_set_fill_color(ctx, armed ? GColorBlack : s_accent);
    for (int i = -1; i <= 1; i++) {
      graphics_fill_circle(ctx, GPoint(cx + i * 6, cy), 2);
    }
    return;
  }
  if (row <= s_shortcut_count) {
    Shortcut *sc = &s_shortcuts[row - 1];
    GRect b = layer_get_bounds(cell_layer);
    bool selected = menu_layer_is_index_selected(s_main_menu, (MenuIndex *)cell_index);
    int16_t title_w = text_w;
    int16_t centered_w = big_w;
    int16_t missing_w;
#if defined(PBL_ROUND)
    if (sc->missing) {
      int16_t shortened = badge_cx - 8 - text_x;
      if (shortened < title_w) title_w = shortened;
      shortened = badge_cx - 8 - big_x;
      if (shortened < centered_w) centered_w = shortened;
    }
    missing_w = badge_cx - 8 - text_x;
#else
    missing_w = bounds.size.w - 68;
#endif
    if (missing_w < 0) {
      missing_w = 0;
    }

    // Row background: accent when selected, theme otherwise.
    graphics_context_set_fill_color(ctx, selected ? s_accent : theme_bg());
    graphics_fill_rect(ctx, b, 0, GCornerNone);

    // Execution feedback: the row's own icon/text are replaced by the
    // state icon (rocket / check / alert) and label (LAUNCHING / DONE /
    // FAILED + short error) so the row background and accent selection
    // stay untouched.
    bool exec = (row == (uint16_t)s_exec_row);
    bool exec_failed = exec && (s_exec_state == EXEC_FAILED);
    GColor exec_col = exec ? (exec_failed ? GColorRed : GColorGreen) : GColorClear;

    // Info line "name" preset: nothing but the name (or the exec state),
    // bigger and centered so the row reads at a glance. No icon, no
    // subtitle; a missing entity keeps its red '!' badge.
    if (s_subtitle_fields == SUBTITLE_NAME) {
      const char *label = exec
          ? (exec_failed ? "FAILED" : (s_exec_state == EXEC_DONE ? "DONE" : "LAUNCHING"))
          : (sc->name[0] ? sc->name : sc->key);
      graphics_context_set_text_color(ctx,
          exec ? (selected ? GColorBlack : exec_col)
               : (selected ? GColorBlack : theme_fg()));
      graphics_draw_text(ctx, label, fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD),
                         GRect(big_x, big_y, centered_w, 28),
                         GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
      if (exec && exec_failed) {
        graphics_context_set_text_color(ctx, selected ? GColorBlack : exec_col);
        graphics_draw_text(ctx, s_exec_error[0] ? s_exec_error : "Error",
                           fonts_get_system_font(FONT_KEY_GOTHIC_14),
                           GRect(big_x, name_err_y, centered_w, name_err_h),
                           GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
      } else if (!exec && sc->missing) {
        graphics_context_set_fill_color(ctx, GColorRed);
        graphics_fill_circle(ctx, GPoint(badge_cx, badge_cy), 8);
        graphics_context_set_text_color(ctx, GColorWhite);
        graphics_draw_text(ctx, "!", fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
                           GRect(badge_cx - 8, badge_cy - 8, 16, 16),
                           GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
      }
      return;
    }

    uint32_t icon_res;
    if (exec) {
      // Tinted glyphs: the exec state's own color (matches the title text).
      icon_res = exec_failed ? RESOURCE_ID_ICON_ALERT_RED
                             : (s_exec_state == EXEC_DONE ? RESOURCE_ID_ICON_CHECK_GREEN
                                                          : RESOURCE_ID_ICON_ROCKET_GREEN);
    } else {
      // Black glyphs on light rows and on the accent selection (black text),
      // white glyphs on dark rows — the icon always matches the title color.
      icon_res = (selected || !s_dark_mode) ? icon_resource(sc->icon_idx)
                                            : icon_resource_white(sc->icon_idx);
    }
    GBitmap *icon = gbitmap_create_with_resource(icon_res);
    // RGBA glyphs composite their own color via GCompOpSet; the transparent
    // background is left untouched, so there is no white/black square.
    graphics_context_set_compositing_mode(ctx, GCompOpSet);
    graphics_draw_bitmap_in_rect(ctx, icon, GRect(icon_x, (b.size.h - 32) / 2, 32, 32));
    gbitmap_destroy(icon);

    // Info line "none - big name" preset: the icon stays on the left, the
    // name is left-aligned like "none" but larger (24pt) and vertically
    // centered; no subtitle. The exec state icon still replaces the glyph.
    if (s_subtitle_fields == SUBTITLE_BIGNAME) {
      const char *label = exec
          ? (exec_failed ? "FAILED" : (s_exec_state == EXEC_DONE ? "DONE" : "LAUNCHING"))
          : (sc->name[0] ? sc->name : sc->key);
      graphics_context_set_text_color(ctx,
          exec ? (selected ? GColorBlack : exec_col)
               : (selected ? GColorBlack : theme_fg()));
      graphics_draw_text(ctx, label, fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD),
                         GRect(text_x, big_y, title_w, 28),
                         GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
      if (exec && exec_failed) {
        graphics_context_set_text_color(ctx, selected ? GColorBlack : exec_col);
        graphics_draw_text(ctx, s_exec_error[0] ? s_exec_error : "Error",
                           fonts_get_system_font(FONT_KEY_GOTHIC_14),
                           GRect(text_x, big_err_y, text_w, big_err_h),
                           GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
      } else if (!exec && sc->missing) {
        graphics_context_set_fill_color(ctx, GColorRed);
        graphics_fill_circle(ctx, GPoint(badge_cx, badge_cy), 8);
        graphics_context_set_text_color(ctx, GColorWhite);
        graphics_draw_text(ctx, "!", fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
                           GRect(badge_cx - 8, badge_cy - 8, 16, 16),
                           GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
      }
      return;
    }

    const char *title;
    if (exec) {
      title = exec_failed ? "FAILED" : (s_exec_state == EXEC_DONE ? "DONE" : "LAUNCHING");
    } else {
      title = sc->name[0] ? sc->name : sc->key;
    }
    // Exec label color: the exec color on theme rows, black on the accent
    // selection — green/red on the user's accent can vanish (the tinted
    // state icon still carries the color on both).
    graphics_context_set_text_color(ctx,
        exec ? (selected ? GColorBlack : exec_col)
             : (selected ? GColorBlack : theme_fg()));
    graphics_draw_text(ctx, title, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                       GRect(text_x, title_y, title_w, 22),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);

    if (exec) {
      // Subtitle: the short error on failure, nothing otherwise.
      if (exec_failed) {
        graphics_context_set_text_color(ctx, selected ? GColorBlack : exec_col);
        graphics_draw_text(ctx, s_exec_error[0] ? s_exec_error : "Error",
                           fonts_get_system_font(FONT_KEY_GOTHIC_14),
                           GRect(text_x, sub_y, text_w, 18),
                           GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
      }
    } else if (sc->missing) {
      graphics_context_set_text_color(ctx, selected ? GColorDarkGray : GColorRed);
      graphics_draw_text(ctx, "Missing in Home Assistant",
                         fonts_get_system_font(FONT_KEY_GOTHIC_14),
                         GRect(text_x, sub_y, missing_w, 18),
                         GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
      graphics_context_set_fill_color(ctx, GColorRed);
      graphics_fill_circle(ctx, GPoint(badge_cx, badge_cy), 8);
      graphics_context_set_text_color(ctx, GColorWhite);
      graphics_draw_text(ctx, "!", fonts_get_system_font(FONT_KEY_GOTHIC_14_BOLD),
                         GRect(badge_cx - 8, badge_cy - 8, 16, 16),
                         GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
    } else {
      // Second line: the Info-line setting picks which fields show, in
      // fixed order <symbol> · <area> · <tags> · <category> (0 = hidden).
      // The symbol always leads, followed by a '·' divider, so on overflow
      // the trailing ellipsis keeps the beginning fixed.
      uint8_t fields = s_subtitle_fields;
      if (fields) {
        bool sym = (fields & SUBTITLE_SYMBOL) != 0;
        // Static: keep the draw callback's frame small enough for the 2KB
        // app stack on non-touch platforms.
        static char sub[192];
        static char s2[200];
        sub[0] = '\0';
        if ((fields & SUBTITLE_AREA) && sc->area[0]) {
          snprintf(sub, sizeof(sub), "%s", sc->area);
        }
        if ((fields & SUBTITLE_TAGS) && sc->labels[0]) {
          size_t l = strlen(sub);
          snprintf(sub + l, sizeof(sub) - l, "%s%s", sub[0] ? " · " : "", sc->labels);
        }
        if (fields & SUBTITLE_CATEGORY) {
          size_t l = strlen(sub);
          // Category falls back to the HA domain default icon name.
          const char *category = sc->icon_name[0] ? sc->icon_name
                               : (sc->type ? "palette" : "script-text");
          snprintf(sub + l, sizeof(sub) - l, "%s%s", sub[0] ? " · " : "", category);
        }
        GColor sub_col = selected ? GColorBlack : theme_muted();
        graphics_context_set_text_color(ctx, sub_col);
        if (sym && sc->type) {
          // Scene: drawn play triangle (U+25B6 is not in the system fonts),
          // then a '·' divider before the fields — the triangle ends at
          // x=53, the text starts at x=57, so they never touch.
          if (s_scene_tri) {
            graphics_context_set_fill_color(ctx, sub_col);
            gpath_move_to(s_scene_tri, GPoint(text_x + 1, sub_y + 9));
            gpath_draw_filled(ctx, s_scene_tri);
          }
          if (sub[0]) {
            snprintf(s2, sizeof(s2), "· %s", sub);
            graphics_draw_text(ctx, s2, fonts_get_system_font(FONT_KEY_GOTHIC_14),
                               GRect(text_x + 13, sub_y, text_right - (text_x + 13), 18),
                               GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
          }
        } else if (sym) {
          snprintf(s2, sizeof(s2), sub[0] ? "$ · %s" : "$", sub);
          graphics_draw_text(ctx, s2, fonts_get_system_font(FONT_KEY_GOTHIC_14),
                             GRect(text_x, sub_y, text_w, 18),
                             GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
        } else {
          graphics_draw_text(ctx, sub, fonts_get_system_font(FONT_KEY_GOTHIC_14),
                             GRect(text_x, sub_y, text_w, 18),
                             GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
        }
      }
    }
  } else {
#if defined(PBL_ROUND)
    graphics_context_set_fill_color(ctx, theme_bg());
    graphics_fill_rect(ctx, bounds, 0, GCornerNone);
    graphics_context_set_text_color(ctx, theme_fg());
    graphics_draw_text(ctx, "No shortcuts yet", fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                       GRect(side, title_y, bounds.size.w - 2 * side, 22),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
    graphics_context_set_text_color(ctx, theme_muted());
    graphics_draw_text(ctx, "Open Shortcuts to add", fonts_get_system_font(FONT_KEY_GOTHIC_14),
                       GRect(side, sub_y, bounds.size.w - 2 * side, 18),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
#else
    menu_cell_basic_draw(ctx, cell_layer, "No shortcuts yet",
                         "Open Shortcuts to add", NULL);
#endif
  }
}

static void main_select_cb(MenuLayer *menu_layer, MenuIndex *cell_index, void *callback_context) {
  uint16_t row = cell_index->row;
  if (row == 0) {
    push_submenu_window();
  } else if (row <= s_shortcut_count) {
    Shortcut *sc = &s_shortcuts[row - 1];
    if (sc->missing) {
      // Gone from Home Assistant: SELECT deletes, BACK keeps. Never try
      // to execute a shortcut that no longer exists.
      dialog_show_delete(sc);
      return;
    }
    execute_shortcut(sc);
  } else {
    push_submenu_window();
  }
}

static void apply_accent(void) {
  if (s_main_menu) {
    menu_layer_set_highlight_colors(s_main_menu, s_accent, GColorBlack);
  }
  if (s_edit_menu) {
    menu_layer_set_highlight_colors(s_edit_menu, s_accent, GColorBlack);
  }
}

static GColor theme_bg(void) { return s_dark_mode ? GColorBlack : GColorWhite; }
static GColor theme_fg(void) { return s_dark_mode ? GColorWhite : GColorBlack; }
static GColor theme_muted(void) { return s_dark_mode ? GColorLightGray : GColorDarkGray; }

static void apply_theme(void) {
  if (s_main_menu) {
    menu_layer_set_normal_colors(s_main_menu, theme_bg(), theme_fg());
  }
  if (s_edit_menu) {
    menu_layer_set_normal_colors(s_edit_menu, theme_bg(), theme_fg());
  }
}

// Custom click handling so UP on the first shortcut opens the sub-menu and
// the selection starts on the first shortcut (not the dots row).
static uint16_t main_total_rows(void) {
  return 1 + (s_shortcut_count > 0 ? s_shortcut_count : 1);
}

static void main_up_click(ClickRecognizerRef rec, void *ctx) {
  arm_autoclose(); // interaction resets the idle close countdown
  MenuIndex idx = menu_layer_get_selected_index(s_main_menu);
  if (idx.row <= 1) {
    push_submenu_window();  // push upwards on the first entry
    return;
  }
  idx.row--;
  menu_layer_set_selected_index(s_main_menu, idx, MenuRowAlignCenter, true);
}

static void main_down_click(ClickRecognizerRef rec, void *ctx) {
  arm_autoclose(); // interaction resets the idle close countdown
  MenuIndex idx = menu_layer_get_selected_index(s_main_menu);
  if (idx.row + 1 < main_total_rows()) {
    idx.row++;
    menu_layer_set_selected_index(s_main_menu, idx, MenuRowAlignCenter, true);
  }
}

static void main_select_click(ClickRecognizerRef rec, void *ctx) {
  arm_autoclose(); // interaction resets the idle close countdown
  MenuIndex idx = menu_layer_get_selected_index(s_main_menu);
  main_select_cb(s_main_menu, &idx, NULL);
}

static void main_click_config_provider(void *ctx) {
  window_single_click_subscribe(BUTTON_ID_UP, main_up_click);
  window_single_click_subscribe(BUTTON_ID_DOWN, main_down_click);
  window_single_click_subscribe(BUTTON_ID_SELECT, main_select_click);
}

static void main_window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);

  window_set_background_color(window, theme_bg());

  s_main_menu = menu_layer_create(bounds);
  menu_layer_set_callbacks(s_main_menu, NULL, (MenuLayerCallbacks){
    .get_num_sections = main_get_num_sections,
    .get_num_rows = main_get_num_rows,
    .get_cell_height = main_get_cell_height,
    .draw_row = main_draw_row,
    .select_click = main_select_cb,
  });
  window_set_click_config_provider(window, main_click_config_provider);
  menu_layer_pad_bottom_enable(s_main_menu, true);
  // Dark/light rows with accent highlight.
  menu_layer_set_normal_colors(s_main_menu, theme_bg(), theme_fg());
  menu_layer_set_highlight_colors(s_main_menu, s_accent, GColorBlack);
  layer_add_child(root, menu_layer_get_layer(s_main_menu));
  // Always start on the first shortcut.
  MenuIndex first = { .section = 0, .row = 1 };
#if defined(PBL_ROUND)
  // Avoid the center-focus animation leaving row 0 selected on round.
  menu_layer_set_selected_index(s_main_menu, first, MenuRowAlignCenter, false);
#else
  menu_layer_set_selected_index(s_main_menu, first, MenuRowAlignCenter, true);
#endif
}

static void main_window_unload(Window *window) {
#if defined(PBL_PLATFORM_EMERY) || defined(PBL_PLATFORM_GABBRO)
  if (s_pull_anim) {
    Animation *old = s_pull_anim;
    s_pull_anim = NULL;
    animation_unschedule(old); // never animate a destroyed menu
  }
#endif
  menu_layer_destroy(s_main_menu);
  s_main_menu = NULL;
}

static void main_window_appear(Window *window) {
#if defined(PBL_ROUND)
  // Round MenuLayer starts/resets on row 0 (the dots entry); row 0 is never
  // a valid main selection here, so move it to the first shortcut/hint row.
  MenuIndex sel = menu_layer_get_selected_index(s_main_menu);
  menu_layer_reload_data(s_main_menu);
  if (sel.row == 0) {
    sel.row = 1;
  }
  menu_layer_set_selected_index(s_main_menu, sel, MenuRowAlignCenter, false);
#else
  menu_layer_reload_data(s_main_menu);
#endif
#if defined(PBL_PLATFORM_EMERY) || defined(PBL_PLATFORM_GABBRO)
  pull_arm();
#endif
  arm_autoclose(); // idle timeout starts when the main screen is visible
}

static void main_window_disappear(Window *window) {
#if defined(PBL_PLATFORM_EMERY) || defined(PBL_PLATFORM_GABBRO)
  pull_disarm();
#endif
  cancel_autoclose(); // any other window (sub-menu, dialog, settings) suspends it
}

static void push_main_window(void) {
  s_main_window = window_create();
  window_set_window_handlers(s_main_window, (WindowHandlers){
    .load = main_window_load,
    .appear = main_window_appear,
    .disappear = main_window_disappear,
    .unload = main_window_unload,
  });
  window_stack_push(s_main_window, true);
}

// ---------------------------------------------------------------------------
// AppMessage
// ---------------------------------------------------------------------------

//! Hand the durable config to the phone JS. It is what teaches the JS its
//! base URL and token right after a save (its own config cache is only
//! written on 'ready' or by this reply), so it must precede any request that
//! needs credentials.
static void send_config_to_phone(void) {
  DictionaryIterator *out;
  if (app_message_outbox_begin(&out) != APP_MSG_OK) {
    return;
  }
  dict_write_cstring(out, MESSAGE_KEY_BaseUrl, s_base_url);
  dict_write_cstring(out, MESSAGE_KEY_Token, s_token);
  dict_write_int32(out, MESSAGE_KEY_ConfirmEnabled, s_confirm_enabled ? 1 : 0);
  dict_write_int32(out, MESSAGE_KEY_AccentColor, (int32_t)s_accent_hex);
  dict_write_int32(out, MESSAGE_KEY_DarkMode, s_dark_mode ? 1 : 0);
  dict_write_int32(out, MESSAGE_KEY_TouchEnabled, s_touch_enabled ? 1 : 0);
  dict_write_int32(out, MESSAGE_KEY_AutoClose, s_autoclose_seconds);
  dict_write_end(out);
  app_message_outbox_send();
}

static void inbox_received(DictionaryIterator *iter, void *context) {
  Tuple *t;
  Tuple *t2;
  if ((t = dict_find(iter, MESSAGE_KEY_ResultCode))) {
    fetch_timer_cancel(); // the reply arrived, whatever it says
    int32_t code = t->value->int32;
    Tuple *text_t = dict_find(iter, MESSAGE_KEY_ResultText);
    const char *text = text_t ? text_t->value->cstring : "";
    if (s_exec_row >= 0) {
      if (s_timeout_timer) { app_timer_cancel(s_timeout_timer); s_timeout_timer = NULL; }
      if (code == 200) {
        s_exec_state = EXEC_DONE;
        arm_autoclose();
      } else {
        s_exec_state = EXEC_FAILED;
        snprintf(s_exec_error, sizeof(s_exec_error), "%s", text[0] ? text : "Error");
        vibe_double();
      }
      arm_exec_revert();
      menu_layer_reload_data(s_main_menu);
    } else if (s_dialog_active) {
      if (code == 200) {
        dialog_show_final(true, "Done!");
        arm_autoclose();
      } else {
        dialog_show_final(false, text[0] ? text : "Error");
      }
    } else if (s_edit_visible) {
      edit_show_status_error(text[0] ? text : "Fetch error");
    } else {
      APP_LOG(APP_LOG_LEVEL_INFO, "ResultCode %ld with no active UI; ignored", (long)code);
    }
    return;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_ShortcutCount))) {
    if ((t2 = dict_find(iter, MESSAGE_KEY_LabelList))) {
      label_list_store(t2->value->cstring);
    }
    edit_begin_collect(t->value->int32);
    // Empty result: finish here, or the screen waits for entries that are
    // never coming — the update dialog would sit on "Updating..." for good.
    if (s_script_expected == 0) {
      if (s_edit_update_mode) {
        metadata_apply();
      } else if (s_edit_visible) {
        edit_fetch_done();
      }
    }
    return;
  }
  if (dict_find(iter, MESSAGE_KEY_ScriptName) || dict_find(iter, MESSAGE_KEY_ScriptKey)) {
    edit_collect_script(iter);
    return;
  }
  // Labels-only reply (FetchLabels): no entities follow, so this must be
  // checked after ShortcutCount to leave the combined browse header to the
  // branch above.
  if ((t = dict_find(iter, MESSAGE_KEY_LabelList))) {
    label_list_store(t->value->cstring);
    sub_page_reload(SUB_PAGE_SHORTCUTS);
    return;
  }
  // Config save from Clay: the phone app delivers every messageKey value to
  // the watch. Store durably (flash) and acknowledge visibly.
  Tuple *base_t = dict_find(iter, MESSAGE_KEY_BaseUrl);
  if (base_t) {
    Tuple *tok_t = dict_find(iter, MESSAGE_KEY_Token);
    Tuple *conf_t = dict_find(iter, MESSAGE_KEY_ConfirmEnabled);
    Tuple *acc_t = dict_find(iter, MESSAGE_KEY_AccentColor);
    Tuple *dark_t = dict_find(iter, MESSAGE_KEY_DarkMode);
    Tuple *touch_t = dict_find(iter, MESSAGE_KEY_TouchEnabled);
    Tuple *auto_t = dict_find(iter, MESSAGE_KEY_AutoClose);
    persist_save_config(
      base_t->value->cstring,
      tok_t ? tok_t->value->cstring : NULL,
      conf_t ? conf_t->value->int32 != 0 : s_confirm_enabled,
      acc_t ? (uint32_t)acc_t->value->int32 : 0,
      dark_t ? dark_t->value->int32 != 0 : s_dark_mode,
      touch_t ? touch_t->value->int32 != 0 : s_touch_enabled,
      auto_t ? auto_t->value->int32 : s_autoclose_seconds);
    apply_accent();
    apply_theme();
    app_touch_navigation_enable(s_edit_window ? false : s_touch_enabled);
    APP_LOG(APP_LOG_LEVEL_INFO, "Config saved from phone");
    if (s_dialog_active) {
      dialog_show_final(true, "Settings saved");
    } else {
      dialog_create();
      dialog_show_final(true, "Settings saved");
    }
    // URL/token may have just become usable. The JS only learns them from a
    // config reply (its own cache is written on 'ready'), so hand the config
    // over: the JS refreshes the label list itself once it has credentials,
    // which keeps this to a single outbound message per save and avoids
    // racing the outbox.
    send_config_to_phone();
    return;
  }
  // Config request from the JS (on 'ready'): reply with the durable copy.
  if (dict_find(iter, MESSAGE_KEY_RequestConfig)) {
    send_config_to_phone();
    return;
  }
  if ((t = dict_find(iter, MESSAGE_KEY_ConfirmEnabled))) {
    s_confirm_enabled = t->value->int32 != 0;
    persist_write_int(PERSIST_KEY_CONFIRM, s_confirm_enabled ? 1 : 0);
    APP_LOG(APP_LOG_LEVEL_INFO, "ConfirmEnabled set to %d", s_confirm_enabled ? 1 : 0);
    return;
  }
  APP_LOG(APP_LOG_LEVEL_INFO, "Unrecognized AppMessage payload");
}

static void inbox_dropped(AppMessageResult reason, void *context) {
  APP_LOG(APP_LOG_LEVEL_ERROR, "AppMessage inbox dropped (%d)", (int)reason);
}

static void outbox_sent(DictionaryIterator *iter, void *context) {
  APP_LOG(APP_LOG_LEVEL_INFO, "AppMessage sent");
}

static void outbox_failed(DictionaryIterator *iter, AppMessageResult reason, void *context) {
  APP_LOG(APP_LOG_LEVEL_ERROR, "AppMessage outbox failed");
  if (s_exec_row >= 0) {
    if (s_timeout_timer) { app_timer_cancel(s_timeout_timer); s_timeout_timer = NULL; }
    s_exec_state = EXEC_FAILED;
    snprintf(s_exec_error, sizeof(s_exec_error), "Send failed");
    vibe_double();
    arm_exec_revert();
    menu_layer_reload_data(s_main_menu);
  } else if (s_dialog_active) {
    dialog_show_final(false, "Send failed");
  } else if (s_edit_visible) {
    edit_show_status_error("Send failed");
  }
}

// ---------------------------------------------------------------------------
// App lifecycle
// ---------------------------------------------------------------------------

static void init(void) {
  app_message_register_inbox_received(inbox_received);
  app_message_register_inbox_dropped(inbox_dropped);
  app_message_register_outbox_sent(outbox_sent);
  app_message_register_outbox_failed(outbox_failed);
  app_message_open(4096, 1024);

  s_scene_tri = gpath_create(&SCENE_TRI_PATH_INFO);

  persist_load();

  // Native touch navigation (the firmware's own Tier-1 MenuLayer handling),
  // enabled only when the user turns it on in settings: on firmware 4.33.1
  // the opt-in currently faults on first touch (PebbleOS issue #1865), so the
  // default is OFF until that firmware bug is fixed.
  app_touch_navigation_enable(s_touch_enabled);

  push_main_window();
}

static void deinit(void) {
  if (s_main_window) {
    window_destroy(s_main_window);
    s_main_window = NULL;
  }
  if (s_scene_tri) {
    gpath_destroy(s_scene_tri);
    s_scene_tri = NULL;
  }
}

int main(void) {
  init();
  app_event_loop();
  deinit();
}
