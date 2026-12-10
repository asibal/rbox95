# Implementation plan: `box3`, a customizable factory-style effect chain Box App

**Goal:** turn this project (currently a verbatim copy of `apps/resona_factory`) into an App that
owns an ordered effect chain: the five factory engines **Gate → Comp → Resona (AMP) → NAM → Cab**
by default, each individually enable/disable-able, plus installed RPK effects inserted before,
between or after them.

The chain ends with a **`+` tile**. Pressing it opens an **ADD EFFECT** page with:

- **EFFECT** — choose the RPK effect to add
- **POSITION** — integer insert index; `0` is the start, anything ≥ chain length means last
- **ADD EFFECT** — create the instance, insert it and rebuild the audio graph
- **SAVE PRESET** — writes the current chain to the App's own preset slot

A **SAVE** button is also added to the main-page header, so saving does not require opening the
add page. The existing Encoder 1 double-click save shortcut stays.

---

## 0. Headline conclusions

1. **The UI is already here.** `box3` is the factory app source. `src/renderer.c`,
   `src/renderer.h`, `src/ui_pixel_font.h` and `src/generated/box_ui_pedal_assets.inc` are reused
   nearly unchanged. The controller in `src/factory.c` is what gets replaced.
2. **This is a full replacement App, not an overlay.** `effects_begin()` suspends platform
   presets for the App's lifetime. Platform preset load/save/edit (`program_*`) must be removed
   from this App and replaced with App-owned preset slots in `app_store`.
3. **Keep the App in C.** `resona::Effects` (`effects.hpp`) is C++, but this App is C. Porting the
   whole factory controller to C++ would be invasive (designated initializers, C idioms). Use the
   C platform table directly (`resona_effect_source_init`, `effect_create`,
   `effects_graph_set`). A ~60-line C graph helper replaces `effects.hpp`. The attached plan's
   architecture still applies; only that helper is different.
4. **The pack-ID gap is fixed by a platform API extension, not by a curated list.** SDK 1.0.0 has
   no call that returns an installed RPK's reverse-DNS **pack ID**, which `effect_create()` needs.
   The chosen path is to add a tail-extended `entry_pack_id()` to `resona_platform`, implement it
   in the firmware/host model, and make the picker enumerate every installed pack. The App keeps
   a fallback for older firmware. See §14 for the API contract, ABI rules and rollout.
5. **"Re-create the chain" means rebuild routes, not destroy/recreate every instance.** Adding an
   effect creates one instance, inserts it in the array, and commits a new route graph. Existing
   effects keep their handles, DSP state and parameters.
6. **Built-ins are permanent, added RPKs are removable.** The five factory engines can be
   disabled but not deleted; this keeps a predictable "factory chain" core. Added packs can be
   removed. Every effect can be reordered.

---

## 1. Current state of this repository

| File | State | Fate |
| --- | --- | --- |
| `src/factory.c` (2,298 lines) | Factory controller, platform presets, program jobs, pack screen | Rewrite as `src/chain.c` |
| `src/renderer.c` (1,015 lines) | Pixel UI, no platform calls | Keep, small changes |
| `src/renderer.h` (133 lines) | `box_ui_render_state_t` contract | Keep, add constants/fields |
| `src/ui_pixel_font.h` | Font | Keep |
| `src/generated/box_ui_pedal_assets.inc` | Pedal artwork | Keep |
| `src/program_ui.inc` | Preset job/loading machinery | Delete (and remove its `#include`) |
| `resona.project.json` | `org.example.box3`, 0.1.0, sources `factory.c`, `renderer.c` | Update |
| `README.md` | one-line placeholder | Replace before release |

The project is committed cleanly at `b5f38a8`, so the rewrite is easy to review.

---

## 2. Scope and decisions

| Decision | Choice | Why |
| --- | --- | --- |
| Audio ownership | `P->effects_begin()` once in `app_init` | No release API; graph is reconstructed every boot |
| Language | C | Existing controller and renderer are C; avoid C++ conversion |
| Graph helper | Small C wrapper over `resona_effect_*` | Same semantics as `effects.hpp`, no C++ |
| Chain representation | `fx_t g_fx[MAX_FX]` in chain order | `effects_graph_set` takes routes; array order defines order |
| Max chain length | `MAX_FX = 8` (5 built-ins + 3 add-ons) | Fits the 4 KiB App store with 4 preset slots; CPU is the real limit |
| Max parameters | `MAX_PARAMS = 16` | Covers current built-ins and typical packs; matches renderer rows |
| Presets | 4 App-owned slots in `app_store` | Platform presets are unusable while the App owns audio |
| Pack selection | `entry_pack_id()` platform API | Lists every installed RPK by its real reverse-DNS ID; see §14 |
| Old firmware | Catalog fallback + feature detection | The App still runs if `entry_pack_id` is absent |
| Pack custom screen | Not supported | No handle-based `program_effect_screen_*`; use generic editor |
| Built-in enable | `enabled` flag + skip in routes + rebuild | Deterministic; does not rely on `effect_enable(0)` semantics |
| Whole-chain bypass | App-owned route `Guitar → Output` | `RESONA_SETTING_BYPASS` semantics are undocumented for App graphs; verify on device |
| Renderer | Keep the pixel renderer | Same look by definition |

### Non-goals for v1

- Full installed-pack enumeration on firmware older than the `entry_pack_id()` release; the App
  falls back to the compiled catalog there (see §14).
- Pack-provided custom UI inside an App-owned chain.
- Preset naming via text entry (slots are numbered).
- Parallel effect routing (serial chain only).
- MIDI CC mapping of the new chain (platform MIDI mapping still applies to the platform, not this graph).

---

## 3. Reuse map: what stays, what is rewritten

### 3.1 Keep unchanged

- `renderer.c` drawing functions, pedal art, meters, popups, toast, Global EQ, settings layout.
- Formatting helpers in `factory.c`:
  `format_percent`, `format_db_tenths`, `format_knob_tenths`, `format_pm10_db`, `format_ratio`,
  `format_eq_steps`, `format_ir_cut_frequency`, `format_pack_value`.
- Settings and EQ: `format_setting_values`, `build_settings_rows`, `edit_setting`, `eq_apply`,
  `move_global_eq`.
- UI state helpers: `now`, `clamp_int`, `step_index_clamped`, `show_toast`,
  `update_tile_window`, `show_volume_popup`, `poll_led`, `led_pulse`.
- Input skeleton: `handle_input`, `primary_action`, `save_action`, `home_action`,
  `encoder1_long_action` — adapted to App state.
- Encoder 2 popup rendering (`fill_enc2_popup`), but its data source changes.

### 3.2 Replace the platform source

| Factory function / area | New implementation |
| --- | --- |
| `effect_count`, `effect_at`, `effect_builtin`, `effect_engine`, `effect_is_rpk`, `effect_title`, `effect_enabled` | Read `g_fx[]` / `effect_info` |
| `read_chain`, `sync` | `refresh_chain()` from handles + `effect_info`; keep settings/EQ/volume sync |
| `scan_models`, `model_bank`, `effect_has_model`, `model_selected`, `model_browse_origin` | Keep model entry scan; model value comes from `fx.model` |
| `param_norm_get/set`, `param_percent`, `cab_level_tenths`, `nudge_effect_param` | Use the App's `fx.values[]` cache + `effect_param_set` (no getter exists) |
| `build_editor_rows` | Same layout, values from cache |
| `toggle_effect` | Set `fx.enabled`, then `rebuild_graph()` |
| `reorder_selected_effect`, `submit_chain_edit` | Move array element, `rebuild_graph()`; no job |
| `picker_open/choose` | Two modes: “add effect” selection and optional remove selection |
| Preset functions (`preset_*`, `apply_*`, `commit_*`, `save_preset`) | App-store slots; no platform jobs |
| `perform_action`, `toggle_engine` | Operate on App instances |
| `render_pack_screen` | Remove; added packs use generic parameter rows |
| `program_*` calls and `RESONA_CHANGED_CHAIN/PROGRAM_JOB` | Remove entirely |
| `program_ui.inc` | Delete |

### 3.3 Remove from the file header comments

The factory comment block still describes platform presets and program jobs. Replace it with the
new chain/App-store description so the source is honest.

---

## 4. Project layout and identity

Recommended layout (small, reviewable):

```text
src/
  chain.c          app entry, UI controller, input, rendering glue
  chain_graph.c    fx model, creation, parameter cache, route rebuild
  chain_graph.h
  chain_store.c    app_store schema, CRC, slot load/save
  chain_store.h
  renderer.c
  renderer.h
  ui_pixel_font.h
  generated/box_ui_pedal_assets.inc
```

If splitting feels heavy, start with `chain.c` + `chain_graph.h` and split `chain_store.c` only
when the store code appears. The important boundary is: **no platform `program_*` calls anywhere
in the project**.

`resona.project.json`:

```json
{
  "name": "box3",
  "id": "org.example.box3",
  "version": "0.2.0",
  "api": 1,
  "description": "Customizable factory-style effect chain",
  "kind": "app",
  "sources": [
    "src/chain.c",
    "src/chain_graph.c",
    "src/chain_store.c",
    "src/renderer.c"
  ]
}
```

Rename `factory.c` → `chain.c` in the same commit as the manifest change. Keep the GPL-3.0
headers and provenance notices.

Before release, decide whether `org.example.box3` is the final App ID. Changing it later starts a
new App store (settings and presets are lost). Do it **before** users save presets.

---

## 5. Runtime architecture

Entry points stay the same:

```c
static int  app_init (void *state, const resona_platform *P);
static void app_event(void *state, const resona_app_event *ev);
static void app_frame(void *state, uint32_t ms);
const resona_app *resona_app_get(void);
```

Boot order in `app_init`:

1. Validate `P->version` / `P->size`; `device_info`; `screen_begin`; require `stride == 320`.
2. `store_load()` — gestures, Enc 2 mapping, active preset slot, bypass.
3. `scan_models()` — AMP/NAM/IR entries for the model browser.
4. `pack_catalog_refresh()` — enumerate installed pack entries and resolve each ID with
   `entry_pack_id()`; fall back to the compiled catalog only on older firmware (§14).
5. `P->effects_begin()` — take audio ownership. On negative return, log and fail `init` with a
   clear message (safe mode explains the App did not start).
6. Load the active App preset:
   - recreate every stored effect in order (built-ins and packs),
   - apply cached parameters,
   - mark missing packs as placeholders,
   - build and commit the graph.
   If no preset exists, build the **factory default** Gate → Comp → AMP → NAM → Cab.
7. `sync()` for volume/EQ/settings; seed UI state; `render_ui()`.

Budget note: `init` has a 2 s CPU budget. Creating 5–8 instances synchronously is the intended
pattern, but the plan should measure on hardware. If boot becomes tight, defer creation of the
last effects to the first frame and present an “INITIALISING” page.

---

## 6. Data model

```c
#define MAX_FX       8
#define MAX_PARAMS   16
#define PACK_ID_MAX  60

enum { FX_KIND_FACTORY = 1, FX_KIND_PACK = 2 };

typedef struct {
    resona_effect_handle handle;      /* 0 = missing/failed placeholder */
    uint8_t  kind;                    /* FX_KIND_* */
    uint8_t  engine;                  /* RESONA_ENGINE_* for factory */
    uint8_t  variant;                 /* Gate: 1 = Auto Gate */
    uint8_t  enabled;
    uint8_t  model;                   /* model index 0..29, or 255 = auto */
    uint8_t  param_count;             /* from effect_info, authoritative */
    uint8_t  missing;                 /* stored pack could not be created */
    float    values[MAX_PARAMS];      /* App-owned cache, seeded from .def */
    char     name[61];                /* stable copy of effect_info.name */
    char     pack_id[PACK_ID_MAX + 1];/* for persistence */
    uint32_t pack_crc32;
} fx_t;

static fx_t    g_fx[MAX_FX];
static uint8_t g_fx_count;            /* instances, in chain order */
static bool    g_bypass;              /* App-owned */
static bool    g_preset_dirty;        /* unsaved changes */
static int     g_preset_slot;         /* 0..APP_PRESET_SLOTS-1 */
static int     g_enc2_fx = -1, g_enc2_param = -1; /* App-owned mapping */
```

Rules:

- `g_fx[]` **is** the chain order. No separate order array.
- `handle == 0` means a missing pack placeholder or a failed creation. The graph skips it.
- `name` must be a stable buffer; never point `effect_pack_name[]` at a transient `effect_info`.
- `param_count` comes from `effect_info`, not a hard-coded table. AMP/NAM/CAB counts follow the
  loaded model.
- `values[]` is the only parameter source of truth. There is no `effect_param_get`.

### 6.1 C graph helper

```c
#define MAX_ROUTES (MAX_FX + 12)

typedef struct {
    resona_effect_route routes[MAX_ROUTES];
    uint32_t count;
} graph_t;

static graph_t g_graph;

static int graph_connect(uint32_t source, uint32_t destination,
                         uint8_t source_channel, uint8_t destination_channel)
{
    if (g_graph.count >= MAX_ROUTES) return RESONA_ERR_FULL;
    g_graph.routes[g_graph.count++] = (resona_effect_route){
        source, destination, 1.0f, source_channel, destination_channel, 0
    };
    return RESONA_OK;
}

static int graph_commit(void)
{
    resona_effect_graph g = {
        RESONA_EFFECTS_VERSION, sizeof(g), g_graph.count, g_graph.routes
    };
    return P->effects_graph_set(&g);
}
```

This replaces `resona::Effects`; it uses static memory (no `P->alloc`, no heap accounting).
`effects_graph_set` copies the routes, so the static buffer may be reused immediately.

---

## 7. Audio graph mechanics

### 7.1 Build/commit

```c
static int rebuild_graph(void)
{
    g_graph.count = 0;
    uint32_t prev = RESONA_EFFECT_GUITAR;

    for (uint8_t i = 0; i < g_fx_count; ++i) {
        if (!g_fx[i].enabled || !g_fx[i].handle) continue;
        if (graph_connect(prev, g_fx[i].handle, 0, 0) != RESONA_OK) return -1;
        prev = g_fx[i].handle;
    }
    if (graph_connect(prev, RESONA_EFFECT_OUTPUT, 0, 0) != RESONA_OK) return -1;
    if (graph_connect(prev, RESONA_EFFECT_OUTPUT, 0, 1) != RESONA_OK) return -1;

    /* Keep USB/Bluetooth monitoring and USB capture working like the factory App. */
    graph_connect(RESONA_EFFECT_USB, RESONA_EFFECT_OUTPUT, 0, 0);
    graph_connect(RESONA_EFFECT_USB, RESONA_EFFECT_OUTPUT, 1, 1);
    graph_connect(RESONA_EFFECT_BLUETOOTH, RESONA_EFFECT_OUTPUT, 0, 0);
    graph_connect(RESONA_EFFECT_BLUETOOTH, RESONA_EFFECT_OUTPUT, 1, 1);
    graph_connect(RESONA_EFFECT_MAIN, RESONA_EFFECT_CAPTURE, 0, 0);
    graph_connect(RESONA_EFFECT_MAIN, RESONA_EFFECT_CAPTURE, 1, 1);

    return graph_commit();
}
```

Notes:

- Effects are mono; the guitar source uses channel 0.
- `output()` semantics are two routes (L/R); the helper above writes them explicitly.
- `RESONA_EFFECT_MAIN` is “post-EQ device mix, capture only”. It is the right capture source, not
  the chain output. Verify on hardware.
- When all effects are disabled or missing, `prev` stays `Guitar`, so the dry path is automatic.
- On commit failure the platform retains the previous graph. Still call `g_graph.count = 0` before
  the next attempt so stale routes cannot leak.
- If `RESONA_SETTING_BYPASS` is later proven to apply to App graphs, replace the `Guitar → Output`
  routing with the setting. Until then, keep bypass App-owned (§11.4).

### 7.2 Enable/disable

- Toggle `fx.enabled`, then `rebuild_graph()`.
- Do **not** rely on `effect_enable(h, 0)` as a dry pass-through; its behavior inside a graph is
  not documented. Skipping the effect in the route list is deterministic.
- Disabled/unconnected instances still consume memory/code; this is accepted.
- If `effect_enable` fails, keep the flag unchanged and toast.

### 7.3 Add / remove / reorder transaction rules

**Add at index `k`:**

1. Reject if `g_fx_count >= MAX_FX` → “CHAIN FULL”.
2. Create the instance (`pack` or `factory`). Handle `0`/negative → toast the mapped error.
3. Read `effect_info`; seed `values[i] = effect_param_info(i).def`; copy `name`.
4. Clamp `k = min(k, g_fx_count)`.
5. Insert at `k`; `rebuild_graph()`.
6. On failure: remove the entry, `effect_destroy(handle)` (no routes were committed), rebuild the
   old graph, toast “CHAIN REBUILD FAILED”.

**Remove at `k` (added packs only):**

1. Remove from the array; `rebuild_graph()`.
2. On success: `effect_destroy(handle)` (legal only after routes are gone).
3. On failure: reinsert, restore the graph.
4. Built-ins: refuse with “FACTORY EFFECT” (disable instead).

**Reorder:**

- Move within `g_fx[]`; `rebuild_graph()`; no destroy/recreate.
- On failure, restore the old order and rebuild.

### 7.4 Model / variant change

There is no `effect_model` for handles. To change AMP/NAM/CAB model or Gate variant:

1. Create the replacement instance with the new model/variant (before destroying the old one).
2. If creation fails, keep the old instance and toast.
3. Insert the new handle in the same position, rebuild/commit.
4. On success, destroy the old handle (routes are gone).
5. Reapply cached values, clamped to the new `param_count`.
6. If commit fails, destroy the new handle, restore the old handle, rebuild, toast.

This avoids a silent gap and handles the parameter-set change (Gate Auto Gate, AMP model).

---

## 8. The `+` tile and the ADD EFFECT screen

### 8.1 Main page

- The last tile is always an **ADD** tile: dashed outline, a large `+`, label `ADD`.
- Click → `open_add_screen()`.
- The add tile scrolls with the chain; `BOX_UI_VISIBLE_EFFECTS` stays 5.
- `BOX_UI_MAX_EFFECTS` becomes `MAX_FX + 1 = 9`.

Renderer changes:

- `draw_effect_slot()`: replace the swap arrows with a plus glyph; label `ADD`.
- `render_main()`: use `BOX_UI_MAIN_EFFECT0` instead of hard-coded `3U` for tile selection.
- `state.effect_slot` remains the “add tile shown” flag.

### 8.2 ADD EFFECT page

New view `BOX_VIEW_ADD`. Reuse the settings-style row renderer (title + 5 rows).

| Row | Label | Value | Interaction |
| --- | --- | --- | --- |
| 0 | `EFFECT` | selected RPK name, or `NONE` | Click opens the RPK list; turn while editing cycles |
| 1 | `POSITION` | `0`..`N`, `END` when `N == chain length` | Click to edit, turn to change, click to confirm |
| 2 | `ADD EFFECT` | `ADD` | Click creates + inserts + rebuilds, returns to main |
| 3 | `REMOVE EFFECT` | selected added pack, or `NONE` | Optional; click removes with confirm (§9.3) |
| 4 | `SAVE PRESET` | `SAVE` | Click saves the current preset |

Behavior:

- `POSITION` defaults to `g_fx_count` (append), satisfying “if it exceeds the length, put it last”.
- `0` means before Gate; `2` means after Comp, etc.
- Add success: close the page, select the new pedal, mark the preset dirty, toast “EFFECT ADDED”.
- Add failure: stay on the page, toast the mapped error (`PACK NOT FOUND`, `NO MEMORY`, …).
- If the pack list is empty: `EFFECT` shows `NO RPK EFFECTS`, `ADD EFFECT` is non-mutable.
- In preview, pack creation returns `RESONA_ERR_UNSUPPORTED`: show `PREVIEW: PACKS UNAVAILABLE` and
  leave Add disabled. Built-in chain still works in preview.

### 8.3 RPK picker

New `picker_mode` in App state. Reuse `BOX_VIEW_PICKER` and its rows.

- Title: `RPK EFFECT`.
- Rows: one per installed pack; label is the player-facing name, value is `PACK`.
- Clicking a row returns to `BOX_VIEW_ADD` with that selection. It does **not** add immediately;
  the user still sets POSITION and presses ADD.
- Long press returns to ADD.
- On firmware with `entry_pack_id()`, every installed pack resolves to an ID and can be added.
  On older firmware, rows whose ID cannot be resolved are marked `ID ?` and Add is disabled.
- A corrupt entry is shown as `INVALID PACK` and cannot be added.
- A pack that is installed for another target still appears; Add reports the platform's
  `RESONA_ERR_PACK_TARGET`.

### 8.4 Save button placement

Main header, fourth item:

```text
[ PRESET 01  PATCH 1 ][ VOL ][ EQ ][ SAVE ]
```

- Enum: `MAIN_PRESET, MAIN_VOLUME, MAIN_GLOBAL, MAIN_SAVE, MAIN_EFFECT0`.
- `BOX_UI_MAIN_SAVE = 3`, `BOX_UI_MAIN_EFFECT0 = 4` in `renderer.h`.
- Shrink the preset panel to ~142 px, volume ~43 px, settings ~48 px, save ~62 px.
- Draw `SAVE` at scale 2 in the save panel; cyan when selected, yellow while saving/confirming.
- Show a small dot next to the preset index when `g_preset_dirty`.
- Encoder 1 click on SAVE calls `save_current_preset()`.
- Double-click anywhere still saves (factory behavior).
- The ADD page also has a SAVE PRESET row, so saving is available from the chain editor.

---

## 9. Built-ins, enable/disable, remove, reorder

### 9.1 Default chain

On first boot (no saved preset), create:

```c
Gate (variant 0) → Comp → AMP (model auto) → NAM (model auto) → Cab (model auto)
```

- Seed every parameter from `effect_param_info(i).def`.
- `AUTO_MODEL` lets the platform pick a compatible model. If no compatible model exists,
  `effect_create` fails; skip that engine, log it, and continue. The UI shows the remaining chain.
- This is the same metadata the factory App exposes through `program_chain`; no private DSP code
  is used.

### 9.2 Enable/disable

- Editor → focus `STATE` → click to edit → turn to on/off (existing factory interaction).
- Encoder 2 actions `GATE/COMP/RESONA/NAM/CAB` toggle the first matching engine in `g_fx`.
- Toggling calls `rebuild_graph()`; disabled effects are left out of the route list.
- The tile is dimmed when disabled, as in the factory renderer.

### 9.3 Remove added packs

- Built-ins are not removable; only `FX_KIND_PACK`.
- Recommended UI: the ADD EFFECT page’s `REMOVE EFFECT` row. While selected, turn cycles through
  the current RPK effects; click shows `REMOVE?` and a second click removes.
- Alternative: long press on an RPK pedal in reorder mode. Pick one; do not overload double-click
  (it saves).
- Remove must follow the transaction rule in §7.3.
- A missing-pack placeholder can be removed the same way.

### 9.4 Reorder

- Keep the factory gesture: long press on a pedal enters reorder mode; turn moves; click finishes.
- Works for built-ins and packs. On commit failure, restore the old order and toast.
- No “UPDATING CHAIN” job screen; `commit()` is effectively immediate.

---

## 10. Parameters, models and variants

### 10.1 Parameter cache

There is no `effect_param_get` for handles. Maintain `fx.values[]`:

- On creation: `param_info(i).def`.
- On edit: clamp to `[min,max]`, optionally snap to `step`, update cache, then
  `effect_param_set(handle, i, value)`.
- On load: create instance, then apply cached values in order; clamp to the new `param_count`.
- On model change: reapply cached values after recreate; extra values are dropped, missing values
  use defaults.

The editor and Encoder 2 popup read the cache, not the platform.

### 10.2 Formatting

Reuse the factory formatters. For built-ins:

- Gate: threshold/auto sensitivity and release in ms/dB.
- Comp: threshold, ratio, knee, attack, release, makeup.
- Resona/AMP: gain, bass, mid, treble, level, master, presence (count from `effect_info`).
- NAM: level, bass, mid, treble.
- Cab: low cut, high cut, level; `cab_level_tenths` uses cache value index 2.

For packs: `format_pack_value` with `param_info` flags (toggle/choice/stepped/unit).

### 10.3 Models

- `scan_models()` already reads AMP/NAM/IR entries; keep it.
- Model browser changes `fx.model` and follows §7.4.
- Display `effect_info.model` when it resolves; otherwise `AUTO`.
- Store `255` for auto in presets.

### 10.4 Gate variant

- `fx.variant` 0/1; store it.
- Changing it recreates the Gate, because variant is create-time only.
- Cached values are normalized 0..1; the same indices map to THRESHOLD/RELEASE vs
  SENSITIVITY/RELEASE. Document that switching variant reinterprets the values.

### 10.5 Encoder 2 mapping

- Replace `program_map_encoder` with App state `g_enc2_fx` / `g_enc2_param`.
- Long press on an editor parameter maps it; long press again clears.
- Persist the mapping in the settings region.
- Popup uses `build_editor_rows` from the cache.
- Preserve the existing Global EQ mapping behavior.

---

## 11. Presets and the SAVE button

### 11.1 Why App-owned slots

`effects_begin()` means platform preset loads/edits are refused. `program_submit(SAVE)` cannot be
used to capture an App graph. Therefore:

- Remove all `program_info`, `program_submit`, `program_job`, `program_edit`,
  `program_chain`, `preset_info`, `program_effect_*` calls from this App.
- Store chain slots in `app_store`.
- The platform’s active preset is irrelevant; do not show it.

### 11.2 Slot model

- `APP_PRESET_SLOTS = 4` (capacity-derived; see §12).
- Slot numbers shown as `01`..`04`; names are `PATCH 1`..`PATCH 4` by default, stored in the record.
- Main header shows the active slot and name; empty slots show `EMPTY`, no saved slot shows
  `INIT PRESET`.
- Encoder 1 on the preset header opens App preset browse:
  - turn selects a target slot, showing its name,
  - click loads it (rebuild graph) and sets it active,
  - long press/home cancels.
- No preview timer and no async job: loading is a synchronous graph rebuild.
- Loading a slot that references a missing pack creates a placeholder tile `MISSING RPK`; the rest
  of the chain still plays.
- Loading discards unsaved changes. Show `*` when dirty so this is visible. A confirm prompt on
  leaving a dirty preset is a follow-up, not required for v1.

### 11.3 Save behavior

`save_current_preset()`:

1. Serialize the active slot.
2. If the slot is empty, or the chain is not dirty, write directly.
3. If the slot is used and dirty, first click/enter shows `REPLACE`; second confirms.
4. On success: clear dirty, show `PRESET SAVED` overlay, toast.
5. On `RESONA_ERR_FULL` / storage error: toast `STORAGE FULL` / `SAVE FAILED`; do **not** show
   success.

The main SAVE button and the ADD page SAVE PRESET row call the same function. Double-click also
calls it.

### 11.4 Bypass and volume

- `g_bypass` is App-owned and stored in the preset/settings.
- On bypass, rebuild with `Guitar → Output` (plus USB/BT monitoring and capture).
- LED bypass flashing stays.
- Encoder 2 `ACTION_BYPASS` toggles `g_bypass` and rebuilds.
- Verify on device whether `RESONA_SETTING_BYPASS` also affects App graphs. If it does, prefer the
  platform setting and remove the route bypass. Until then, do not write the platform setting from
  this App.
- Volume, input gain and Global EQ remain platform settings; keep the factory pages and verify
  they apply to an App-owned graph.

---

## 12. App store schema and capacity

The App store is **4 KiB** (`app_store_size()`), power-safe per write. Partition it:

```text
offset 0                      64 bytes   settings
offset 64 + slot*SLOT_BYTES             preset slots
```

### 12.1 Settings record

```c
#define SETTINGS_MAGIC 0x33484352u /* 'RCH3' */
typedef struct {
    uint32_t magic;
    uint8_t  version;          /* 1 */
    uint8_t  active_slot;
    uint8_t  bypass;
    uint8_t  enc2_valid, enc2_fx, enc2_param;
    uint8_t  actions[2];
    uint8_t  reserved[5];
    uint32_t crc32;
} settings_record_t;           /* < 64 bytes */
```

### 12.2 Preset slot record

```c
#define SLOT_MAGIC 0x32484352u    /* 'RCH2' */
typedef struct {
    uint32_t magic;
    uint8_t  version;          /* 1 */
    uint8_t  count;
    uint8_t  bypass;
    uint8_t  reserved;
    char     name[16];
    uint32_t crc32;
    struct {
        uint8_t  kind;         /* FX_KIND_* */
        uint8_t  engine;
        uint8_t  variant;
        uint8_t  enabled;
        uint8_t  model;        /* 255 = auto */
        uint8_t  param_count;
        uint16_t q[MAX_PARAMS];/* value quantized in [min,max] */
        char     pack_id[61];
        uint32_t pack_crc32;
    } fx[MAX_FX];
} slot_record_t;
```

Size calculation:

- per fx: 6 + 32 + 61 + 4 = **103 bytes**
- 8 fx: 824
- header: 28
- slot: **852 bytes**
- 4 slots: 3,408
- settings: 64
- total: **3,472 bytes**, leaving ~624 bytes of the 4 KiB store.

If `app_store_size()` returns less than needed, derive:

```c
slots = min(APP_PRESET_SLOTS_MAX, (size - 64) / sizeof(slot_record_t));
```

and show only that many slots.

### 12.3 Serialization rules

- Quantize each parameter: `q = round((v - min) / (max - min) * 65535)`. On load:
  `v = min + q / 65535 * (max - min)`, then clamp/snap to `step`.
- Store the pack’s reverse-DNS ID and full-RPK CRC. Load with `pack(id, "", crc)`; if CRC fails,
  retry `pack(id, "", 0)` (accept the installed version) and toast “PACK UPDATED”. If that returns
  `RESONA_ERR_PACK_AMBIGUOUS`, keep a missing placeholder and ask the user to re-select the version;
  do not guess.
- Store the display name for the placeholder tile and the preset title.
- Validate magic, version and CRC32 on read. A bad record falls back to defaults and toasts
  “PRESET RESET” rather than booting into a broken graph.
- App store survives updates of the same App ID; the graph is runtime state and is reconstructed
  at boot.

---

## 13. UI plan

### 13.1 Views

| View | Purpose |
| --- | --- |
| `BOX_VIEW_MAIN` | Header (preset/volume/EQ/save), meter, pedal tiles, `+` tile |
| `BOX_VIEW_EDITOR` | Effect parameters, state, model/variant |
| `BOX_VIEW_SETTINGS` | Existing settings + Global EQ entry |
| `BOX_VIEW_GLOBAL_EQ` | Existing |
| `BOX_VIEW_ADD` | EFFECT / POSITION / ADD / REMOVE / SAVE PRESET |
| `BOX_VIEW_PICKER` | RPK list; mode is add-select or remove-select |

### 13.2 Gestures

| Gesture | Action |
| --- | --- |
| Encoder 1 turn | Move selection; in EDIT, change value |
| Encoder 1 click | Confirm/open/edit |
| Encoder 1 double click | Save preset (existing) |
| Encoder 1 long press | On a pedal: reorder; on ADD/PICKER: back; elsewhere: home |
| Encoder 2 turn | Mapped parameter / Global EQ |
| Encoder 2 press/long | Existing configurable actions, now App-owned |
| Encoder 2 long on a param | Map/clear mapping |

### 13.3 Main page layout

- Keep the meter strip y=8..18.
- Header y=32..59: preset, volume, EQ, SAVE (four selectable items).
- Tiles y=80..148; 5 visible; `+` tile at the end; dots if more.
- Reorder hint at y=162.

### 13.4 Renderer changes (`renderer.h` / `renderer.c`)

1. `BOX_UI_MAX_EFFECTS` 6 → 9.
2. Set `BOX_PRESET_COUNT` to the App's slot count (4) or add a separate `BOX_UI_PRESET_COUNT`.
   Add `BOX_UI_MAIN_SAVE = 3`, `BOX_UI_MAIN_EFFECT0 = 4`.
3. Add `bool preset_dirty` to `box_ui_render_state_t`.
4. Add `BOX_VIEW_ADD` to `box_view_t`.
5. `draw_effect_slot()`: plus glyph + `ADD`.
6. `render_main_controls()`: shrink panels, draw SAVE, dirty dot.
7. `render_main()`: replace hard-coded `3U` with `BOX_UI_MAIN_EFFECT0`.
8. `box_ui_render()`: `BOX_VIEW_ADD` uses `render_settings` + footer hint.
9. `draw_saved_overlay` / `preset_saved` continue to work for App saves.
10. No new font or asset changes required.

### 13.5 Empty and error states

- Empty chain: `EMPTY CHAIN` + `+` tile; audio dry.
- Missing pack: `MISSING RPK` tile, dimmed; removable.
- Fault/tripped: red corner marker, from `effect_info.fault`.
- Preview pack limitation: visible hint; no crash.

---

## 14. Installed RPK discovery — chosen platform API

### 14.1 The problem being removed

`resona_effect_source` for a pack needs a reverse-DNS **ID string**:

```c
h = fx.pack("org.example.warm-drive", "", crc32);
```

SDK 1.0.0 exposes only this for stored entries:

```c
typedef struct resona_entry_info {
    uint32_t id;          /* RESONA_ENTRY(kind,index) — a pool index, not the pack ID */
    uint32_t kind;
    uint32_t bytes;
    uint32_t reserved_area;
    uint8_t color[3];
    char name[24];        /* display or file name */
} resona_entry_info;
```

`name` is not guaranteed to be the reverse-DNS ID (the host fixture uses a file name;
`apps/synth_box` hard-codes its ID). The App therefore cannot map an installed entry to a
creatable pack ID in general.

**Decision: add `entry_pack_id()` to the platform and make the picker enumerate every installed
RPK.** The compiled catalog remains only as a fallback for firmware that predates the call.

### 14.2 API contract

Append the call to the **end** of `resona_platform` so existing field offsets do not move:

```c
/* Tail extension: reverse-DNS ID of an installed pack entry.
 *
 * entry: RESONA_ENTRY(RESONA_ENTRY_PACK, pool)
 * id:    output buffer, NUL-terminated on success
 * cap:   bytes available in id; must be at least strlen(id)+1
 *
 * Returns RESONA_OK, or:
 *   RESONA_ERR_ARG          not a pack entry, unknown entry, or cap too small
 *   RESONA_ERR_PACK_FORMAT  stored pack metadata is invalid
 *   RESONA_ERR_STORAGE      the entry could not be read
 *   RESONA_ERR_UNSUPPORTED  old firmware (pointer is NULL)
 *
 * Control-thread only. Bounded read; no DSP, allocation, mutation or pinning.
 */
int (*entry_pack_id)(uint32_t entry, char *id, uint32_t cap);
```

Rules for the implementation:

- Return the ID stored in the pack's metadata, not the display name or file name.
- Do not pin, load, activate or benchmark the pack.
- A corrupt pack returns `RESONA_ERR_PACK_FORMAT`; the app shows `INVALID PACK`.
- A pack for another target still returns its ID; `effect_create()` later reports
  `RESONA_ERR_PACK_TARGET`.
- Cap is expected to be `RESONA_EFFECT_NAME_BYTES + 1` (61), but the call must reject a too-small
  buffer rather than truncate a usable ID.

### 14.3 ABI and versioning

- **Keep `RESONA_PLATFORM_VERSION` at 1.** This is a tail extension, not a breaking change.
  `P->size` grows; old Apps compare against their smaller compiled `sizeof` and keep working.
- **Append after `effects_status`** in `resona_platform`. Never insert it in the middle.
- Apps check the tail before calling:

```c
static bool has_entry_pack_id(void)
{
    return P->entry_pack_id &&
           P->size >= offsetof(resona_platform, entry_pack_id) +
                      sizeof(P->entry_pack_id);
}
```

- New Apps built against the extended SDK can still run on old firmware if their `init` does not
  require the full new `sizeof(resona_platform)`. Box3 will check only the fields it uses and
  activate the fallback when the tail is absent.
- `effects.hpp` currently requires `p_->size == sizeof(resona_platform)`. Change it to the
  `offsetof`/tail check so an App using `Effects` can run on older firmware and only lose the new
  capability. (Box3 itself uses the C helper, but this keeps the SDK helper consistent.)
- Bump the **SDK** version to **1.1.0**. Add a capability flag to `sdk.json`, e.g.
  `"entry_pack_id": true`, and a CHANGELOG entry. The platform API number stays 1.
- Update the project pin explicitly:

```sh
resona-lab sdk install /path/to/resona-sdk-1.1.0
resona-lab sdk sync .
resona-lab sdk status . --json   # expect 1.1.0 and the new hash
```

`resona.sdk.lock` changes. Do not edit the cached SDK by hand; `install` imports the modified
source into the immutable cache, and `sync` points box3 at it.

### 14.4 SDK source changes

| File | Change |
| --- | --- |
| `include/resona/platform.h` | Append the `entry_pack_id` pointer; document the contract |
| `include/resona/effects.hpp` | Tail-size check instead of exact `sizeof` |
| `host/app_platform.c` | `SET(entry_pack_id, entry_pack_id);` |
| `host/program_model.inc` | Implement it for the demo pack and the Lab fixture |
| `sdk.json` | `"version": "1.1.0"`, capability flag |
| `CHANGELOG.md` | 1.1.0 entry: installed pack ID enumeration |
| `agent/docs/box-apps.md` | Storage section: use `entry_pack_id()` to enumerate packs |
| `agent/docs/apps.md` | Entry-list API list |
| `agent/docs/contracts.md` | Package selection / tail-extension note |
| `README.md` or docs index | Mention the new call where pack enumeration is described |
| `tests/` | Add a host test app that enumerates entries and asserts IDs |

Host fixture behavior:

- Demo pack pool 0 returns `org.resona.example.velvet-comb`.
- The Lab fixture returns the project effect's ID. If the host hook cannot supply one, use
  `org.resona.example.fixture` and document that preview pack creation is still unsupported.
- Corrupt/unknown entries return `RESONA_ERR_PACK_FORMAT` / `RESONA_ERR_ARG`.

### 14.5 Firmware changes (outside this SDK tree)

The platform firmware must implement the new pointer by reading the stored pack's metadata ID.
It is closed source, so this is a **release dependency**:

1. Add the field at the same tail offset as the SDK header.
2. Implement the bounded metadata read and error mapping above.
3. Keep `version = 1`, increase `size`.
4. Verify old Apps still boot (they only see a larger `size`).
5. Verify new Apps can feature-detect and run with the fallback on 1.0.0 firmware.

Until a firmware release contains it, the App's picker uses the fallback. The App must not claim
full enumeration on old firmware.

### 14.6 App implementation

```c
typedef struct {
    uint32_t entry;         /* RESONA_ENTRY(RESONA_ENTRY_PACK, pool) */
    char id[61];            /* resolved reverse-DNS ID, empty if unavailable */
    char label[24];         /* installed entry name, player-facing */
    uint8_t state;          /* OK, NO_ID, INVALID */
} pack_item_t;

static pack_item_t g_packs[32];
static uint8_t g_pack_count;

static void pack_catalog_refresh(void)
{
    g_pack_count = 0;
    int n = P->entry_count();

    for (int i = 0; i < n && g_pack_count < 32; ++i) {
        resona_entry_info en;
        if (P->entry_info((uint32_t)i, &en) != RESONA_OK ||
            en.kind != RESONA_ENTRY_PACK) {
            continue;
        }
        pack_item_t *it = &g_packs[g_pack_count++];
        memset(it, 0, sizeof(*it));
        it->entry = RESONA_ENTRY(RESONA_ENTRY_PACK, RESONA_ENTRY_INDEX(en.id));
        copy_entry_label(it->label, sizeof(it->label), en.name);

        if (has_entry_pack_id()) {
            int rc = P->entry_pack_id(it->entry, it->id, sizeof(it->id));
            it->state = rc == RESONA_OK ? PACK_OK :
                        rc == RESONA_ERR_PACK_FORMAT ? PACK_INVALID : PACK_NO_ID;
        } else {
            fallback_resolve_id(it); /* compiled catalog + name match */
        }
    }
    /* Sort by label for a stable picker; keep the platform entry index for identity. */
}
```

- The picker shows **every** entry returned by `entry_count/entry_info`.
- `PACK_OK` rows can be selected and added.
- `PACK_INVALID` rows show `INVALID PACK`; Add is disabled.
- `PACK_NO_ID` happens only on old firmware; show `ID ?` and explain that a firmware update is
  needed. This is the only path that uses the compiled catalog.
- On `RESONA_CHANGED_MODELS`, rebuild `g_packs`, refresh the picker if open, and try to restore
  missing chain effects.

### 14.7 Tests for the new API

Host:

- Enumerate two demo entries; assert pool 0 and fixture IDs.
- Pass a 1-byte buffer; expect `RESONA_ERR_ARG` and no partial ID.
- Pass a model entry; expect `RESONA_ERR_ARG`.
- Simulate a corrupt pack; expect `RESONA_ERR_PACK_FORMAT`.
- Build an App against the 1.1.0 header, run it against a 1.0.0-size mock platform; assert the
  tail check selects the fallback and does not read past `P->size`.
- Verify `effects.hpp` still works with a tail-sized platform.

Device:

- Install two different RPKs; both appear in the picker with distinct IDs.
- Add each at position 0 and at the end; audio starts.
- Remove one and reinstall it; `RESONA_CHANGED_MODELS` refreshes the list.
- Corrupt/unsupported pack is listed but not addable.
- Old firmware: App boots, shows `ID ?`/catalog fallback, chain still works.

### 14.8 Why not extend `resona_entry_info`

Adding `char pack_id[61]` to the struct would change its size and break every App compiled
against 1.0.0 that passes a `resona_entry_info` to `entry_info()`. The platform's `entry_info`
writes `sizeof(resona_entry_info)` bytes; an old App's smaller buffer would be overrun. A tail
function is the only safe additive change.

---

## 15. Events, timers, faults

- `RESONA_APP_EV_INPUT`: existing input path, adapted.
- `RESONA_APP_EV_TIMER`: one 500 ms timer polls `effect_info` for each live instance
  (enabled/fault/ticks) and `effects_status` for overall faults. Redraw only on change.
  No parameter writes from timers.
- `RESONA_APP_EV_AUDIO`: log `block_frames`; no graph rebuild. Block-size changes restart audio;
  re-read meters.
- `RESONA_APP_EV_CHANGED`:
  - `RESONA_CHANGED_MODELS`: `scan_models()` + `pack_catalog_refresh()`; try to re-create missing
    packs; if a live pack disappears, mark its slot missing and rebuild.
  - `RESONA_CHANGED_GLOBAL`: re-read volume/EQ.
  - `CHAIN`, `PRESET`, `PROGRAM_JOB`: remove; this App does not use platform presets.
- Faults: show the red tripped marker; do not silently remove a faulted effect. The platform may
  bypass it by its time guard.
- CPU overload: no admission benchmark at create; monitor status and show a marker. Toast
  “CHAIN TOO HEAVY” if a commit fails.

---

## 16. Constraints and gotchas

1. **No parameter getter for handles.** `effect_param_set/info` only. The cache is the source of
   truth and what gets persisted.
2. **No model/variant setter.** Destroy/recreate and reapply values; prefer create-new-before-
   destroy (see §7.4).
3. **No pack custom UI for handles.** `program_effect_screen_draw` addresses a preset effect
   index, not an App handle. Do not port `render_pack_screen`. Added packs get generic rows.
4. **No release of audio ownership.** Once `effects_begin` succeeds, presets are suspended for the
   App's lifetime. This App must own its preset UI.
5. **App store has no CRC.** Implement magic/version/CRC32 and bounds checks.
6. **Preview differs from device.** No DSP, no stored packs, no pack screens. `pack()` returns
   unsupported in preview; the UI must not crash.
7. **Params are in the effect's own units.** Built-ins are 0..1; packs may use real units with
   min/max/step. Keep value + metadata together.
8. **AMP `param_count` follows the model.** Always read `effect_info.param_count`; do not hard-code
   five or seven.
9. **Route validity:** no cycles, no duplicate edges, `Guitar` source channel 0 only, output
   channels 0/1, `Main` only to `Capture`.
10. **Destroy requires no live routes.** Commit the new graph first, then destroy the old handle.
11. **Stable name pointers.** `effect_pack_name[]` must point to `fx.name`, never to a transient
    `effect_info`.
12. **Framebuffer stride** must be 320 at init.
13. **`init` 2 s budget.** Creation is synchronous; measure. Defer if needed.
14. **No heap needed** for routes (static buffer). Keep `heap_bytes` at 0 unless device testing
    shows instance creation needs App heap; the SDK examples use 0.
15. **Parameter count can exceed `MAX_PARAMS`.** The renderer and store cap at 16. If a pack
    exposes more, show the first 16 and document that later values are not saved; or raise
    `BOX_UI_MAX_ROWS`/`MAX_PARAMS` and re-check the store budget.
16. **Pack versions can be ambiguous.** If a stored ID has several compatible installed versions
    and the stored CRC no longer matches, `pack(id, "", 0)` returns
    `RESONA_ERR_PACK_AMBIGUOUS`; do not silently pick one.

---

## 17. Phased milestones

| Phase | Deliverable | Acceptance |
| --- | --- | --- |
| **M0a** | SDK 1.1.0: `entry_pack_id()` tail field, host model, docs, capability flag, tests | Host test lists both fixture IDs; old-size mock selects fallback; `check_source` clean |
| **M0b** | Firmware implements the tail field (platform owner) | Device App enumerates every installed RPK; old Apps still boot |
| **M0c** | `resona-lab sdk install` + `sdk sync` for box3; pin 1.1.0 | `resona-lab sdk status . --json` shows 1.1.0 and the new hash |
| **M0** | Rename to `chain.c`, update manifest, remove `program_ui.inc`, builds/previews | `resona-lab app build .` passes; factory pages render |
| **M1** | `fx_t` model + C graph helper; 5 built-ins at defaults; no presets | Device plays Gate→Comp→AMP→NAM→Cab; A/B parity with factory |
| **M2** | UI bound to `g_fx`; parameter cache; editor; enable/disable; meters/settings/EQ | Knobs edit and survive page changes; each built-in can be disabled |
| **M3** | `+` tile, ADD page, ADD at position, transactional rebuild | Insert before/between/after; failure leaves old chain playing |
| **M4** | Installed-pack enumeration + picker; param rows; missing-pack handling; remove/reorder | Every installed RPK is listed by real ID; add works before/in/after; old firmware falls back |
| **M5** | App-store slots, SAVE button, boot restore | Save/reboot restores exact chain/params; storage-full handled |
| **M6** | Model/variant reload, Encoder 2 mapping, bypass, fault markers | Model change works; faults visible; bypass correct |
| **M7** | Polish: README, DEVELOPING, telemetry, limit tuning, license headers | No `program_*` references; docs accurate |

Suggested commit boundaries: M0a, M0b/M0c, M0, M1, M2, M3, M4, M5, M6, M7.
M0a can be developed and host-tested before the firmware arrives; M4 must feature-detect so the App
is testable on 1.0.0 firmware throughout.

---

## 18. Test matrix

### Host (preview)

- Build and preview all pages.
- Built-in chain creation, parameter edit, enable/disable.
- Add page: position clamping (`0`, middle, `>= count`), empty pack list.
- Host `entry_pack_id()`: both fixture IDs, short-buffer `ARG`, model-entry `ARG`, corrupt pack
  `PACK_FORMAT`.
- Picker lists both demo entries with their real IDs; fallback path on a 1.0.0-size mock.
- Pack add returns unsupported in preview; no crash; Add disabled.
- Save/load slots; corrupt record falls back; 4-slot capacity.
- Encoder mapping; Global EQ; settings.
- 200 ms callback budget; redraw only on change.
- `effects.hpp` still works with the tail-extended platform and with a 1.0.0-size mock.

### Device (required for audio/CPU)

- Factory-default parity: A/B against the real factory App.
- Install two different RPKs; both appear in the picker with distinct IDs.
- Add each RPK before Gate, between Comp/AMP, after Cab; verify audio.
- Add at position 0 and position > length.
- Install/remove a pack while the picker is open; `CHANGED_MODELS` refreshes the list.
- Old firmware with no `entry_pack_id`: App boots, uses catalog fallback, chain still works.
- Remove an added pack while playing; no stuck routes; destroy succeeds.
- Reorder while audio runs; no clicks beyond the commit.
- Disable each built-in; verify dry path and CPU.
- Model change (AMP/NAM/CAB) and Gate variant; parameter counts change.
- Save/reboot restore; storage full; power loss during save.
- Missing pack after slot restore; reinstall pack and reload.
- Block size 64/128/256 → `RESONA_APP_EV_AUDIO`.
- CPU overload → fault/tripped marker, no silent crash.
- USB/Bluetooth monitoring and USB capture behavior.
- Bypass: App route vs `RESONA_SETTING_BYPASS`.
- Long soak: edits, commits, reboots; `resona-lab app effects` telemetry.

### Failure injection

- Force `effects_graph_set` failure by exceeding `MAX_ROUTES` in a debug build.
- Force `effect_create` failure by requesting a missing pack ID.
- Force store write failure by using an invalid slot/offset in a test hook.

---

## 19. Open questions to settle on hardware / with the platform owner

1. **Firmware timing:** which firmware release ships `entry_pack_id()`? The App is usable without
   it via fallback, but full enumeration needs the release in §14.5.
2. **Tail layout:** confirm the field is appended after `effects_status` and that `P->size` grows
   without changing `RESONA_PLATFORM_VERSION`. This preserves old Apps.
3. Does `RESONA_SETTING_VOLUME`, `INPUT_GAIN`, `BYPASS` and Global EQ apply to an App-owned graph?
4. Is `effect_enable(handle, 0)` a dry pass-through or silence inside a graph? (The plan avoids
   relying on it.)
5. Does `effect_info.model` report the resolved model under `AUTO`?
6. What is the practical instance budget for AMP/NAM/CAB plus packs? Is 8 total realistic?
7. Does the App store survive App reinstall/update? (Docs say same App ID, but verify.)
8. Is USB/BT direct-to-Output plus `Main → Capture` the correct factory-compatible routing?
9. Can a future API expose a handle-based pack UI screen? (Not required for v1.)

---

## 20. File-by-file change checklist

### SDK 1.1.0

- [ ] Append `entry_pack_id` after `effects_status` in `include/resona/platform.h`.
- [ ] Document its contract next to the storage/entry calls.
- [ ] Change `include/resona/effects.hpp` to a tail-size check.
- [ ] Add `entry_pack_id` to `host/app_platform.c`.
- [ ] Implement demo/fixture IDs in `host/program_model.inc`.
- [ ] Bump `sdk.json` to `1.1.0` and add the capability flag.
- [ ] Add the 1.1.0 CHANGELOG entry.
- [ ] Update `agent/docs/box-apps.md`, `agent/docs/apps.md`, `agent/docs/contracts.md`.
- [ ] Add the host enumeration test; run `tools/check_source.py`.
- [ ] `resona-lab sdk install` and `resona-lab sdk sync .` for box3.

### `src/chain.c` (from `factory.c`)

- [ ] Replace the header comment with the chain/App-store description.
- [ ] Remove `#include "program_ui.inc"`.
- [ ] Replace `MAX_EFFECTS RESONA_CHAIN_MAX` with `MAX_FX`.
- [ ] Add `MAIN_SAVE`, shift `MAIN_EFFECT0` to 4.
- [ ] Replace chain accessors with `g_fx[]`.
- [ ] Replace `program_*` sync with `refresh_chain()` / `effect_info`.
- [ ] Replace parameter getters with cache.
- [ ] Replace toggle with rebuild.
- [ ] Replace reorder job with array move + rebuild.
- [ ] Add ADD page and picker mode.
- [ ] `pack_catalog_refresh()` uses `entry_pack_id()` with feature detection and fallback.
- [ ] Add add/remove transactions.
- [ ] Add App preset save/load.
- [ ] Add bypass route.
- [ ] Remove pack screen and program job screens.
- [ ] Adapt settings/EQ/volume/LED/input.

### `src/chain_graph.c` / `.h`

- [ ] `fx_t`, `g_fx[]`, `g_fx_count`.
- [ ] `graph_clear`, `graph_connect`, `graph_commit`.
- [ ] `fx_create_factory`, `fx_create_pack`.
- [ ] `fx_insert`, `fx_remove`, `fx_move`.
- [ ] `fx_seed_values`, `fx_apply_values`.
- [ ] `rebuild_graph`.
- [ ] Model/variant recreate helper.

### `src/chain_store.c` / `.h`

- [ ] CRC32.
- [ ] `store_load`, `store_save_settings`, `store_save_slot`, `store_load_slot`.
- [ ] Capacity calculation.
- [ ] Corruption fallback.

### `src/renderer.h` / `src/renderer.c`

- [ ] `BOX_UI_MAX_EFFECTS 9`.
- [ ] `BOX_UI_MAIN_SAVE`, `BOX_UI_MAIN_EFFECT0`.
- [ ] `BOX_VIEW_ADD`.
- [ ] `preset_dirty`.
- [ ] Plus glyph / ADD label.
- [ ] Header SAVE button and layout.
- [ ] Replace hard-coded main item 3.
- [ ] ADD page footer.

### `resona.project.json`

- [ ] Sources list.
- [ ] Version `0.2.0`.
- [ ] Description.

### `README.md`

- [ ] Public “How to use it” with the `+` flow and SAVE button.
- [ ] Controls section.
- [ ] Changes entry for `0.2.0`.
- [ ] Cover image if available (`images/cover.png`).

### `DEVELOPING.md`

- [ ] Architecture: App-owned graph, `entry_pack_id()` enumeration and fallback, store schema.

---

## 21. Definition of done

- The App boots into Gate → Comp → AMP → NAM → Cab, all enabled, and plays.
- Each built-in can be disabled and re-enabled without rebooting.
- The `+` tile opens ADD EFFECT; the picker lists every installed RPK by its real ID, the user can
  set any position from 0 to the end, press ADD, and hear the new chain.
- On old firmware without `entry_pack_id()`, the App still boots, shows the catalog fallback and
  never reads past `P->size`.
- A failed add/rebuild leaves the previous chain playing and shows a clear toast.
- SAVE and SAVE PRESET write the current chain and parameters; reboot restores them.
- Missing packs produce a removable placeholder, not a crash.
- No `program_*` / preset-job code remains in the App.
- `README.md` describes exactly what the App does, including the pack-ID limitation.
