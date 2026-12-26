# Controller cleanup notes

Notes for future cleanup work in `controller/`. Everything here is optional:
the controller is fully functional as-is.

## Store backup/restore: removed from the UI, kept in the shared layer

The mobile Device Manager's **Batch Import/Export Effect IDs**, **Backup your
data** and **Restore your data** sections were removed from
`controller/mobile/index.html`, together with their handlers and helpers in
`controller/mobile/main.js` (`mgrExportIds`, `mgrImportIds`, `mgrImportFile`,
`mgrBackup`, `mgrImport`, `parseEffectIdsJson`, `downloadBackup`) and the
unused `#managerSection h4` / `textarea` rules in
`controller/mobile/styles.css`.

The underlying store-transfer primitives were deliberately kept in the shared
protocol layer for now, because it mirrors `editor/index.html`'s
`Client`/`FakeBox` and makes future protocol syncing simpler:

- `controller/shared/rbox95-protocol.js`
- `controller/shared/rbox95-demo.js`

Nothing in `controller/` uses them anymore (the web interface uses the older
CC layer in `shared/protocol.js`/`state.js`/`device.js`, and the editor is a
separate standalone file with its own copy).

## What could be deleted later

Line numbers are current hints only; match on the identifiers.

### `controller/shared/rbox95-protocol.js`

| Item | Where |
| --- | --- |
| `GET_STORE_PAGE: 0x17, SET_STORE_PAGE: 0x18, RELOAD_STORE: 0x19` in `CMD` | ~line 18 |
| `export const STORE_PAGE = 64` | ~line 35 |
| `export function bytesToHex(b)` | ~line 59 |
| `export function hexToBytes(s)` | ~line 65 |
| `async getStorePage(off, count)` | ~line 379 |
| `async setStorePage(off, bytes)` | ~line 388 |
| `async reloadStore()` | ~line 393 |

`bytesToHex`/`hexToBytes` are only used by the store methods, so they go with
them. Keep the saved-effect-ID methods (`getCatalog`, `addCatalog`,
`delCatalog`) - the Device Manager still uses those.

### `controller/shared/rbox95-demo.js`

| Item | Where |
| --- | --- |
| `this.demoStore = new Uint8Array(4096);` + its fill loop | ~lines 89-90 |
| `case CMD.GET_STORE_PAGE:` | ~line 485 |
| `case CMD.SET_STORE_PAGE:` | ~line 494 |
| `case CMD.RELOAD_STORE:` | ~line 505 |

## Consequences

- No functional change: the commands (`0x17`-`0x19`) stay in the Box app
  (`src/chain.c`); the controller merely loses the ability to call them.
- The shared module stops being a complete mirror of the editor's client and
  fake Box. Re-adding backup/restore later means copying it back from
  `editor/index.html` (its Manager section).
- The bundle gets slightly smaller; no other interface is affected.

## How to verify after deleting

1. `grep -rn "getStorePage\|setStorePage\|reloadStore\|demoStore\|STORE_PAGE\|bytesToHex\|hexToBytes" controller/` - should only hit the editor if you widen the search.
2. Syntax check: `node --experimental-default-type=module --check controller/shared/rbox95-protocol.js` (same for `rbox95-demo.js`).
3. Open `controller/mobile/index.html?demo=1` in a browser: it should connect, show the chain, and the Device Manager should still list and delete saved effect IDs.
