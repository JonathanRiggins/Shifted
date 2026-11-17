#pragma once

#include "mod/Config.h"

#include "ll/api/event/ListenerBase.h"
#include "ll/api/mod/NativeMod.h"

class IClientInstance;

namespace shifted {

class Mod {
public:
    static Mod& getInstance();

    Mod() : mSelf(*ll::mod::NativeMod::current()) {}

    [[nodiscard]] ll::mod::NativeMod& getSelf() const { return mSelf; }

    [[nodiscard]] Config&       config() { return mConfig; }
    [[nodiscard]] Config const& config() const { return mConfig; }

    [[nodiscard]] bool isShuffleEnabled() const { return mShuffleEnabled; }

    /// Flip the shuffle toggle and show HUD feedback when possible.
    void toggleShuffle(IClientInstance* client = nullptr);

    /// @return True if the mod is loaded successfully.
    bool load();

    /// @return True if the mod is enabled successfully.
    bool enable();

    /// @return True if the mod is disabled successfully.
    bool disable();

private:
    void registerToggleKey();
    void registerKeyFallback();
    void registerPlaceListeners();
    void registerTickListener();
    void showToggleFeedback(IClientInstance& client) const;

    ll::mod::NativeMod&    mSelf;
    Config                 mConfig;
    bool                   mShuffleEnabled = false;
    ll::event::ListenerPtr mPlacedListener;
    ll::event::ListenerPtr mKeyListener;
    ll::event::ListenerPtr mTickListener;
};

} // namespace shifted
