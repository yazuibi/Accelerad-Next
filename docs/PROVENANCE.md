# Sources and licensing

Accelerad Next is an independent research port. The starting point was the [Accelerad combined branch snapshot](https://github.com/nljones/Accelerad/tree/28c0d346dfdf417c284bdd4c2e7bd9403dfdb12c), identified by the source archive commit `28c0d346dfdf417c284bdd4c2e7bd9403dfdb12c` and its `src/rt/VERSION` entry `0.8 alpha`. The preview version is local to this project.

| Files | Origin and scope |
| --- | --- |
| `src/` | Selected Accelerad and Radiance host sources, support files and Windows integration changes. Keep [License.txt](../License.txt), [Accelerad terms](../notices/Accelerad.txt) and all file-level notices. |
| `rtx/port/` and related rendering code | Adaptations of Accelerad GPU routines, including materials, lights, ray payloads and ambient calculations. See [Accelerad terms](../notices/Accelerad.txt) and original headers. |
| `rtx/` | Additional OptiX and CUDA integration, scene translation, batching, cache processing, diagnostics and native Windows viewer. Adapted code retains its upstream terms. |
| `examples/`, `tools/`, launchers and documentation | New examples, build and test scripts and guides. The example preview comes from the supplied synthetic studio. The [MIT grant](../LICENSE) applies to original contributions where no other terms apply. |

The build uses separately supplied NVIDIA SDK files. This repository does not include the SDK, driver, CUDA libraries, or a binary distribution of upstream Accelerad. Preserve [OptiX stub credits](../notices/OptiX-stubs.txt) when packaging compiled code. See the [NVIDIA headers repository](https://github.com/NVIDIA/optix-dev) and the licenses of your development files.

Additional credits and terms are preserved in [notices](../notices/), including [ezXML](../notices/ezxml.txt), [TIFF](../notices/tiff.txt), [clustering](../notices/kmeans.txt), [Hilbert curves](../notices/Hilbert.txt), [dcglare](../notices/dcglare.txt) and [gendaymtx](../notices/gendaymtx.txt). Some source files include their own author notices. Keep these together when redistributing the software. The separate evalglare program is outside this source selection.

This product includes Radiance software (http://radsite.lbl.gov/) developed by the Lawrence Berkeley National Laboratory (http://www.lbl.gov/).

Hilbert Curve implementation copyright 1998, Rice University
