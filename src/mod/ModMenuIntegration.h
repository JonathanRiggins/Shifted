#pragma once

namespace shifted {

/// Registers a live settings screen with ModMenuBE when that mod is present.
void registerModMenuScreen();

/// Clears ModMenuBE registration on unload.
void unregisterModMenuScreen();

} // namespace shifted
