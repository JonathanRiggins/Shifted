#pragma once

#include <string_view>
#include <vector>

class BlockPos;
class ItemStack;
class Player;

namespace shifted {

struct ConfigData;

/// Hotbar selection for shuffle modes.
/// Positional modes (noise / gradient / checkerboard) select BEFORE place
/// so the block that lands in the world matches the pattern.
/// Weighted random selects AFTER place for the next placement.
class HotbarShuffler {
public:
    /// Sync the held slot for positional modes (and active clumps) before origin().
    /// Quiet by default (no sendInventory) so hold-to-place is not cancelled.
    /// @return true if the selected slot was changed.
    static bool prepareForPlace(Player& player, BlockPos const& placePos);

    /// After a successful place: roll the next slot for weighted mode, advance clump.
    static void onBlockPlaced(Player& player, BlockPos const& placedPos);

    /// Call after origin() so the game cannot snap the hotbar back to the pre-place slot.
    static void reassertHeldSlot(Player& player);

    /// Soft reassert for a few ticks when the client restores the old selection.
    /// Aborts if the player manually scrolls / presses a hotbar number.
    static void onGameTick(Player& player);

    /// Hold-to-place (continueBuildBlock) must never sendInventory mid-stream or the
    /// client aborts the build. Track the active hold so slot changes stay quiet.
    static void setHoldBuildActive(bool active);
    [[nodiscard]] static bool isHoldBuildActive();

    /// After mouse release: sync the final shuffled slot to the server (shuffle only).
    static void flushNetworkSync(Player& player);

    /// Dedup after-place callbacks (hook + PlayerPlacedBlockEvent) by block position.
    [[nodiscard]] static bool tryConsumePlacedPos(BlockPos const& placedPos);

    /// Clears clump / reassert / hold memory (also used when shuffle is toggled off).
    static void resetPatternState();

private:
    /// @param snapBackFrom Slot the client tends to restore after place; only that
    ///        snap is corrected. Any other selection is treated as player input.
    static void requestReassert(int slot, int snapBackFrom);
    [[nodiscard]] static bool isPlaceableBlock(ItemStack const& item, ConfigData const& cfg);
    [[nodiscard]] static bool isNonFullBlock(ItemStack const& item, ConfigData const& cfg);
    [[nodiscard]] static bool isNonFullBlockName(std::string_view name);

    [[nodiscard]] static std::vector<int> collectCandidates(Player& player, ConfigData const& cfg);

    static int pickSlot(
        ConfigData const&       cfg,
        std::vector<int> const& candidates,
        BlockPos const&         placedPos,
        int                     previousSlot
    );

    static void applySelectedSlot(Player& player, int slot, bool syncNetwork);
};

} // namespace shifted
