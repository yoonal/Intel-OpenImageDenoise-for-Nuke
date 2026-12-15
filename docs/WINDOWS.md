# Windows / Nuke 15.1 and 17.0 first-release plan

User-selected shipping targets: Windows x86_64, Nuke 15.1 and Nuke 17 (initially 17.0), OIDN 2.5.1. Each Nuke version requires its own SDK, matching toolchain, binary, installation directory, and runtime validation. Nuke 17 support is a development target, not a verified compatibility claim.

## Prerequisites for maintainers

- Authorized Nuke 15.1 and Nuke 17.0 installations including NDK headers and import libraries.
- Visual Studio toolchain matching Foundry's requirements for the selected Nuke NDK.
- CMake >= 3.20 and the official OIDN 2.5.1 x64 Windows distribution.
- The bundled FindNuke.cmake uses NUKE_ROOT to locate DDImage headers and libraries.
  SDK-specific linkage still requires verification against each real NDK.
- Licensed Nuke 15.1 and Nuke 17.0 runtimes for integration and representative image tests.

Use those prerequisites to configure `ION_BUILD_NUKE=ON`, compile and run the
release gates in VALIDATION.md. Windows DLLs have now been compiled in CI against both official SDKs. Native Nuke runtime loading/rendering remains unverified. See package workflow results and VALIDATION.md.

## User experience of the planned package

1. Download the Windows ZIP matching your Nuke version; extract it.
2. Open a terminal in its IntelOIDN directory and run
   `py install.py --nuke-version 15.1` using Python 3.9+. For Nuke 17.0 use `py install.py --nuke-version 17.0`.
3. Restart Nuke and select ZL_Tools > CG > Intel OIDN Denoise.

The package includes a double-click Install-Windows.cmd launcher; it finds the matching installed Nuke and runs install.py with Nuke's own Python in terminal mode. No Python runtime is bundled and no system Python is required. An existing usable Nuke installation/license is required. For custom Nuke locations it opens a file chooser. This is not a graphical setup wizard. It will
bundle dependencies and avoid requiring user-side compilation. Windows DLL search
uses a retained `os.add_dll_directory` handle in the package init.py rather than
global PATH modifications. Test this inside Nuke before release.

Optional follow-up after validated DLLs: signed graphical installer / double-click
launcher. Do not ship an installer containing an untested or placeholder DLL.

## Current external blockers

- There is no licensed Nuke runtime in CI for node loading/render verification.
- The Windows package workflow extracts SDK files from official Foundry installers; it no longer depends on the upstream private build image.

## Build commands

From the matching Visual Studio developer PowerShell:

```powershell
./tools/build-windows.ps1 -NukeVersion 15.1 -NukeRoot "C:/Program Files/Nuke15.1vX" -OidnRoot "C:/deps/oidn-2.5.1.x64.windows"
# Use -NukeVersion 17.0 and the matching NukeRoot for Nuke 17.
```

After real Nuke integration validation, package with tools/package.py using the
compiled build-windows-<version>/Release/IntelOIDNDenoise.dll. Do not mix binaries
between Nuke versions. The public core CI does not build the proprietary adapter.

If terminal licensing is unavailable, install from the matching Nuke GUI Script Editor:

```python
import runpy
runpy.run_path(r"C:/path/to/extracted/IntelOIDN/install.py", run_name="__main__")
```

This uses only Nuke's Python standard library; it checks the running Nuke version before writing files. Restart Nuke after installation. PowerShell execution policies are respected; use the Script Editor route if script execution is restricted.
