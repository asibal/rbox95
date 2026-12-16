# Editor protocol probe (wxprobe)

A small macOS Swift/CoreMIDI client for rbox95's own web-editor SysEx
protocol (`F0 7D 42 33 ...`, implemented by `wx_handle` in `src/chain.c` and
mirrored by `editor/index.html`). Use it to test Box-side behaviour over USB
MIDI from a shell, without a browser. The `resona-lab presets` commands do
**not** reach this protocol — they talk to the platform preset bank, which is
suspended while rbox95 owns the audio graph.

## Build

```sh
swiftc -O -o /tmp/wxprobe tools/editor-protocol-probe/main.swift
```

## Use

```sh
/tmp/wxprobe info          # read-only: hello, chain, presets, add-catalog
/tmp/wxprobe load 11       # PATCH 12 (slots are 0-based), then print chain
/tmp/wxprobe add 3 4       # add catalog entry 3 at position 4, poll faults
/tmp/wxprobe addq 8 6      # add once, print chain (status 4 = NO_MEM, 6 = FULL)
/tmp/wxprobe remove 1
/tmp/wxprobe cpu            # last device-recorded CPU % + cpu_max flag (read-only)
/tmp/wxprobe poll 12        # watch fault flags appear/disappear
```

Reply `STATUS` values: `0` OK, `1` ARG, `2` CONFIRM, `3` FAILED,
`4` NO_MEM, `5` CPU, `6` FULL.

## Safety

- `info`/`poll` are read-only. Everything else mutates the **live** chain.
- The probe never saves a preset. Loading a stored slot again restores its
  stored chain; record the originally active slot/dirty state from `info`
  first and switch back when done.
- Pack indexes are the `GET_PACKS` catalog indexes (five factory engines
  first). Add positions must be `<=` the current effect count.
- CPU-overload faults latch a few hundred ms **after** a successful add, so
  use `add`/`poll` (250 ms polling) rather than judging from the immediate
  reply or the first chain read.

See the "Testing the editor protocol directly (CoreMIDI probe)" section of
the project `AGENTS.md` for the CoreMIDI implementation details.
