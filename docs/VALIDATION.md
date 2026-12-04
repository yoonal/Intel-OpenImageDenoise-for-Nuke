# Validation and release gate

Validated in Linux x86_64 cloud environment with GCC 14.2, CMake 3.31.6 and official OIDN 2.5.1:

- Core compiles and links against OIDN's installed CMake target.
- CPU: Fast/Balanced/High constant-image preservation, noisy-guide prefilter path,
  mix=0 exact bypass, signed residual, invalid dimensions, normal without albedo,
  mismatched guide size, cancellation before execution, NaN rejection: 13 scenarios, including actual noise reduction and half-mix output.
- Installer: initial install, identical reinstall, upgrade backup, checksum tampering,
  wrong Nuke version, path traversal, rollback on init backup conflict: 11 tests, including version coexistence, backup preservation and synthetic packaging contract checks.

Outstanding release gates (do not distribute as a validated Nuke binary):

1. Completed: compile adapter using real Windows Nuke 15.1v7 and 17.0v1 SDKs; native packages passed installation/reinstallation checks.
2. Load in supported Nuke; render RGB/RGBA, arbitrary AOVs, negative/nonzero image
   origins, cropped bounding boxes, proxy formats and disconnected guide inputs.
3. Verify alpha/channel passthrough and error/cancellation behavior during rendering.
4. Validate on representative noisy renders, including edges, fireflies and guides.
5. Exercise host multithreading and concurrent renders; profile memory and performance.
6. Verify Windows DLL and macOS loader paths, code signing and clean-machine install.
7. Validate each intended GPU backend and driver; confirm cancel during execution.
8. Produce full build-to-ZIP-to-install smoke test with actual plugin binaries.

No Nuke runtime, GPU or packaging compatibility claim is made by the core tests.
No synthetic NDK stubs or fake plugin binaries are used to claim readiness.

## CI evidence

Implementation commit `3bb30e3`: [run 47284179518](https://github.com/yoonal/Intel-OpenImageDenoise-for-Nuke/actions/runs/47284179518) completed successfully on Windows and Ubuntu. Both jobs ran the core build/CTest and the Python installer/packaging tests, with native command exit statuses propagated. Windows runtime search used the official OIDN bin directory. This verifies Windows core compilation and execution; the proprietary Nuke adapter is excluded. Packaging tests use synthetic fixtures and do not validate DLL loading.

## Native preview evidence

- Nuke 15.1v7: [run 47287178794](https://github.com/yoonal/Intel-OpenImageDenoise-for-Nuke/actions/runs/47287178794) succeeded.
- Nuke 17.0v1: [run 47287344278](https://github.com/yoonal/Intel-OpenImageDenoise-for-Nuke/actions/runs/47287344278) succeeded.
- The real Nuke 15.1 package was downloaded and verified locally: ZIP checksum,
  all 32 manifest file hashes, and AMD64 PE DLL header. No Python executable is bundled.
- Later packaging pins Visual Studio 2022 explicitly; previous successful native
  builds used the moving windows-latest toolchain. Consult the latest run for the
  specific downloaded binary.
- Installer GUI entry-point tests simulate the nuke module; they do not constitute
  a real Nuke GUI test. Runtime node behavior and launcher licensing remain unverified.

## Final preview downloads (Visual Studio 2022)

- Nuke 15.1: [native build 47287771226](https://github.com/yoonal/Intel-OpenImageDenoise-for-Nuke/actions/runs/47287771226), success.
- Nuke 17.0: [native build 47287776695](https://github.com/yoonal/Intel-OpenImageDenoise-for-Nuke/actions/runs/47287776695), success.
- Both packages were downloaded and verified locally: ZIP SHA256, all 32 manifest
  files, AMD64 PE DLL headers/characteristics and installation entry points.
- Both include OIDN 2.5.1 and omit a separate Python executable. DLL sizes:
  Nuke 15.1 = 41,984 bytes; Nuke 17.0 = 45,056 bytes.
- Preview assets and SHA256 sidecars are attached to the draft v0.1.0-preview
  release. This is a saved draft, not a publicly published stable release.
- Actual Nuke rendering and Nuke-embedded-Python launcher execution remain
  unverified; installation smoke checks used GitHub's host Python.
