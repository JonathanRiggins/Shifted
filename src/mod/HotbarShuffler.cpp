#include "mod/HotbarShuffler.h"

#include "mod/Config.h"
#include "mod/Mod.h"
#include "mod/Noise.h"

#include "mc/world/ContainerID.h"
#include "mc/world/actor/player/Inventory.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/actor/player/PlayerInventory.h"
#include "mc/world/item/Item.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/item/ItemStackBase.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/block/BlockType.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cctype>
#include <limits>
#include <random>
#include <string>
#include <vector>

namespace shifted {
namespace {

using Clock = std::chrono::steady_clock;
Clock::time_point gLastShuffleTime{};

int  gClumpRemaining     = 0;
int  gClumpSlot          = -1;
int  gLastPickedSlot     = -1;
int  gReassertSlot       = -1;
int  gSnapBackFromSlot   = -1;
int  gReassertTicksLeft  = 0;
bool gHoldBuildActive    = false;
bool gNeedsNetworkFlush  = false;
bool gHasLastShuffledPos = false;
BlockPos gLastShuffledPos{};

bool containsIgnoreCase(std::string_view haystack, std::string_view needle) {
    if (needle.empty() || haystack.size() < needle.size()) {
        return false;
    }
    auto const lowerEq = [](unsigned char a, unsigned char b) {
        return static_cast<char>(std::tolower(a)) == static_cast<char>(std::tolower(b));
    };
    return std::search(haystack.begin(), haystack.end(), needle.begin(), needle.end(), lowerEq) != haystack.end();
}

PlayerInventory* getPlayerInventory(Player& player) { return player.mInventory.get(); }

bool isPositionalMode(ConfigData const& cfg) {
    auto m = cfg.mode();
    return m == SelectionMode::OrganicNoise || m == SelectionMode::VerticalGradient
        || m == SelectionMode::Checkerboard;
}

std::mt19937& rng() {
    static thread_local std::mt19937 engine{std::random_device{}()};
    return engine;
}

int pickWeighted(std::vector<int> const& slots, std::vector<double> const& weights) {
    if (slots.empty()) {
        return -1;
    }
    try {
        std::discrete_distribution<size_t> dist(weights.begin(), weights.end());
        return slots[dist(rng())];
    } catch (...) {
        return slots.front();
    }
}

/// noRepeat only kicks in when the palette has 3+ eligible slots (2-slot
/// checkerboards / alternates need repeats by definition).
bool allowNoRepeat(bool noRepeat, size_t paletteSize) {
    return noRepeat && paletteSize > 2;
}

} // namespace

void HotbarShuffler::resetPatternState() {
    gClumpRemaining      = 0;
    gClumpSlot           = -1;
    gLastPickedSlot      = -1;
    gReassertSlot        = -1;
    gSnapBackFromSlot    = -1;
    gReassertTicksLeft   = 0;
    gHoldBuildActive     = false;
    gNeedsNetworkFlush   = false;
    gHasLastShuffledPos  = false;
    gLastShuffledPos     = BlockPos{};
}

void HotbarShuffler::setHoldBuildActive(bool active) { gHoldBuildActive = active; }

bool HotbarShuffler::isHoldBuildActive() { return gHoldBuildActive; }

void HotbarShuffler::flushNetworkSync(Player& player) {
    if (!Mod::getInstance().isShuffleEnabled() || !gNeedsNetworkFlush || !player.isLocalPlayer()) {
        gNeedsNetworkFlush = false;
        return;
    }
    int const slot = gReassertSlot >= 0      ? gReassertSlot
                     : gLastPickedSlot >= 0 ? gLastPickedSlot
                                            : player.getSelectedItemSlot();
    applySelectedSlot(player, slot, /*syncNetwork=*/true);
    gNeedsNetworkFlush = false;
}

void HotbarShuffler::requestReassert(int slot, int snapBackFrom) {
    if (slot < 0) {
        return;
    }
    gReassertSlot       = slot;
    gSnapBackFromSlot   = snapBackFrom;
    gReassertTicksLeft  = 4; // brief window for client snap-back only
    gNeedsNetworkFlush  = true;
}

void HotbarShuffler::reassertHeldSlot(Player& player) {
    if (!Mod::getInstance().isShuffleEnabled() || !player.isLocalPlayer()) {
        return;
    }
    int const slot = gReassertSlot >= 0 ? gReassertSlot : gLastPickedSlot;
    if (slot < 0) {
        return;
    }
    int const cur = player.getSelectedItemSlot();
    if (cur == slot) {
        return;
    }
    // Only fight the known pre-shuffle snap-back, never a manual scroll/number press.
    if (gSnapBackFromSlot >= 0 && cur != gSnapBackFromSlot && cur != slot) {
        gReassertSlot      = -1;
        gSnapBackFromSlot  = -1;
        gReassertTicksLeft = 0;
        gLastPickedSlot    = cur;
        gNeedsNetworkFlush = false;
        return;
    }
    applySelectedSlot(player, slot, /*syncNetwork=*/false);
}

void HotbarShuffler::onGameTick(Player& player) {
    if (!Mod::getInstance().isShuffleEnabled() || !player.isLocalPlayer()) {
        gReassertTicksLeft = 0;
        gReassertSlot      = -1;
        gSnapBackFromSlot  = -1;
        return;
    }
    if (gReassertTicksLeft <= 0) {
        return;
    }
    --gReassertTicksLeft;
    reassertHeldSlot(player);
    if (gReassertTicksLeft <= 0) {
        gReassertSlot     = -1;
        gSnapBackFromSlot = -1;
    }
}

bool HotbarShuffler::tryConsumePlacedPos(BlockPos const& placedPos) {
    // Same cell reported by both a GameMode hook and PlayerPlacedBlockEvent —
    // only shuffle once. Distinct cells (hold-to-place) must each advance.
    if (gHasLastShuffledPos && gLastShuffledPos == placedPos) {
        return false;
    }
    gHasLastShuffledPos = true;
    gLastShuffledPos    = placedPos;
    gLastShuffleTime    = Clock::now();
    return true;
}

bool HotbarShuffler::isNonFullBlockName(std::string_view name) {
    static constexpr std::string_view kNeedles[] = {
        "slab",
        "stairs",
        "door",
        "trapdoor",
        "button",
        "pressure_plate",
        "fence_gate",
        "fence",
        "wall",
        "carpet",
        "pane",
        "sign",
        "torch",
        "lantern",
        "chain",
        "flower",
        "sapling",
        "candle",
        "banner",
        "rail",
        "ladder",
        "vine",
        "snow_layer",
        "skull",
        "head",
        "pot",
        "coral_fan",
        "amethyst_bud",
        "carpet",
    };
    for (auto needle : kNeedles) {
        if (containsIgnoreCase(name, needle)) {
            return true;
        }
    }
    return false;
}

bool HotbarShuffler::isNonFullBlock(ItemStack const& item, ConfigData const& /*cfg*/) {
    auto const typeName = item.getTypeName();
    auto const rawName  = item.getRawNameId();
    if (isNonFullBlockName(typeName) || isNonFullBlockName(rawName)) {
        return true;
    }
    if (item.mBlock != nullptr) {
        auto const& blockName = item.mBlock->getTypeName();
        if (isNonFullBlockName(blockName)) {
            return true;
        }
        // Many partial blocks still report solid=true (stairs); name check is primary.
        // Non-solid blocks (carpet, flowers, etc.) are always treated as non-full.
        if (!item.mBlock->_isSolid()) {
            return true;
        }
        // BlockType bit as a secondary signal.
        if (!item.mBlock->getBlockType().mSolid) {
            return true;
        }
    }
    return false;
}

bool HotbarShuffler::isPlaceableBlock(ItemStack const& item, ConfigData const& cfg) {
    if (item.isNull() || !static_cast<bool>(item) || item.mCount == 0) {
        return false;
    }

    auto const typeName = item.getTypeName();
    auto const rawName  = item.getRawNameId();
    if (containsIgnoreCase(typeName, "bucket") || containsIgnoreCase(rawName, "bucket")) {
        return false;
    }

    bool placeable = item.mBlock != nullptr;
    if (!placeable) {
        Item const* itemDef = item.mItem.get();
        placeable           = itemDef != nullptr && itemDef->isBlockPlanterItem();
    }
    if (!placeable) {
        return false;
    }

    if (cfg.ignoreNonFullBlocks && isNonFullBlock(item, cfg)) {
        return false;
    }
    return true;
}

std::vector<int> HotbarShuffler::collectCandidates(Player& player, ConfigData const& cfg) {
    constexpr int    kHotbarSize = 9;
    auto&            inventory   = player.getInventory();
    std::vector<int> validSlots;
    validSlots.reserve(kHotbarSize);
    for (int slot = 0; slot < kHotbarSize; ++slot) {
        if (cfg.slotWeight(slot) <= 0.0f) {
            continue;
        }
        if (isPlaceableBlock(inventory.getItem(slot), cfg)) {
            validSlots.push_back(slot);
        }
    }
    return validSlots;
}

int HotbarShuffler::pickSlot(
    ConfigData const&       cfg,
    std::vector<int> const& candidates,
    BlockPos const&         placedPos,
    int                     previousSlot
) {
    if (candidates.empty()) {
        return -1;
    }
    if (candidates.size() == 1) {
        return candidates.front();
    }

    auto const mode = cfg.mode();

    // Checkerboard: deterministic from world coords; noRepeat (3+ palette only)
    // bumps to the next index when the pattern would repeat the last slot.
    if (mode == SelectionMode::Checkerboard) {
        int const n    = static_cast<int>(candidates.size());
        int const sum  = placedPos.x + placedPos.y + placedPos.z;
        int       idx  = ((sum % n) + n) % n;
        int       slot = candidates[static_cast<size_t>(idx)];
        if (allowNoRepeat(cfg.noRepeat, candidates.size()) && slot == previousSlot) {
            idx  = (idx + 1) % n;
            slot = candidates[static_cast<size_t>(idx)];
        }
        return slot;
    }

    if (mode == SelectionMode::VerticalGradient) {
        // Crisp left→right bands as Y goes from start (first active) to end (last active).
        float start = static_cast<float>(cfg.gradientStartY);
        float end   = static_cast<float>(cfg.gradientEndY);
        if (std::abs(end - start) < 0.001f) {
            end = start + 1.0f;
        }
        float t = (static_cast<float>(placedPos.y) - start) / (end - start);
        t       = std::clamp(t, 0.0f, 1.0f);

        int const n   = static_cast<int>(candidates.size());
        int       idx = static_cast<int>(std::floor(t * static_cast<float>(n)));
        if (idx >= n) {
            idx = n - 1;
        }
        int slot = candidates[static_cast<size_t>(idx)];
        if (allowNoRepeat(cfg.noRepeat, candidates.size()) && slot == previousSlot) {
            idx  = (idx + 1) % n;
            slot = candidates[static_cast<size_t>(idx)];
        }
        return slot;
    }

    if (mode == SelectionMode::OrganicNoise) {
        // Max-of-N: each eligible slot owns a shifted noise field; the highest
        // score wins. That yields coherent blobs (not salt-and-pepper bands).
        // Lower noiseScale → lower sample frequency → larger patches.
        float const freq = std::clamp(cfg.noiseScale, 0.05f, 1.0f) * 0.35f;
        float const fx   = static_cast<float>(placedPos.x) * freq;
        float const fy   = static_cast<float>(placedPos.y) * freq;
        float const fz   = static_cast<float>(placedPos.z) * freq;

        int   bestSlot  = candidates.front();
        float bestScore = -std::numeric_limits<float>::infinity();

        for (size_t i = 0; i < candidates.size(); ++i) {
            int const   slot = candidates[i];
            float const ox   = static_cast<float>(i) * 17.23f + 0.51f;
            float const oy   = static_cast<float>(i) * 9.71f + 3.17f;
            float const oz   = static_cast<float>(i) * 13.07f + 7.93f;

            float n = noise::perlin3(fx + ox, fy + oy, fz + oz) * 0.75f
                    + noise::perlin3(fx * 2.1f + ox + 40.0f, fy * 2.1f + oy, fz * 2.1f + oz + 40.0f)
                          * 0.25f;
            // Map to ~[0,1], then weight expands that slot's territory.
            float score = (n + 1.0f) * 0.5f * std::max(0.05f, cfg.slotWeight(slot));
            if (score > bestScore) {
                bestScore = score;
                bestSlot  = slot;
            }
        }
        // Intentionally ignore noRepeat — forcing a switch shreds blob edges.
        return bestSlot;
    }

    // Weighted Random
    std::vector<int>    pool;
    std::vector<double> weights;
    pool.reserve(candidates.size());
    weights.reserve(candidates.size());
    for (int slot : candidates) {
        float baseW = cfg.slotWeight(slot);
        if (baseW <= 0.0f) {
            continue;
        }
        if (allowNoRepeat(cfg.noRepeat, candidates.size()) && slot == previousSlot) {
            continue;
        }
        pool.push_back(slot);
        weights.push_back(static_cast<double>(baseW));
    }
    if (pool.empty()) {
        return candidates.front();
    }
    return pickWeighted(pool, weights);
}

void HotbarShuffler::applySelectedSlot(Player& player, int slot, bool syncNetwork) {
    if (auto* supplies = getPlayerInventory(player)) {
        supplies->selectSlot(slot, ContainerID::Inventory);
    }
    player.setSelectedSlot(slot);
    // sendInventory mid-hold cancels continue-build — defer until mouse release.
    if (syncNetwork && !gHoldBuildActive) {
        player.sendInventory(true);
    }
}

bool HotbarShuffler::prepareForPlace(Player& player, BlockPos const& placePos) {
    if (!Mod::getInstance().isShuffleEnabled() || !player.isLocalPlayer()) {
        return false;
    }

    ConfigData const cfg        = Mod::getInstance().config().snapshot();
    auto             validSlots = collectCandidates(player, cfg);
    if (validSlots.empty()) {
        return false;
    }

    auto& logger   = Mod::getInstance().getSelf().getLogger();
    int   selected = player.getSelectedItemSlot();

    auto applyQuiet = [&](int slot, char const* reason) -> bool {
        bool changed = selected != slot;
        if (changed) {
            applySelectedSlot(player, slot, /*syncNetwork=*/false);
        }
        gClumpSlot      = slot;
        gLastPickedSlot = slot;
        requestReassert(slot, selected);
        logger.info(
            "Prepare {} slot {} (was {}) | mode={} eligible={} @({}, {}, {})",
            reason,
            slot,
            selected,
            cfg.selectionMode,
            validSlots.size(),
            placePos.x,
            placePos.y,
            placePos.z
        );
        return changed;
    };

    // Active clump: force the clump slot before place (all modes).
    if (gClumpRemaining > 0 && gClumpSlot >= 0
        && std::find(validSlots.begin(), validSlots.end(), gClumpSlot) != validSlots.end()) {
        return applyQuiet(gClumpSlot, "clump");
    }

    // Weighted random: the slot chosen AFTER the previous place must be forced
    // BEFORE this place — the client often snaps selection back in between.
    if (!isPositionalMode(cfg)) {
        if (gLastPickedSlot >= 0
            && std::find(validSlots.begin(), validSlots.end(), gLastPickedSlot) != validSlots.end()) {
            return applyQuiet(gLastPickedSlot, "weighted-queue");
        }
        return false;
    }

    // Positional modes: select for THIS block position before origin().
    int const slot = pickSlot(cfg, validSlots, placePos, gLastPickedSlot);
    if (slot < 0) {
        return false;
    }
    return applyQuiet(slot, "positional");
}

void HotbarShuffler::onBlockPlaced(Player& player, BlockPos const& placedPos) {
    if (!Mod::getInstance().isShuffleEnabled() || !player.isLocalPlayer()) {
        return;
    }
    if (!tryConsumePlacedPos(placedPos)) {
        return;
    }

    ConfigData const cfg        = Mod::getInstance().config().snapshot();
    auto             validSlots = collectCandidates(player, cfg);
    auto&            logger     = Mod::getInstance().getSelf().getLogger();
    int const        selected   = player.getSelectedItemSlot();

    if (validSlots.empty()) {
        logger.debug("Shuffle skipped: no eligible hotbar slots");
        gClumpRemaining = 0;
        return;
    }

    // Positional: block already used the prepared slot. Queue clump / reassert only.
    if (isPositionalMode(cfg)) {
        int const keep = (gClumpSlot >= 0) ? gClumpSlot : selected;
        applySelectedSlot(player, keep, /*syncNetwork=*/false);
        requestReassert(keep, selected);
        gLastPickedSlot = keep;
        gClumpSlot      = keep;
        gClumpRemaining = std::max(0, cfg.clumpSize - 1);
        logger.debug(
            "Placed positional slot {} | mode={} clumpLeft={} @({}, {}, {})",
            keep,
            cfg.selectionMode,
            gClumpRemaining,
            placedPos.x,
            placedPos.y,
            placedPos.z
        );
        return;
    }

    // Clump keep for weighted.
    if (gClumpRemaining > 0 && gClumpSlot >= 0
        && std::find(validSlots.begin(), validSlots.end(), gClumpSlot) != validSlots.end()) {
        applySelectedSlot(player, gClumpSlot, /*syncNetwork=*/false);
        requestReassert(gClumpSlot, selected);
        --gClumpRemaining;
        gLastPickedSlot = gClumpSlot;
        logger.debug("Clump keep slot {} ({} left)", gClumpSlot, gClumpRemaining);
        return;
    }

    if (validSlots.size() == 1) {
        int only = validSlots.front();
        applySelectedSlot(player, only, /*syncNetwork=*/false);
        requestReassert(only, selected);
        gClumpSlot      = only;
        gClumpRemaining = std::max(0, cfg.clumpSize - 1);
        gLastPickedSlot = only;
        return;
    }

    // Weighted random: pick the slot for the *next* placement (applied in prepare).
    // Avoid sendInventory mid-hold; flushNetworkSync sends once on mouse release.
    int const nextSlot = pickSlot(cfg, validSlots, placedPos, gLastPickedSlot);
    if (nextSlot < 0) {
        return;
    }

    applySelectedSlot(player, nextSlot, /*syncNetwork=*/false);
    requestReassert(nextSlot, selected);
    gClumpSlot      = nextSlot;
    gClumpRemaining = std::max(0, cfg.clumpSize - 1);
    gLastPickedSlot = nextSlot;

    logger.info(
        "Shuffle {} -> {} | mode={} clump={} noRepeat={} ignoreNonFull={} eligible={} @({}, {}, {})",
        selected,
        nextSlot,
        cfg.selectionMode,
        cfg.clumpSize,
        cfg.noRepeat,
        cfg.ignoreNonFullBlocks,
        validSlots.size(),
        placedPos.x,
        placedPos.y,
        placedPos.z
    );
}

} // namespace shifted
