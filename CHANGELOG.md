# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [0.2.0] - 2026-11-16

### Added

- Hotbar shuffle toggle (default key: **R**) after successful block place
- Selection modes: Weighted Random, Organic Noise, Vertical Gradient, Checkerboard
- Per-slot weights with lock (`0`), ignore non-full blocks, no-repeat, and clump size
- Organic noise scale and vertical gradient Y range (including set-from-player)
- ModMenuBE integration for in-game configuration
- Hold-to-place support (survival and creative) with quiet slot switching

### Fixed

- Survival / GameMode place hooks so shuffle applies consistently
- Destination block position for positional modes during continue-build
- Hotbar scroll / number keys no longer fighting reassert when shuffle is off

## [0.1.0] - 2026-11-16

### Added

- Initial Shifted client mod from the LeviLamina template
