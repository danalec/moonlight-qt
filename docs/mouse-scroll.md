# Mouse wheel scroll scaling

By default, Moonlight forwards raw mouse wheel notches (`WHEEL_DELTA = 120` per click) to the host without reading the client OS scroll lines setting. When the client and host use different Windows *"Lines to scroll at a time"* values (for example `18` on the client vs the Windows default of `3` on the host), scrolling during a stream moves a different number of lines than on the local desktop.

## How scaling works

| Mode | Stored value (`mousescrollspeed`) | Behaviour |
|---|---|---|
| `Match system setting (Auto)` | `0` (default) | On Windows, queries `SPI_GETWHEELSCROLLLINES` (vertical) and `SPI_GETWHEELSCROLLCHARS` (horizontal) and divides by `3.0` (the Windows default). Refreshes when the stream starts and whenever the stream window regains focus. Falls back to `1.0x` if `0`, `WHEEL_PAGESCROLL`, or on non-Windows platforms. |
| `100% (Host default)` | `100` | Sends raw wheel deltas (`1.0x`, upstream behaviour). |
| Custom percentage (`25%`–`1000%`) | `25`..`1000` | Multiplies wheel deltas by `value / 100.0` (e.g., `600%` sends `6.0x`). |

### Precision and chunking

- Scaled floating-point deltas are rounded with `std::lround` and any fractional remainder is carried over per axis (`X` and `Y`) so high-resolution mice and trackpads do not lose small deltas.
- The per-axis remainder is cleared when scroll direction reverses, focus is lost, or mouse capture is released.
- Large scaled deltas are split into `[-32767, 32767]` (`SHRT_MAX`) chunks to avoid signed 16-bit overflow.

## Setting & CLI

- **UI**: `Settings → Input → Mouse scroll speed`
- **CLI**: `moonlight stream <host> <app> --mouse-scroll-speed <auto|25..1000>`

## Troubleshooting

| Symptom | Cause | Fix |
|---|---|---|
| Scrolling is much faster than expected on `Auto` | Both the client and the host have `WheelScrollLines` set above `3`, multiplying both sides. | Choose `100% (Host default)` in `Settings → Input → Mouse scroll speed` (or reset `WheelScrollLines` to `3` on the host). |
| Scrolling matches the host (`3` lines) instead of Windows `One screen at a time` | Windows `WHEEL_PAGESCROLL` mode is active, which falls back to `1.0x`. | Pick a manual percentage (e.g., `600%`–`1000%`) or set a numeric line count in Windows Mouse Settings. |
