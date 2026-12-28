# How to check a build

Run from the checkout root with a complete install at `release/AcceleradNext`. All test scripts use the Python standard library. The GPU suite needs a visible NVIDIA device. A single successful test run covers only the selected machine, driver, settings and inputs.

| Command | Evidence |
| --- | --- |
| `python tools/check.py --host-only` | Host binaries, library files, option parsing and scene translation. No GPU needed for these checks. |
| `python tools/check.py` | Also prepares the two PTX modules, acceleration structures and test scenes. Requires all visible devices to pass the all-device check. Renderer and analysis launches stay locked. |
| `python tools/render_check.py --device 0` | Checks actual device work, output sizes and physical targets. Writes `out/render.json`. |
| `python tools/viewcheck.py` | Starts the viewer in hidden check mode and tests its worker handshake. Does not exercise interactive input or render an image. |
| `python tools/rebuild_check.py --render` | Unpacks the locally packaged source in a clean folder and builds, packages and tests it. Run both package commands in the README first. |

To test a local portable ZIP produced by `tools/package.py`, add `--root release/AcceleradNext-0.4.1-preview-win64.zip` to `check.py`, `render_check.py` or `viewcheck.py`. Archive checks use the included digest list. Only run trusted packages.

## Interpreting the render suite

The fixture has a uniform upper hemisphere with unit radiance in each channel and a diffuse ground plane with reflectance (0.50, 0.40, 0.25). The origin is one metre above the plane. Direct sky radiance should be 1. A downward ray with one bounce should return the reflectance in each channel. The upward-facing cosine-weighted integral should equal π. These tests use radiometric channel values, without a photometric conversion factor.

The contribution test evaluates the same rays against a sky modifier. The pass-through matrix has 145 directional bins per ray and must sum to the expected channel values. The separate surface test samples two parallel unit squares at 2.2 m separation. Its broad tolerance detects missing or inverted transport and allows sampling variation.

The HDR tests check header, pixel count, finite nonnegative decoded values, selected sky and floor pixels and two cached studio renders from separate processes. With the same seed and device, both studio images should decode to the same RGB values. Timestamps in the file headers can differ. The same scene is also translated across the origin to exercise negative coordinates. A whole-frame channel-sum ratio between 0.9 and 1.1 is a coarse smoke test for that translation. This test does not imply identical results across devices, drivers or builds. The depth test intentionally requests too few nested traces. The check fails if the renderer reports success or silently accepts a truncated ray.

## Ambient clustering

Version 0.4.1 uses a power-of-two position scale from the largest absolute seed coordinate. Each coordinate is rounded to an integer with magnitude at most 2^40. The sample count is at most 2^20, and the normal bound is below 2 per component. The largest possible component sum is below 2^61 in magnitude. The GPU uses 64-bit unsigned atomic addition and interprets the final value as a signed sum. Dividing by the scale and count recovers the centroid. The saved seed for each cluster is an actual sample, with ties broken by index. This fixes one source of run-to-run changes in the cache. Scene coordinates must still fit the precision of the single-precision geometry representation.

## Troubleshooting

1. Run `bin\accelerad_gpu.exe --devices` in the portable directory. Record the card name, compute capability and driver. On a multi-GPU computer select the intended ordinal explicitly.
2. Run `bin\accelerad_gpu.exe --device 0 --check` and check the stage of any failure. Replace a mismatched PTX pair by rebuilding the complete folder.
3. Run the render suite or `Render-Example.cmd`. A `gpu-ready` line alone only proves preparation. A successful final `gpu-summary` reports completed work and at least one OptiX launch. A summary can also be emitted during failure, so always check the exit code.
4. When reporting an issue, include a minimal synthetic input, exact command, version, device name, driver, dimensions and relevant diagnostic lines. Remove personal paths and proprietary inputs.

For performance comparisons, report the cold start separately from subsequent runs. Record all sampling flags, image dimensions, CPU parallelism and whether the time includes scene preparation. Different algorithms can produce similar integrated values and different pixel distributions. Compare both images and task-specific metrics before drawing conclusions.
