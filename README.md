> Latest: [Windows x64 0.3.3 EXE](https://github.com/yoonal/Intel-OpenImageDenoise-for-Nuke/releases/download/v0.3.3/IntelOIDN-Setup-0.3.3-Win64.exe) includes freshly compiled Nuke 14.0–17.1 with isolated `IntelOIDNWorker.exe` + VC143 runtime (fixing Nuke 14/15 `msvcp140.dll` mutex crash), `ZL_Tools > CG` menu entry, AMD HIP 6 (`amdhip64_6.dll`), EXR auto-guide detection, Maya-style `Select AOV(s)...` multi-layer picker, `Post-OIDN` / `Pre + Post` temporal stabilization with sub-pixel alignment, highlight firefly clamping & multi-frame cache, dynamic panel visibility, and `Create EXR Write` (32-bit float multi-layer EXR). One shared OIDN runtime; no bundled Python or PowerShell. See [coverage evidence](docs/COMPATIBILITY.md).

# Intel OpenImageDenoise for Nuke

A new Nuke plugin built around **Open Image Denoise 2.5.1**. Derived from
[Mateusz Wojt's NukeCGDenoiser](https://github.com/yoonal/NukeCGDenoiser), retaining
its MIT attribution. This is an independent project, not an official Intel product.

**Development preview.** Actual Windows DLLs have been compiled against Nuke
15.1v7 and 17.0v1 official SDKs. Both native build pipelines passed core tests,
ZIP packaging and installation/reinstallation checks. These checks use host Python;
loading and rendering inside licensed Nuke, and the Nuke-Python launcher, still need
runtime validation. GPU backends and macOS remain untested. Preview packages do
not include a Nuke application, SDK, or an extra Python runtime.

**First release targets: Windows x86_64 + Nuke 15.1 and Nuke 17.0 (separate binaries).** Windows and Linux CPU core tests are development validation, not proof of Nuke adapter compatibility.

## Node design

`ZL_Tools > CG > Intel OIDN Denoise` creates `IntelOIDNDenoise`, distinct from the old
`Denoiser` node, so existing scripts retain their original behavior.

| Panel | Controls |
| --- | --- |
| Main | Fast preview / Balanced / High quality, HDR, denoise mix, signed removed-noise preview |
| Guides | Prefilter noisy guides / already clean / use directly |
| Performance | Auto / CPU / Intel SYCL / NVIDIA CUDA / AMD HIP / Apple Metal, CPU threads, OIDN memory target |

Beauty is required; albedo and normal are optional. Normal requires albedo. Inputs
must have matching formats and RGB channels. Use scene-linear **unpremultiplied**
beauty, linear albedo, and signed world/view-space normals with consistent space.
Alpha and other channels are intended to pass through unchanged. This is spatial
CG denoising, not temporal denoising or camera-footage restoration. No automatic
unpremultiplication or arbitrary layer mapping is provided in this first version;
use Unpremult/Premult and Shuffle nodes where needed. GPU unavailability produces
an error rather than a silent CPU fallback. The memory setting is an OIDN target,
not a hard bound on total process memory. Host image buffers also consume memory.

## Development

Download the official [OIDN 2.5.1 distribution](https://github.com/RenderKit/oidn/releases/tag/v2.5.1)
for your platform. CMake >=3.20 and a C++17 compiler are required.

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH=/path/to/oidn-2.5.1
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
python3 -m unittest discover -s tests -p 'test_*.py' -v
```

For the Nuke adapter add `-DION_BUILD_NUKE=ON -DNUKE_ROOT=/path/to/Nuke`.
A local FindNuke module locates the NDK headers and DDImage library. Use the compiler/standard-library ABI required by your Nuke version.
The manual Windows package workflow obtains SDK files from official Foundry installers, builds DLLs, and bundles OIDN. Proprietary SDK files are excluded from plugin packages. Local builds can use an existing Nuke SDK.

## Release packaging (maintainers)

Build and validate a separate binary per Nuke major.minor, OS and architecture.
After SDK build and Nuke validation:

```sh
python3 tools/package.py --binary build/IntelOIDNDenoise.so \
  --oidn /path/to/oidn-2.5.1 --nuke 15.1 --system Linux --arch x86_64 \
  --output dist/IntelOIDN-0.1.0-Nuke15.1-linux-x86_64
```

This bundles the plugin, OIDN runtime/backend modules, notices and SHA256 manifest.
On Windows use the `.dll` binary; on macOS use `.dylib`. Verify relocation and
backend loading on a clean machine before distributing. Manifest hashes detect
accidental corruption, not publisher authenticity; sign production releases.

## Installation (when validated release packages are available)

Extract the matching release ZIP. On Windows, double-click `Install-Windows.cmd`. It uses the installed Nuke's own Python, with no bundled or system Python requirement. If PowerShell or terminal licensing is restricted, use the [Nuke Script Editor installation](docs/WINDOWS.md).
Alternatively, from its `IntelOIDN` directory run:

```sh
python3 install.py --nuke-version 15.1
```

Windows: `py install.py --nuke-version 15.1`. Optional `--nuke-home PATH` supports
custom user configuration locations. No compiler, system PATH editing or admin
rights are required. The installer checks compatibility and hashes, installs into
`~/.nuke/IntelOIDN/15.1`, preserves existing init.py content, and appends one
version-aware loader. Identical reinstalls are a no-op; upgrades keep a `.previous`
installation, and refuse to overwrite an existing rollback copy.

Restart Nuke and create the node from the ZL_Tools > CG menu. For uninstall, remove that
version's `~/.nuke/IntelOIDN/15.1` directory. The loader becomes inactive for that
version; to remove it completely, delete only the marked IntelOIDN block from
`init.py`. For rollback, close Nuke and swap the version directory with its
`.previous` backup. Do not restore an old init.py over later user edits.

See [validation status](docs/VALIDATION.md) for release blockers.

## Automated validation

[Windows and Linux core checks passed](https://github.com/yoonal/Intel-OpenImageDenoise-for-Nuke/actions/runs/47284179518) for implementation commit `3bb30e3`. Both jobs build the CPU core and execute the installer/packaging contract tests. They do not compile the Nuke adapter or certify Nuke 15.1/17.0 compatibility.

[中文安装说明](docs/INSTALL.zh-CN.md) · [Windows package builds](https://github.com/yoonal/Intel-OpenImageDenoise-for-Nuke/actions/workflows/windows-package.yml)
