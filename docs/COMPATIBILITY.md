# Native version coverage

One Windows x64 EXE contains per-major.minor DLLs and one shared OIDN 2.5.1 runtime.
The loader reads NUKE_VERSION_MAJOR and NUKE_VERSION_MINOR; patch suffixes do not
require separate installer choices. Patch compatibility is expected within a
series unless Foundry documents an ABI change. Runtime rendering must still be
validated in licensed Nuke; successful SDK builds do not prove every host scenario.

## 0.1.2 preview payload

| Nuke series | SDK used | Native build and installation checks |
| --- | --- | --- |
| 14.0 | 14.0v8 | Passed |
| 14.1 | 14.1v7 | Passed |
| 15.0 | 15.0v7 | Passed |
| 15.1 | 15.1v7 | Passed (retained validated DLL) |
| 15.2 | 15.2v2 | Passed |
| 16.0 | 16.0v2 | Passed |
| 16.1 | 16.1v3 | Passed |
| 17.0 | 17.0v1 | Passed (retained validated DLL) |
| 17.1 | User supplied 17.1v3 headers and DDImage.lib | Passed; included in 0.1.3 |

[Six-version matrix build](https://github.com/yoonal/Intel-OpenImageDenoise-for-Nuke/actions/runs/47293438150)
passed all six new targets with fail-fast disabled and maximum parallelism three.
[Unified installer checks](https://github.com/yoonal/Intel-OpenImageDenoise-for-Nuke/actions/runs/47294562347)
passed actual EXE install, identical reinstall, migration, backup protection and GUI startup.

The 0.1.2 EXE is 52,828,160 bytes. It does not bundle a Python interpreter,
PowerShell script, proprietary Nuke SDK files or a Nuke application. Adding six DLLs
grew the installer by only about 110 KB. OIDN runtime binaries are deduplicated and
verified identical across all native packages before packaging.

## User-provided SDK handling

User SDK inputs remain outside the public checkout. Optional SDK build inputs use
checksum-verified, non-public draft release assets, then are removed after use.
Never publish SDK draft releases or include SDK headers/import libraries in final
plugin artifacts. The current cloud network policy must permit uploads.github.com
before SDK asset upload can succeed. A draft network change does not apply itself.

## 0.1.3 final preview

[17.1 native build 47298318440](https://github.com/yoonal/Intel-OpenImageDenoise-for-Nuke/actions/runs/47298318440) and [nine-version EXE build 47298610684](https://github.com/yoonal/Intel-OpenImageDenoise-for-Nuke/actions/runs/47298610684) passed. The downloaded EXE SHA256 and embedded file hashes were verified, including plugins/17.1/IntelOIDNDenoise.dll. All 30 temporary private SDK draft inputs were deleted after compilation. Actual licensed Nuke rendering remains unverified.
