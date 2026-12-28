# Accelerad Next

**0.4.1-preview · Unofficial research preview · Windows x64 · NVIDIA OptiX 9.1**

[中文说明](README_zh.md) · [Build and test](#build-on-windows) · [Scope and limitations](#scope-and-limitations) · [Upstream credits](docs/PROVENANCE.md)

Accelerad Next adapts selected [Accelerad](https://github.com/nljones/Accelerad) 0.8 alpha sources to a modern NVIDIA ray-tracing pipeline. It renders HDR images and evaluates rays and daylight coefficients. A native Windows viewer is included. This independent project has no official affiliation with the upstream developers or NVIDIA.

![The synthetic reading studio, rendered by Accelerad Next with a west-facing window, direct sunlight and three ambient bounces](docs/studio.png)

The included `examples/studio.rif` opens this scene. `Render-Example.cmd` renders the scene and creates a display preview. The full linear RGBE output is stored separately.

## Changes in 0.4.1

Fixed-seed ambient clustering now uses bounded 64-bit integer sums to remove dependence on the order in which GPU threads add floating-point values. The render suite compares decoded studio pixels across two processes. The test directories use ASCII names for Windows installations with different code pages. Use the executable and PTX modules from the same build.

## What has been tested

On one GeForce RTX 5060 Laptop GPU with driver 596.21, the preview ran the bundled radiance, irradiance, contribution, sky matrix, surface matrix and HDR checks. The checks inspect completed GPU work and image contents. Startup diagnostics alone cannot establish that a GPU will render successfully.

This is a source distribution. The portable build runs without another installation of Accelerad or Radiance. Building requires MSVC, the NVIDIA development files and Python. The runtime needs a compatible NVIDIA GPU and driver with working CUDA and OptiX support. Compatibility with other GPUs, drivers and scenes needs testing. No universal speedup or photometric accuracy is claimed.

## Build on Windows

Use a short, writable path. Download the source archive from the **Code** menu or clone the repository using a recent Git client.

1. Install Visual Studio 2022 Build Tools with x64 C++ tools and a Windows SDK, plus 64-bit Python 3.11 or newer.
2. Install the [CUDA 12.9 Toolkit](https://developer.nvidia.com/cuda-toolkit-archive) including NVRTC. Obtain [OptiX headers](https://github.com/NVIDIA/optix-dev) for **9.1**, with `OPTIX_VERSION` equal to `90100`. Use the relevant NVIDIA terms for the development files.
3. In PowerShell at the source root, adjust the three paths below to your installation. These assignments apply to the current PowerShell session.

```powershell
$env:OPTIX_INCLUDE = 'C:\SDK\OptiX-9.1\include'
$env:CUDA_INCLUDE = 'C:\Program Files\NVIDIA GPU Computing Toolkit\CUDA\v12.9\include'
$env:NVRTC_BIN = 'C:\Program Files\NVIDIA GPU Computing Toolkit\CUDA\v12.9\bin'
python -B -X utf8 tools/build.py --install
```

The Python entry point reads the component lists in `CMakeLists.txt`, compiles host tools with MSVC, and compiles two PTX modules with NVRTC. It can auto-detect standard MSVC locations. If necessary, set `VCVARS64` to the full path of `vcvars64.bat`. Keep the entire `release\AcceleradNext` folder together. The examples, notices and support files are part of the build. Do not copy individual executables into an older installation.

## First render

From the source root, after a successful build, run the following commands in PowerShell.

```powershell
cd .\release\AcceleradNext
.\Check-GPU.cmd --quiet
.\Render-Example.cmd --quiet
```

The first command prepares every visible GPU without tracing. The second renders one 960 × 540 studio image with a single GPU. A first run in a new folder or after a driver change may spend time compiling GPU code. Look under `results\studio-…` for `studio.hdr`, `preview.bmp` and `gpu.log`. The final `gpu-summary` should report 518400 completed samples, matching the submitted count. Check the exit code as well.

To explore interactively, open `Start.cmd`, then press **F5**. The viewer has a Chinese interface. Drag with the left mouse button to rotate, right-drag to pan and use the wheel to zoom. **Home** resets the view. **F** selects false colour. **0** restores automatic exposure. The viewer favours responsive previews and uses lower sampling defaults than the batch example.

### Command line

Run from the portable folder in **cmd.exe**. Use binary-safe redirection for octrees and HDR images. Choose unused output filenames.

```bat
bin\oconv.exe -f examples\studio.rad examples\daylight.rad > demo.oct
bin\accelerad_rtrace.exe --inspect demo.oct
bin\accelerad_rpict.exe --device 0 -g+ -gv 1 -vp 3.77 .32 1.50 -vd -1.88 2.43 -.29 -vu 0 0 1 -vh 78 -vv 49 -pa 0 -x 640 -y 360 -ab 2 -ad 256 -aa .1 -ps 1 demo.oct > demo.hdr
bin\ra_bmp.exe -e auto demo.hdr demo.bmp
```

| Program | Use |
| --- | --- |
| `accelerad_gpu` | List devices, load PTX and check acceleration structures |
| `accelerad_rtrace` | Trace ray batches, sample radiance or irradiance |
| `accelerad_rpict` | Render perspective, fisheye and other supported views to RGBE |
| `accelerad_rcontrib` | Accumulate modifier contributions and direction bins |
| `accelerad_rfluxmtx` | Build matrices using a sender or standard input and a receiver |
| `AcceleradRT` | Open a scene or HDR and control a GPU image worker |

Use `--help` on the command-line front ends. `--inspect` translates a scene on the host. `--prepare` also uploads it and prepares acceleration structures. Both paths block ray launches. Use `-g+` for GPU rendering or `-g-` to request the legacy host path where supported. The GPU path does not silently retry a failing launch on the CPU.

## Verification and packaging

Run these commands in the **source root**. They use the Python standard library and bundled tools.

```powershell
python -B -X utf8 tools/check.py --host-only
python -B -X utf8 tools/check.py
python -B -X utf8 tools/render_check.py --device 0
python -B -X utf8 tools/viewcheck.py
python -B -X utf8 tools/package.py
python -B -X utf8 tools/package.py --source
python -B -X utf8 tools/rebuild_check.py --render
```

The structural checks verify imports, application startup, scene translation and failure handling without launching rays. The render suite compares a uniform sky, diffuse reflection and irradiance against known targets, checks two matrix workflows, decodes HDR output and exercises the trace-depth guard. The rebuild test extracts the source bundle to a temporary directory, builds it and checks the new package. Output reports go to `out`. Package hashes are written beside the ZIP files. See [testing notes](docs/TESTING.md) for interpretation.

## Scope and limitations

- One GPU per process. Select it with `--device N` or `ACCELERAD_DEVICE`. The default PTX target is compute 7.5. The architecture check is only a lower bound. Run both GPU preparation and the render suite on each target machine.
- The ray-tracing pipeline uses a bounded nesting depth of 12 by default. `--trace-depth N` accepts 1–31. This differs from the diffuse bounce count `-ab` and reflection limit `-lr`. Excessive stack requirements can prevent a launch even after successful preparation. A trace-depth failure must be investigated before using the image.
- GPU sampling, ambient interpolation and direct-light selection differ from the host renderer. Cached secondary misses use one cosine-weighted continuation where eligible. Noise, edge leakage and spatial bias remain possible. Validate the actual views and lighting conditions before using quantitative results.
- Geometry preparation, file handling, photon generation and supporting tools still use the CPU. Complex materials, media, photon maps, composite patterns, third-party CAL expressions and cross-version binary files have limited validation. Some options and legacy workflows are unavailable. The original Qt UI, distributed rendering, VCA and a dedicated DAYSIM build are outside this preview.
- Only open trusted inputs. Scene descriptions may refer to local assets and invoke bundled generators. The RIF reader recognises a subset of data and view declarations. It does not run a full project scheduler. Keep assets accessible and use `oconv -f` when possible.
- Use matching executables and `engine.ptx` / `ambient.ptx`. An installation-local `cache` can be regenerated after closing the program. For older Windows file interfaces, use short paths representable in the active code page.

## Licensing and acknowledgements

The [MIT grant](LICENSE) covers original contributions where stated. Retain the upstream [Radiance license](License.txt), [component notices](notices/) and original source headers. The [provenance notes](docs/PROVENANCE.md) identify the source snapshot and redistribution boundaries.

This product includes Radiance software (http://radsite.lbl.gov/) developed by the Lawrence Berkeley National Laboratory (http://www.lbl.gov/).

Hilbert Curve implementation copyright 1998, Rice University
