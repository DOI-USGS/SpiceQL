# Changelog

All changes that impact users of this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

<!---
This document is intended for users of the applications and API. Changes to things
like tests should not be noted in this document.

When updating this file for a PR, add an entry for your change under Unreleased
and one of the following headings:
 - Added - for new features.
 - Changed - for changes in existing functionality.
 - Deprecated - for soon-to-be removed features.
 - Removed - for now removed features.
 - Fixed - for any bug fixes.
 - Security - in case of vulnerabilities.

If the heading does not yet exist under Unreleased, then add it as a 3rd heading,
with three #.


When preparing for a public release candidate add a new 2nd heading, with two #, under
Unreleased with the version number and the release date, in year-month-day
format. Then, add a link for the new version at the bottom of this document and
update the Unreleased link so that it compares against the latest release tag.


When preparing for a bug fix release create a new 2nd heading above the Fixed
heading to indicate that only the bug fixes and security fixes are in the bug fix
release.
-->
### Unreleased

### Fixed
- When `CONDA_PREFIX` is not set, as when the conda environment is not activated, SpiceQL now throws an error saying to activate the environment or set `SPICEQL_CONFIG_DIR`, instead of a filesystem error that aborted every ISIS application at startup. [#176](https://github.com/DOI-USGS/SpiceQL/pull/176)
- `frameTrace` no longer fails on NAIF switch frames (frame class 6, e.g. `JUICE_SPACECRAFT`): a switch frame links directly to J2000, and CSPICE resolves its base frame when the rotation is computed.

## 1.9.0 - 2026-11-05

### Added
- Added kernel intervals to spiceqldb.hdf [#165](https://github.com/DOI-USGS/SpiceQL/pull/165)
- Added overloaded API functions to use the struct `QueryOpts` for common parameters [#168](https://github.com/DOI-USGS/SpiceQL/pull/168)
- Added getKernelIntervals API call to retrieve intervals given a list of kernels and updated searchForKernelsets with `getIntervals` bool param to return intervals alongside kernels [#166](https://github.com/DOI-USGS/SpiceQL/pull/166) 

### Fixed
- Fixed kernel quality bug [#162](https://github.com/DOI-USGS/SpiceQL/pull/162)
- fixed bug where getTargetOrientations will not use moon_me kernels [#167](https://github.com/DOI-USGS/SpiceQL/pull/167)

## 1.8.0 - 2026-10-01

### Added
- Added CORS headers [#157](https://github.com/DOI-USGS/SpiceQL/pull/157)
- Added the ability to set the SpiceQL config directory via the`setConfigDirectory()` function or the `SPICEQL_CONFIG_DIR` environment variable. [#152](https://github.com/DOI-USGS/SpiceQL/issues/152)

### Changed
- Updated API docs title section to include version and more information [#50](https://github.com/DOI-USGS/SpiceQL/pull/150)

### Fixed
- Fixed Python3 build failure in the SWIG bindings by replacing the Python2 C-API calls `PyInt_FromLong` and `PyString_FromString` with their Python3 equivalents `PyLong_FromLong` and `PyUnicode_FromString`. SWIG 4.5.0 dropped Python2 support and removed compatibility macros, breaking the build. [#151](https://github.com/DOI-USGS/SpiceQL/pull/151)
- Fixed manual docs issues [#50](https://github.com/DOI-USGS/SpiceQL/pull/150)

## 1.7.0 - 2026-07-28

### Added
- Added `doubleEtsToSclkTicks()` API function to convert ephemeris times to encoded SCLK ticks [#146](https://github.com/DOI-USGS/SpiceQL/pull/146)
- Added WASM bindings for SpiceQL [#147](https://github.com/DOI-USGS/SpiceQL/pull/147)

### Changed
- Changed `writeCk()` to now expect `times` as encoded SCLK ticks instead of ephemeris times and removed the `sclk` and `lsk` parameters. It no longer performs ET→SCLK conversion internally, so CK generation no longer requires local SCLK/LSK kernels as callers must now encode ticks themselves (see `doubleEtsToSclkTicks()`)[#146](https://github.com/DOI-USGS/SpiceQL/pull/146)

## 1.6.0 - 2026-07-13

### Added
- Added `formatKernels()` utility function to organize a list of kernel file paths into a JSON object grouped by kernel type. [#101](https://github.com/DOI-USGS/SpiceQL/issues/101)

### Fixed
- Fixed empty mission param bug so getCacheDir() will auto-initialize [#144](https://github.com/DOI-USGS/SpiceQL/pull/144)

## 1.5.0 - 2026-06-27

### Added 
- Added kernel introspection functions [#142](https://github.com/DOI-USGS/SpiceQL/pull/142)
- made Mission parameter optional [#140](https://github.com/DOI-USGS/SpiceQL/pull/140)
- Added `getLoadedKernels` and `isLskLoaded` to inspect the CSPICE kernel pool

### Fixed 
- Made updates to utcet to match cspice imeplementation [#141](https://github.com/DOI-USGS/SpiceQL/pull/141)

## 1.4.1

### Fixed
- Fixed utcet leap-second extrapolation for dates before 1972 so pre-1972 epochs (e.g. Apollo) match CSPICE, and broadened UTC string parsing to support the calendar formats CSPICE's str2et accepts [#137](https://github.com/DOI-USGS/SpiceQL/pull/137)

## 1.4.0

### Added 
- Integrated utcet library for kernel-free UTC/ET time conversions when no LSK kernels are provided
- Added feature to UTC conversion functions to load the installed LSK if no kernels are provided. [#126](https://github.com/DOI-USGS/SpiceQL/pull/126#pullrequestreview-4405351255)
- Added clipper kernel DB. [#127](https://github.com/DOI-USGS/SpiceQL/pull/127)
- Added chandrayaan2 eph spks to chandrayaan2 db [#128](https://github.com/DOI-USGS/SpiceQL/pull/128)
- Added Windows build support: explicit filesystem path string conversions and a Windows CI job, reconciled on top of the new logger [#131](https://github.com/DOI-USGS/SpiceQL/pull/131)
- Added JSON schema for kernel reports returned by SpiceQL API functions. [#81](https://github.com/DOI-USGS/SpiceQL/issues/81)

### Changed
- UTC/ET conversion functions (`utcToEt` and `etToUtc`) now use utcet library when no kernels are searched or provided, falling back to LSK kernels when explicitly requested
- Replaced spdlog with a small self-contained header-only logger to avoid ABI collisions when SpiceQL and another spdlog-using library are loaded in the same process [#129](https://github.com/DOI-USGS/SpiceQL/pull/129)

### Fixed
- fixed utctoet for windows [#135](https://github.com/DOI-USGS/SpiceQL/pull/135)
- Fixed LRO smithed kernels for north and south pole database by moving them from lroc to moc [#124](https://github.com/DOI-USGS/SpiceQL/pull/124)
- Removed extraneous LROC_NPOLE kernels from isisKernelList.txt [#125](https://github.com/DOI-USGS/SpiceQL/pull/125)
- Fixed Chandrayaan2 OHRC IAK db regex [#109](https://github.com/DOI-USGS/SpiceQL/issues/109)

## 1.3.0

### Changed
- Refactored the aliasMap variable into a JSON file that can be dynamically loaded and accessed [#120](https://github.com/DOI-USGS/SpiceQL/pull/120)

### Fixed
- Fixed API list parsing when input is a string [#110](https://github.com/DOI-USGS/SpiceQL/pull/110)
- Fixed getTargetStates failure when query was too long for a GET Request [#114](https://github.com/DOI-USGS/SpiceQL/pull/114)

### Added
- Added getTargetStatesRanged so a request can be made with start, end, and range of ETs instead of a list [#115](https://github.com/DOI-USGS/SpiceQL/pull/115)
- Added getTargetOrientationsRanged so a request can be made with start, end, and range of ETs instead of a list [#115](https://github.com/DOI-USGS/SpiceQL/pull/118)
- Added option to json2DIntArrayTo2DVector to retain empty subarrays rather than remove them [#117](https://github.com/DOI-USGS/SpiceQL/pull/117)
- Added support for ISD to kernel generation [#116](https://github.com/DOI-USGS/SpiceQL/pull/116)
- Added KPLO database for access to KPLO kernels [#121](https://github.com/DOI-USGS/SpiceQL/pull/121)
- Added LRO smithed kernels for the north and south pole into the lro database file [#122](https://github.com/DOI-USGS/SpiceQL/pull/122)

### 1.2.7

### Fixed 
- Added IAKs to kernel load lists in the API query functions [#107](https://github.com/DOI-USGS/SpiceQL/pull/107)

## 1.2.6

### Fixed
- Fixed relative kernel path support [#105](https://github.com/DOI-USGS/SpiceQL/pull/105)

## 1.2.5

### Fixed
- Added Chandrayaan2 support [#95](https://github.com/DOI-USGS/SpiceQL/pull/95)

### Changed
- Refactored FastAPI models and added OpenAPI examples [#96](https://github.com/DOI-USGS/SpiceQL/pull/96)
- Pinned cspice to 67 [#102](https://github.com/DOI-USGS/SpiceQL/pull/102)
- Update cmake files to accommodate new cspice package that uses the new cmake recipe [#103](https://github.com/DOI-USGS/SpiceQL/pull/103)

### Added
- Added relative kernel path support for furnishing [#100](https://github.com/DOI-USGS/SpiceQL/pull/100)
- Added get/set cache dir functions [#104](https://github.com/DOI-USGS/SpiceQL/pull/104)

## 1.2.4

### Changed
- Changed `getTargetStates` and `getTargetOrientations` fastapi endpoints to take a start, stop, and number of records rather than a list of starts, stops, and exposure times [#94](https://github.com/DOI-USGS/SpiceQL/pull/94)
- Changed `getExactTargetOrientations` to take a frame to get the exact times in [#94](https://github.com/DOI-USGS/SpiceQL/pull/94)

### Fixed 
- Fixed getExactTargetOrientations using the correct default params [#88](https://github.com/DOI-USGS/SpiceQL/pull/88) and [#94](https://github.com/DOI-USGS/SpiceQL/pull/94)
- Fixed bug where limitSpk and limitCk was iterating incorrectly [#88](https://github.com/DOI-USGS/SpiceQL/pull/88) and [#94](https://github.com/DOI-USGS/SpiceQL/pull/94)
- Fixed cassini conf [#88](https://github.com/DOI-USGS/SpiceQL/pull/88) 
- Fixed internal getExactTargetOrientations() REST endpoint call [#92](https://github.com/DOI-USGS/SpiceQL/pull/92)
- Fixed kaguya database to have properly defined reconstructed spk kernels [#8](https://github.com/DOI-USGS/SpiceQL/pull/8)

### Added 
- Added context manager support to KernelSet [#88](https://github.com/DOI-USGS/SpiceQL/pull/88)

## 1.2.3

### Fixed
- Fixed getExactTargetOrientations to use the correct reference frame when extracting exact times and returned angular velocities when present [#86](https://github.com/DOI-USGS/SpiceQL/pull/86)

## 1.2.2

### Fixed
- Fixed getExactTargetOrientations using the correct default params [#84](https://github.com/DOI-USGS/SpiceQL/pull/84)

## 1.2.1

### Added
- Added /getExactTargetOrientations REST endpoint [#82](https://github.com/DOI-USGS/SpiceQL/pull/82)

### Changed
- Turned `limitQuality` into `limitCk` and `limitSpk` query params [#80](https://github.com/DOI-USGS/SpiceQL/pull/80)

## 1.2.0

### Added
- Added file creation permission verification before creating database and resolve database creation to specified mission list only if `mlist` is set [#75](https://github.com/DOI-USGS/SpiceQL/pull/75)
- Added /searchForKernelsets REST endpoint [#76](https://github.com/DOI-USGS/SpiceQL/pull/76)

### Fixed
- Fixed default SpiceQL REST URL [#63](https://github.com/DOI-USGS/SpiceQL/pull/63)
- Added missing db files (dawn, mariner10, near, and rosetta) to CMakeLists.txt [#69](https://github.com/DOI-USGS/SpiceQL/pull/69)
- Fixed ordering of `tspks` when dependencies are merged within the database structures [#65](https://github.com/DOI-USGS/SpiceQL/pull/65)
- Added `limitQuality` option and removed `enforceQuality` option [#74](https://github.com/DOI-USGS/SpiceQL/pull/74)

## 1.0.1

### Changed
- Changes to support integration with ISIS [#48](https://github.com/DOI-USGS/SpiceQL/pull/48)

### Fixed
- Fixed getLatestKernels bug [#49](https://github.com/DOI-USGS/SpiceQL/pull/49)

## 1.0.0

### Added

- Adds support for LO [#11](https://github.com/DOI-USGS/SpiceQL/issues/11)
- Adds support for Smart1 [#16](https://github.com/DOI-USGS/SpiceQL/issues/16)
- Adds support for Hayabusa2 ONC [#12](https://github.com/DOI-USGS/SpiceQL/issues/12)
- Adds support for Voyager [#13](https://github.com/DOI-USGS/SpiceQL/issues/13)
- Adds support for LROC MiniRF [#10](https://github.com/DOI-USGS/SpiceQL/issues/10)
- Adds support for MSL [#15](https://github.com/DOI-USGS/SpiceQL/issues/15)
- Adds support for MER [#14](https://github.com/DOI-USGS/SpiceQL/issues/14)
- Add github workflows [#20](https://github.com/DOI-USGS/SpiceQL/pull/20)
- Added PR template with licensing [#5](https://github.com/DOI-USGS/SpiceQL/pull/5)

### Changed

- Mkdocs update [#26](https://github.com/DOI-USGS/SpiceQL/pull/26)
- FastAPI app [#27](https://github.com/DOI-USGS/SpiceQL/pull/27)
- Clean up any mention of Sphinx [#32](https://github.com/DOI-USGS/SpiceQL/pull/32)
- Supporting ALE's ISD to Kernel functionality [#33](https://github.com/DOI-USGS/SpiceQL/pull/33)
- New inventory class [#31](https://github.com/DOI-USGS/SpiceQL/pull/31)
- Ale changes [#36](https://github.com/DOI-USGS/SpiceQL/pull/36)
- Accept string for ets param [#34](https://github.com/DOI-USGS/SpiceQL/pull/34)
- Dockerize FastAPI [#35](https://github.com/DOI-USGS/SpiceQL/pull/35)
- Validates quality param [#40](https://github.com/DOI-USGS/SpiceQL/pull/40)
- Planetary body search [#42](https://github.com/DOI-USGS/SpiceQL/pull/42)

### Fixed
- Bug fixes + tests [#38](https://github.com/DOI-USGS/SpiceQL/pull/38)
- Bugfixes [#39](https://github.com/DOI-USGS/SpiceQL/pull/39)
- Fixing bugs in the time search [#41](https://github.com/DOI-USGS/SpiceQL/pull/41)
- Fixed bug where cks were using interval scope [#43](https://github.com/DOI-USGS/SpiceQL/pull/43)
- SCLK Bug fixes [#44](https://github.com/DOI-USGS/SpiceQL/pull/44)

