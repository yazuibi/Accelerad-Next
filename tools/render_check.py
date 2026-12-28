"""End-to-end GPU checks. Requires a compatible NVIDIA GPU and driver.

Run from a source checkout after building, or pass --root path/to/portable.zip.
No third-party Python modules, external renderer or private test scenes required.
"""
import argparse
import json
import math
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path

from archive_io import unpack
from imports import BASE, clean_env

RAYS = b"0 0 1 0 0 1\n0 0 1 0 0 -1\n"
FLOOR = """void plastic diffuse
0
0
5 .50 .40 .25 0 0

diffuse polygon floor
0
0
12 -10 -10 0  10 -10 0  10 10 0  -10 10 0
"""


def require(condition, reason):
    if not condition:
        raise RuntimeError(reason)


def close(values, expected, tolerance=1e-4):
    require(len(values) == len(expected), f"Unexpected value count {len(values)}")
    for i, (v, target) in enumerate(zip(values, expected)):
        require(math.isfinite(v) and abs(v - target) <= tolerance,
                f"Value {i} was {v}, expected {target} +/- {tolerance}")


def run(root, work, device, timeout):
    env = clean_env()
    programs = root / "bin"
    checks = {}
    report = {"device": device, "checks": checks}
    gpu = ["-g+", "--device", str(device), "-gv", "1"]

    def command(name, args, data=b"", failure=False):
        p = subprocess.run([programs / (name + ".exe"), *args], cwd=work, env=env,
                           input=data, capture_output=True, timeout=timeout)
        if failure:
            require(0 < p.returncode < 128, f"{name} did not fail cleanly")
        else:
            require(p.returncode == 0, f"{name} returned {p.returncode}\n{p.stderr[-1400:]!r}")
        return p

    def render(name, program, args, count, data=b"", cached=False):
        result = command("accelerad_" + program, [*gpu, *args], data)
        details = [json.loads(line) for line in result.stderr.splitlines() if line.startswith(b"{")]
        ready = next((d for d in details if d.get("stage") == "gpu-ready"), {})
        end = next((d for d in details if d.get("stage") == "gpu-summary"), {})
        require(ready and ready["locked"] == 0 and ready["skipped"] == 0, f"{name} scene not ready")
        require(end and end["device"] == device and end["ray_launches"] > 0 and
                end["completed"] == end["submitted"] == count, f"{name} incomplete GPU launch: {end}")
        require(not cached or (ready["cache"] and end["analysis_launches"] > 0),
                f"{name} missed ambient prepass")
        if "gpu" not in report:
            report["gpu"] = next(d for d in details if "sm" in d and "name" in d)
        checks[name] = end
        return result.stdout

    def numbers(b):
        data = [float(x) for x in b.split()]
        require(all(map(math.isfinite, data)), "Nonfinite number in renderer output")
        return data

    def freeze(stem, *files):
        scene = stem + ".oct"
        raw = command("oconv", ["-f", *files]).stdout
        require(raw, "Empty octree")
        (work / scene).write_bytes(raw)
        return scene

    def hdr(stem, raw, width, height):
        name = stem + ".hdr"
        require(b"FORMAT=32-bit_rle_rgbe" in raw[:4096] and
                f"-Y {height} +X {width}\n".encode() in raw[:4096], f"Invalid {name} header")
        (work / name).write_bytes(raw)
        binary = command("pvalue", ["-h", "-H", "-df", "-o", name]).stdout
        require(len(binary) == width * height * 12, f"Short RGBE decode in {name}")
        pixels = list(struct.iter_unpack("<3f", binary))
        require(all(math.isfinite(v) and v >= 0 for p in pixels for v in p), "Invalid HDR pixel")
        require(max(sum(p) for p in pixels) > 0, "Black HDR")
        return pixels

    for f in (root / "examples").glob("*.rad"):
        shutil.copyfile(f, work / f.name)
    report["version"] = command("accelerad_gpu", ["--version"]).stdout.decode().strip()
    (work / "floor.rad").write_text(FLOOR, encoding="ascii")
    scene = freeze("fixture", "floor.rad", "sky.rad")
    sampling = "-ab 1 -ad 64 -as 0 -aa 0 -lw .000001 -u-".split()
    opts = ["-h", *sampling]
    expected = [1., 1., 1., .5, .4, .25]
    # A unit upper hemisphere is visible directly and after one diffuse bounce.
    rgb = numbers(render("radiance", "rtrace", [*opts, "-ov", scene], 2, RAYS))
    close(rgb, expected)
    checks["radiance"]["rgb"] = rgb
    irrad = numbers(render("irradiance", "rtrace", [*opts, "-I+", scene], 1, RAYS.splitlines(True)[0]))
    close(irrad, [math.pi] * 3)
    checks["irradiance"]["rgb"] = irrad
    close(numbers(render("contributions", "rcontrib",
                         [*opts, "-V+", "-m", "sky_glow", scene], 2, RAYS)), expected)
    matrix = numbers(render("sky_matrix", "rfluxmtx",
                            ["-h", "-y", "2", "-ab", "1", "-ad", "64", "-", "sky.rad", "floor.rad"],
                            2, RAYS))
    require(len(matrix) == 2 * 145 * 3, "Incorrect sky basis dimensions")
    close([sum(matrix[r*435+c:(r+1)*435:3]) for r in range(2) for c in range(3)], expected)
    flux = numbers(render("surface_matrix", "rfluxmtx",
                          ["-h", "-c", "4096", "-ab", "0", "sender.rad", "receiver.rad", "floor.rad"],
                          4096))
    # Equal parallel unit squares 2.2 metres apart. Allow for sampling variance.
    close(flux, [.058] * 3, .02)
    checks["surface_matrix"]["rgb"] = flux
    square = "-vp 0 0 1 -vd 0 1 0 -vu 0 0 1 -vh 60 -vv 60 -x 64 -y 64 -ps 1 -pj 0".split()
    raw = render("rgb_image", "rpict", [*square, *sampling, scene], 64*64)
    pixels = hdr("sky", raw, 64, 64)
    close(pixels[0], [1.] * 3, .005)
    close(pixels[-1], [.5, .4, .25], .005)
    studio = freeze("studio", "studio.rad", "daylight.rad")
    view = ("-vtv -vp 3.77 .32 1.50 -vd -1.88 2.43 -.29 -vu 0 0 1 -vh 78 -vv 49 "
            "-pa 0 -x 128 -y 72 -ps 1 -pj 0 -ab 3 -ad 64 -as 0 -aa .1 -lr 6 -u-").split()
    raw = render("studio", "rpict", [*view, studio], 128*72, cached=True)
    image = hdr("studio", raw, 128, 72)
    require(len(set(image)) > 100, "Insufficient dynamic range in studio")
    # Metadata in the HDR header contains a timestamp. Compare decoded
    # linear RGB values across distinct processes with the same seed.
    repeat = render("studio_repeat", "rpict", [*view, studio], 128*72, cached=True)
    require(hdr("repeat", repeat, 128, 72) == image, "Fixed-seed studio pixels changed between runs")
    # Ensure the fixed-point accumulator sees signed coordinates on both
    # sides of the origin.
    shifted = command("xform", ["-t", "-2", "-2", "-1", "studio.rad"]).stdout
    (work / "offset.rad").write_bytes(shifted)
    alt_scene = freeze("offset", "offset.rad", "daylight.rad")
    alt_view = list(view)
    j = alt_view.index("-vp") + 1
    alt_view[j:j+3] = ["1.77", "-1.68", ".50"]
    alt = render("studio_signed", "rpict", [*alt_view, alt_scene], 128*72, cached=True)
    shifted_image = hdr("offset", alt, 128, 72)
    # Translating the origin can change visibility at edges and sample positions.
    # Compare whole-frame means to detect gross signed-coordinate errors.
    ratio = sum(map(sum, shifted_image)) / sum(map(sum, image))
    require(0.9 < ratio < 1.1, f"Unexpected translated luminance ratio {ratio}")
    checks["studio_signed"]["mean_rgb_ratio"] = ratio
    # A direct ray plus one bounce cannot fit into one nested trace.
    failure = command("accelerad_rtrace", [*gpu, "--trace-depth", "1", *opts, scene],
                      RAYS, failure=True)
    require(b"trace depth limit reached" in failure.stderr and not failure.stdout,
            "OptiX depth exhaustion must fail explicitly")
    checks["depth_guard"] = {"expected_failure": True, "returncode": failure.returncode}
    report["ok"] = True
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=BASE / "release/AcceleradNext")
    parser.add_argument("--output", type=Path, default=BASE / "out/render.json")
    parser.add_argument("--device", type=int, default=0)
    parser.add_argument("--timeout", type=int, default=360)
    args = parser.parse_args()
    (BASE / "out").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=BASE / "out", prefix="render test-") as d:
        work = Path(d)
        root = unpack(args.root, work) if args.root.suffix.lower() == ".zip" else args.root.resolve()
        report = run(root, work, args.device, args.timeout)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(report["version"], report["gpu"]["name"], len(report["checks"]), "checks passed")


if __name__ == "__main__":
    main()
