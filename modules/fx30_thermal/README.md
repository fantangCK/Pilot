# FX30 Thermal (experimental, ILME-FX30 6.01 only)

This optional module needs a compatible FX30 Menu UI registry. It is **not** in the default load list. It does not add the native Always Off option, change thermal limits, write a persistent policy or start a background worker.

- **CMOS Temperature** reads the imager on demand. It cross-checks the half-degree reading against the NTC estimate, and replaces a stale value with an error on read failure. This is not enclosure temperature.
- **Still Fan** requests additional cooling only in Still mode while idle and without a heat alert. Off requests the current Sony policy, not forced fan shutdown. The last confirmed controller level is **not RPM**. A camera event can supersede it. A timeout is not proof that the state changed.

The UPM build ID is checked before registration. Fan requests also require matching controller signatures. No commands are replayed after a mode change, suspend or restart. Return to Still mode and select Off before unloading. To remove the module, restore the previous module list with the camera off and cold-start normally.

## Offline checks and build

```sh
bash modules/fx30_thermal/build.sh --test
PILOT_FX30_SYSROOT=/path/to/fx30-6.01-rootfs bash modules/fx30_thermal/build.sh
```

Output: `build/pilot_fx30_thermal.so`. The host fixtures use mock messages; no camera files are required for tests. No firmware or binaries are included.

## Evidence and provenance

Ported from the `fan` and `checks` modules of `fx30-fw-search/pilot` for [Pilot](https://github.com/Himpq/Pilot). The FX30 6.01 UPM and libfan behavior was checked in that project. Its earlier modules observed CMOS 46.0 → 46.5 °C and controller levels 0 → 7 → 0; physical fan startup was confirmed with Sony Auto in Still mode. These observations apply to the original implementations, **not** to this repackaged build. The combined module has only been tested offline. Other policies, bursts, recording transitions, sleep and cold-start behavior have not been verified on hardware.

The NTC table is adapted from Himpq's MIT-licensed [Pilot Canvas](../pilot_canvas/canvas_cp_sensors.c); see [LICENSE.ntc](LICENSE.ntc). Other code follows the repository license.
