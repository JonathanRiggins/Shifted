#include "mod/ModMenuIntegration.h"

#include "mod/Config.h"
#include "mod/HotbarShuffler.h"
#include "mod/Mod.h"

#include "modmenu/ModMenuApi.hpp"

#include "ll/api/service/TargetedBedrock.h"

#include "mc/client/game/ClientInstance.h"
#include "mc/client/player/LocalPlayer.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace shifted {
namespace {

constexpr char const* kModName = "shifted";

int localPlayerBlockY() {
    auto client = ll::service::bedrock::getClientInstance();
    if (!client) {
        return 64;
    }
    LocalPlayer* lp = client->getLocalPlayer();
    if (!lp) {
        return 64;
    }
    return static_cast<int>(std::floor(lp->getPosition().y));
}

void logConfig(char const* reason) {
    auto const snap = Mod::getInstance().config().snapshot();
    Mod::getInstance().getSelf().getLogger().info(
        "Config live ({}): mode={} clump={} noRepeat={} noise={:.2f} gradY=[{}, {}] weights=[{:.1f},{:.1f},{:.1f},{:.1f},{:.1f},{:.1f},{:.1f},{:.1f},{:.1f}]",
        reason,
        snap.selectionMode,
        snap.clumpSize,
        snap.noRepeat,
        snap.noiseScale,
        snap.gradientStartY,
        snap.gradientEndY,
        snap.slotWeight1,
        snap.slotWeight2,
        snap.slotWeight3,
        snap.slotWeight4,
        snap.slotWeight5,
        snap.slotWeight6,
        snap.slotWeight7,
        snap.slotWeight8,
        snap.slotWeight9
    );
}

void saveConfig(char const* reason) {
    auto& cfg = Mod::getInstance().config();
    if (!cfg.save(cfg.configDir())) {
        Mod::getInstance().getSelf().getLogger().warn("Failed to save config ({})", reason);
        return;
    }
    logConfig(reason);
}

/// Apply immediately in memory (shuffle reads this). Optionally flush to disk.
template <class Fn>
void mutateConfig(Fn&& fn, char const* reason, bool saveToDisk) {
    Mod::getInstance().config().modify(std::forward<Fn>(fn));
    HotbarShuffler::resetPatternState();
    if (saveToDisk) {
        saveConfig(reason);
    } else {
        logConfig(reason);
    }
}

} // namespace

void registerModMenuScreen() {
    auto screen = modmenu::Screen::begin(kModName, "Shifted Settings");
    if (!screen) {
        Mod::getInstance().getSelf().getLogger().info("ModMenuBE not found; JSON/modmenu.json config still works.");
        return;
    }

    auto& cfg = Mod::getInstance().config();

    screen.category("hotbar", "Hotbar Slots");
    for (int i = 0; i < 9; ++i) {
        std::string id    = "slotWeight" + std::to_string(i + 1);
        std::string label = "Slot " + std::to_string(i + 1) + " Weight";
        int         index = i;
        screen.sliderF(
            id,
            label,
            0.0,
            10.0,
            0.1,
            [index, &cfg] { return static_cast<double>(cfg.snapshot().slotWeight(index)); },
            [index](double v) {
                // Memory only while dragging; Save / menu close flushes disk.
                mutateConfig(
                    [index, v](ConfigData& d) { d.setSlotWeight(index, static_cast<float>(v)); },
                    "slot weight",
                    false
                );
            },
            "%.1f",
            "0 locks this slot (never selected)."
        );
    }
    screen.toggle(
        "ignoreNonFullBlocks",
        "Ignore Non-Full Blocks",
        [&cfg] { return cfg.snapshot().ignoreNonFullBlocks; },
        [](bool v) {
            mutateConfig([v](ConfigData& d) { d.ignoreNonFullBlocks = v; }, "ignore non-full", true);
        },
        "Skip slabs, stairs, doors, buttons, etc."
    );

    screen.category("distribution", "Distribution & Pattern");
    screen.choice(
        "selectionMode",
        "Selection Mode",
        {"Weighted Random", "Organic Noise", "Vertical Gradient", "Checkerboard"},
        [&cfg] { return static_cast<int64_t>(cfg.snapshot().selectionMode); },
        [](int64_t v) {
            mutateConfig(
                [v](ConfigData& d) {
                    d.selectionMode = static_cast<int>(std::clamp(v, int64_t{0}, int64_t{3}));
                },
                "selection mode",
                true
            );
        },
        "How the next hotbar slot is chosen after placing."
    );
    screen.toggle(
        "noRepeat",
        "No-Repeat",
        [&cfg] { return cfg.snapshot().noRepeat; },
        [](bool v) { mutateConfig([v](ConfigData& d) { d.noRepeat = v; }, "no-repeat", true); },
        "Avoid the same slot twice in a row (only when 3+ eligible hotbar blocks)."
    );
    screen.slider(
        "clumpSize",
        "Clump / Batch Size",
        1,
        8,
        [&cfg] { return static_cast<int64_t>(cfg.snapshot().clumpSize); },
        [](int64_t v) {
            mutateConfig(
                [v](ConfigData& d) {
                    d.clumpSize = static_cast<int>(std::clamp(v, int64_t{1}, int64_t{8}));
                },
                "clump size",
                false
            );
        },
        "Keep the chosen slot for N placements."
    );
    screen.sliderF(
        "noiseScale",
        "Noise Scale",
        0.05,
        1.0,
        0.01,
        [&cfg] { return static_cast<double>(cfg.snapshot().noiseScale); },
        [](double v) {
            mutateConfig(
                [v](ConfigData& d) { d.noiseScale = static_cast<float>(std::clamp(v, 0.05, 1.0)); },
                "noise scale",
                false
            );
        },
        "%.2f",
        "Organic Noise: lower = larger blobs, higher = finer mix."
    );

    screen.category("gradient", "Vertical Gradient");
    screen.slider(
        "gradientStartY",
        "Gradient Start Y",
        -64,
        320,
        [&cfg] { return static_cast<int64_t>(cfg.snapshot().gradientStartY); },
        [](int64_t v) {
            mutateConfig([v](ConfigData& d) { d.gradientStartY = static_cast<int>(v); }, "gradient start Y", false);
        },
        "Y where the leftmost active slot dominates."
    );
    screen.slider(
        "gradientEndY",
        "Gradient End Y",
        -64,
        320,
        [&cfg] { return static_cast<int64_t>(cfg.snapshot().gradientEndY); },
        [](int64_t v) {
            mutateConfig([v](ConfigData& d) { d.gradientEndY = static_cast<int>(v); }, "gradient end Y", false);
        },
        "Y where the rightmost active slot dominates."
    );
    screen.button(
        "setStartY",
        "Set Start Y to Player Y",
        [] {
            int y = localPlayerBlockY();
            mutateConfig([y](ConfigData& d) { d.gradientStartY = y; }, "set start Y from player", true);
        },
        "Uses your current block Y."
    );
    screen.button(
        "setEndY",
        "Set End Y to Player Y",
        [] {
            int y = localPlayerBlockY();
            mutateConfig([y](ConfigData& d) { d.gradientEndY = y; }, "set end Y from player", true);
        },
        "Uses your current block Y."
    );

    screen.category("general", "General");
    screen.toggle(
        "showFeedback",
        "Toggle Feedback",
        [&cfg] { return cfg.snapshot().showFeedback; },
        [](bool v) { mutateConfig([v](ConfigData& d) { d.showFeedback = v; }, "toggle feedback", true); },
        "Show action-bar tip when toggling shuffle."
    );

    screen.onSave([] { saveConfig("menu save"); });

    Mod::getInstance().getSelf().getLogger().info("Registered ModMenuBE settings screen.");
}

void unregisterModMenuScreen() {
    if (ModMenuApi const* a = modmenu::api()) {
        a->unregister(kModName);
    }
}

} // namespace shifted
