# FX30 6.01 metering-grid replay

```sh
mkdir -p build
cc -std=c11 -O2 -Wall -Wextra -Werror modules/pilot_canvas/tests/fx30/test_opd_scope.c -o build/test_fx30_opd
build/test_fx30_opd
```

Host-only reference for a future FX30 Canvas backend, ported from the `fx30-fw-search/pilot` Monitor implementation. The previous Monitor 0.4 integration was observed on the camera in live view. This fixture tests the calculation and rasterization separately; it **does not** register an LCD layer, read camera memory, enable a new target or establish live refresh performance.

A stable FX30 sample contains 44 × 30 cells, eight bytes per cell. In each row the first 44 pairs are R/G1 and the second 44 are G2/B (little-endian). Ignore the producer trailer before passing the exact payload length. The source is a metering grid, not LCD pixels. The replay uses fixed gain, not camera white balance.

The synthetic fixtures cover a signed pedestal, dark/bright changes, Rec.709 and S-Log3 curves, and 336 × 180 RGBA4444 Luma, Parade, Wave and histogram panels. They also check bounds and the historical 44 × 32 and 48 × 26 layouts. No captured frames are shipped.

The curves and metering calculations are based on [Pilot Canvas](../../canvas_cp_sensors.c) at `827b900`, by Himpq and Pilot contributors ([MIT](../../LICENSE)).
