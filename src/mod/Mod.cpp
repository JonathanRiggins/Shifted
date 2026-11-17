#include "mod/Mod.h"

#include "mod/HotbarShuffler.h"
#include "mod/ModMenuIntegration.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/event/input/KeyInputEvent.h"
#include "ll/api/event/player/PlayerPlaceBlockEvent.h"
#include "ll/api/event/world/ClientLevelTickEvent.h"
#include "ll/api/input/KeyRegistry.h"
#include "ll/api/memory/Hook.h"
#include "ll/api/mod/RegisterHelper.h"
#include "ll/api/service/TargetedBedrock.h"

#include "mc/client/game/ClientInstance.h"
#include "mc/client/game/IClientInstance.h"
#include "mc/client/gui/GuiData.h"
#include "mc/client/player/LocalPlayer.h"
#include "mc/deps/core/math/Vec3.h"
#include "mc/world/Facing.h"
#include "mc/world/actor/player/Inventory.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/Container.h"
#include "mc/world/gamemode/GameMode.h"
#include "mc/world/gamemode/InteractionResult.h"
#include "mc/world/gamemode/SurvivalMode.h"
#include "mc/world/item/HandSlot.h"
#include "mc/world/item/Item.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/block/Block.h"

#include <chrono>
#include <optional>
#include <string>

namespace {

using Clock = std::chrono::steady_clock;
Clock::time_point gLastToggleTime{};

// Survival hooks often call into GameMode implementations — only the outermost
// hook should prepare/after so click vs hold and survival vs creative stay consistent.
thread_local int gPlaceHookDepth = 0;

struct PlaceHookGuard {
    PlaceHookGuard() { ++gPlaceHookDepth; }
    ~PlaceHookGuard() { --gPlaceHookDepth; }
    [[nodiscard]] bool outermost() const { return gPlaceHookDepth == 1; }
};

bool tryConsumeToggleWindow() {
    auto const now = Clock::now();
    if (now - gLastToggleTime < std::chrono::milliseconds(200)) {
        return false;
    }
    gLastToggleTime = now;
    return true;
}

bool looksLikePlaceableBlock(ItemStack const& item) {
    if (item.isNull() || !static_cast<bool>(item) || item.mCount == 0) {
        return false;
    }
    if (item.mBlock != nullptr) {
        return true;
    }
    Item const* def = item.mItem.get();
    return def != nullptr && def->isBlockPlanterItem();
}

::BlockPos placedPosFromUseOn(::BlockPos const& at, uchar face) {
    if (face < 6) {
        return at + Facing::DIRECTION()[face];
    }
    return at;
}

/// buildBlock / continueBuildBlock pass the hit block + face; the block that
/// lands in the world is either GameMode's snapped next cell or hit+face.
::BlockPos resolveBuildPlacePos(::GameMode& gm, ::BlockPos const& hitPos, uchar face) {
    auto& ctx = *gm.mBuildContext;
    // Hold / aligned placement: engine already snapped the destination cell.
    if (ctx.mHasBuildDirection) {
        return ctx.mNextBuildPos;
    }
    return placedPosFromUseOn(hitPos, face);
}

::BlockPos lastSuccessfulBuildPos(::GameMode& gm, ::BlockPos const& fallback) {
    auto& ctx = *gm.mBuildContext;
    if (ctx.mLastBuildBlockHadSuccessfulUse && ctx.mHasLastBuiltPosition) {
        return ctx.mLastBuiltBlockPosition;
    }
    return fallback;
}

/// Copy the currently selected hotbar stack into the useItemOn argument so
/// hold-to-place cannot keep using a stale cached ItemStack.
void syncItemFromSelected(::Player& player, ::ItemStack& item) {
    int const slot = player.getSelectedItemSlot();
    if (auto opt = player.getInventory().getItemNonConst(slot)) {
        item = *opt;
    }
}

void tryShuffleAfterPlace(::Player& player, ::BlockPos const& placedPos, char const* source) {
    if (!player.isLocalPlayer()) {
        return;
    }
    if (!shifted::Mod::getInstance().isShuffleEnabled()) {
        return;
    }
    shifted::Mod::getInstance().getSelf().getLogger().debug(
        "Place detected via {} at ({}, {}, {})",
        source,
        placedPos.x,
        placedPos.y,
        placedPos.z
    );
    shifted::HotbarShuffler::onBlockPlaced(player, placedPos);
}

} // namespace

namespace shifted {

Mod& Mod::getInstance() {
    static Mod instance;
    return instance;
}

void Mod::showToggleFeedback(::IClientInstance& client) const {
    if (!mConfig.snapshot().showFeedback) {
        return;
    }
    auto              gui     = client.getGuiData();
    std::string const message = mShuffleEnabled ? "Hotbar Shuffle: ON" : "Hotbar Shuffle: OFF";
    gui->setActionBarMessage(message, std::nullopt);
}

void Mod::toggleShuffle(IClientInstance* client) {
    if (!tryConsumeToggleWindow()) {
        return;
    }
    mShuffleEnabled = !mShuffleEnabled;
    getSelf().getLogger().info("Hotbar shuffle {}", mShuffleEnabled ? "ON" : "OFF");
    if (!mShuffleEnabled) {
        // Drop any pending reassert / sendInventory so scroll & number keys stay clean.
        HotbarShuffler::resetPatternState();
    }

    if (client) {
        showToggleFeedback(*client);
        return;
    }
    if (auto ci = ll::service::bedrock::getClientInstance()) {
        showToggleFeedback(*ci);
    }
}

void Mod::registerToggleKey() {
    auto const toggleKey = mConfig.snapshot().toggleKey;
    auto&      key       = ll::input::KeyRegistry::getInstance().getOrCreateKey(
        "toggle_shuffle",
        {toggleKey},
        true
    );

    key.registerButtonDownHandler(
        [this](::FocusImpact /*focus*/, ::IClientInstance& client) {
            if (!client.isInGameInputEnabled()) {
                return;
            }
            toggleShuffle(&client);
        },
        /*suspendable=*/true
    );
}

void Mod::registerKeyFallback() {
    mKeyListener = ll::event::EventBus::getInstance().emplaceListener<ll::event::KeyInputEvent>(
        [this](ll::event::KeyInputEvent& event) {
            if (!event.isDown() || event.keyCode() != mConfig.snapshot().toggleKey) {
                return;
            }
            auto client = ll::service::bedrock::getClientInstance();
            if (!client || !client->isInGameInputEnabled()) {
                return;
            }
            toggleShuffle(client.as_ptr());
        }
    );
}

void Mod::registerPlaceListeners() {
    // Fallback when a place path bypasses our GameMode hooks.
    mPlacedListener = ll::event::EventBus::getInstance().emplaceListener<ll::event::PlayerPlacedBlockEvent>(
        [](ll::event::PlayerPlacedBlockEvent& event) {
            tryShuffleAfterPlace(event.self(), event.pos(), "PlayerPlacedBlockEvent");
        }
    );
}

void Mod::registerTickListener() {
    // Reassert held slot for a few ticks after place — the client often snaps
    // selection back to the pre-place hotbar slot.
    mTickListener = ll::event::EventBus::getInstance().emplaceListener<ll::event::ClientLevelTickEvent>(
        [](ll::event::ClientLevelTickEvent&) {
            if (!Mod::getInstance().isShuffleEnabled()) {
                return;
            }
            auto client = ll::service::bedrock::getClientInstance();
            if (!client) {
                return;
            }
            if (LocalPlayer* lp = client->getLocalPlayer()) {
                HotbarShuffler::onGameTick(*lp);
            }
        }
    );
}

bool Mod::load() {
    getSelf().getLogger().info("Loading...");
    if (!mConfig.load(getSelf().getConfigDir())) {
        getSelf().getLogger().warn("Failed to load config; using defaults.");
    }
    auto const snap = mConfig.snapshot();
    getSelf().getLogger().info(
        "Config: toggleKey={}, mode={}, clump={}, noiseScale={}, noRepeat={}, ignoreNonFull={}",
        snap.toggleKey,
        snap.selectionMode,
        snap.clumpSize,
        snap.noiseScale,
        snap.noRepeat,
        snap.ignoreNonFullBlocks
    );
    registerToggleKey();
    return true;
}

bool Mod::enable() {
    getSelf().getLogger().info("Enabling...");
    mShuffleEnabled = false;
    registerKeyFallback();
    registerPlaceListeners();
    registerTickListener();
    registerModMenuScreen();
    getSelf().getLogger().info("Enabled. Press the toggle key in-world to turn Hotbar Shuffle on.");
    return true;
}

bool Mod::disable() {
    getSelf().getLogger().info("Disabling...");
    unregisterModMenuScreen();
    auto& bus = ll::event::EventBus::getInstance();
    if (mPlacedListener) {
        bus.removeListener(mPlacedListener);
        mPlacedListener.reset();
    }
    if (mKeyListener) {
        bus.removeListener(mKeyListener);
        mKeyListener.reset();
    }
    if (mTickListener) {
        bus.removeListener(mTickListener);
        mTickListener.reset();
    }
    mShuffleEnabled = false;
    return true;
}

} // namespace shifted

// ---- SurvivalMode (survival / adventure) ----

LL_AUTO_TYPE_INSTANCE_HOOK(
    ShiftedSurvivalStartBuildBlockHook,
    ll::memory::HookPriority::Normal,
    SurvivalMode,
    &SurvivalMode::$startBuildBlock,
    void,
    ::BlockPos const& pos,
    uchar             face,
    ::HandSlot const  handSlot
) {
    if (shifted::Mod::getInstance().isShuffleEnabled()) {
        shifted::HotbarShuffler::setHoldBuildActive(true);
    }
    origin(pos, face, handSlot);
}

LL_AUTO_TYPE_INSTANCE_HOOK(
    ShiftedSurvivalBuildBlockHook,
    ll::memory::HookPriority::Normal,
    SurvivalMode,
    &SurvivalMode::$buildBlock,
    bool,
    ::BlockPos const& pos,
    uchar             face,
    ::HandSlot const  handSlot,
    bool const        isSimTick
) {
    PlaceHookGuard guard;
    // Always prepare on buildBlock — nested under useItemOn still needs the
    // destination BlockPos (hit+face / mNextBuildPos), not the clicked block.
    ::BlockPos const placePos = resolveBuildPlacePos(*this, pos, face);
    if (handSlot == ::HandSlot::Mainhand) {
        shifted::HotbarShuffler::prepareForPlace(this->mPlayer, placePos);
    }
    bool const placed = origin(pos, face, handSlot, isSimTick);
    if (guard.outermost() && placed && handSlot == ::HandSlot::Mainhand
        && shifted::Mod::getInstance().isShuffleEnabled()) {
        ::BlockPos const built = lastSuccessfulBuildPos(*this, placePos);
        tryShuffleAfterPlace(this->mPlayer, built, "SurvivalMode::buildBlock");
        shifted::HotbarShuffler::reassertHeldSlot(this->mPlayer);
    }
    return placed;
}

LL_AUTO_TYPE_INSTANCE_HOOK(
    ShiftedSurvivalUseItemOnHook,
    ll::memory::HookPriority::Normal,
    SurvivalMode,
    &SurvivalMode::$useItemOn,
    ::InteractionResult,
    ::ItemStack&      item,
    ::BlockPos const& at,
    uchar             face,
    ::Vec3 const&     hit,
    ::HandSlot const  handSlot,
    ::Block const*    targetBlock,
    bool              isFirstEvent
) {
    PlaceHookGuard guard;
    ::BlockPos     placePos = resolveBuildPlacePos(*this, at, face);
    // Only touch the ItemStack / hotbar when shuffle is on — otherwise scroll and
    // number keys fight sendInventory / reassert from these hooks.
    if (handSlot == ::HandSlot::Mainhand && shifted::Mod::getInstance().isShuffleEnabled()) {
        if (guard.outermost() || !shifted::HotbarShuffler::isHoldBuildActive()) {
            syncItemFromSelected(this->mPlayer, item);
            if (looksLikePlaceableBlock(item)) {
                shifted::HotbarShuffler::prepareForPlace(this->mPlayer, placePos);
                syncItemFromSelected(this->mPlayer, item);
            }
        } else {
            syncItemFromSelected(this->mPlayer, item);
        }
    }
    bool const wasPlaceable = looksLikePlaceableBlock(item);
    auto       result       = origin(item, at, face, hit, handSlot, targetBlock, isFirstEvent);
    if (guard.outermost() && result.mSuccess && wasPlaceable && handSlot == ::HandSlot::Mainhand
        && shifted::Mod::getInstance().isShuffleEnabled()) {
        tryShuffleAfterPlace(this->mPlayer, placePos, "SurvivalMode::useItemOn");
        shifted::HotbarShuffler::reassertHeldSlot(this->mPlayer);
    }
    return result;
}

// ---- GameMode (creative + shared continue-build path) ----

LL_AUTO_TYPE_INSTANCE_HOOK(
    ShiftedGameModeStartBuildBlockHook,
    ll::memory::HookPriority::Normal,
    GameMode,
    &GameMode::$startBuildBlock,
    void,
    ::BlockPos const& pos,
    uchar             face,
    ::HandSlot        handSlot
) {
    if (shifted::Mod::getInstance().isShuffleEnabled()) {
        shifted::HotbarShuffler::setHoldBuildActive(true);
    }
    origin(pos, face, handSlot);
}

LL_AUTO_TYPE_INSTANCE_HOOK(
    ShiftedGameModeStopBuildBlockHook,
    ll::memory::HookPriority::Normal,
    GameMode,
    &GameMode::$stopBuildBlock,
    void
) {
    origin();
    if (shifted::Mod::getInstance().isShuffleEnabled()) {
        shifted::HotbarShuffler::setHoldBuildActive(false);
        shifted::HotbarShuffler::flushNetworkSync(this->mPlayer);
    } else {
        shifted::HotbarShuffler::setHoldBuildActive(false);
    }
}

LL_AUTO_TYPE_INSTANCE_HOOK(
    ShiftedGameModeBuildBlockHook,
    ll::memory::HookPriority::Normal,
    GameMode,
    &GameMode::$buildBlock,
    bool,
    ::BlockPos const& pos,
    uchar             face,
    ::HandSlot        handSlot,
    bool const        isSimTick
) {
    PlaceHookGuard guard;
    ::BlockPos const placePos = resolveBuildPlacePos(*this, pos, face);
    bool const       shuffle  = shifted::Mod::getInstance().isShuffleEnabled();
    if (shuffle && handSlot == ::HandSlot::Mainhand) {
        shifted::HotbarShuffler::prepareForPlace(this->mPlayer, placePos);
    }
    bool const placed = origin(pos, face, handSlot, isSimTick);
    if (shuffle && guard.outermost() && placed && handSlot == ::HandSlot::Mainhand) {
        ::BlockPos const built = lastSuccessfulBuildPos(*this, placePos);
        tryShuffleAfterPlace(this->mPlayer, built, "GameMode::buildBlock");
        shifted::HotbarShuffler::reassertHeldSlot(this->mPlayer);
    }
    return placed;
}

LL_AUTO_TYPE_INSTANCE_HOOK(
    ShiftedGameModeContinueBuildBlockHook,
    ll::memory::HookPriority::Normal,
    GameMode,
    &GameMode::$continueBuildBlock,
    void,
    ::BlockPos const& pos,
    uchar             face,
    ::HandSlot        handSlot,
    float             buildDelayScale
) {
    PlaceHookGuard   guard;
    bool const       shuffle  = shifted::Mod::getInstance().isShuffleEnabled();
    auto&            ctx      = *this->mBuildContext;
    ::BlockPos const before   = ctx.mHasLastBuiltPosition ? ::BlockPos(ctx.mLastBuiltBlockPosition)
                                                          : ::BlockPos::MIN();
    ::BlockPos const placePos = resolveBuildPlacePos(*this, pos, face);
    if (shuffle) {
        shifted::HotbarShuffler::setHoldBuildActive(true);
        if (handSlot == ::HandSlot::Mainhand) {
            shifted::HotbarShuffler::prepareForPlace(this->mPlayer, placePos);
        }
    }
    origin(pos, face, handSlot, buildDelayScale);
    if (shuffle && handSlot == ::HandSlot::Mainhand) {
        if (ctx.mHasLastBuiltPosition) {
            ::BlockPos const after = ctx.mLastBuiltBlockPosition;
            if (after != before) {
                tryShuffleAfterPlace(this->mPlayer, after, "GameMode::continueBuildBlock");
            }
        }
        shifted::HotbarShuffler::reassertHeldSlot(this->mPlayer);
    }
}

LL_AUTO_TYPE_INSTANCE_HOOK(
    ShiftedGameModeUseItemOnHook,
    ll::memory::HookPriority::Normal,
    GameMode,
    &GameMode::$useItemOn,
    ::InteractionResult,
    ::ItemStack&      item,
    ::BlockPos const& at,
    uchar             face,
    ::Vec3 const&     hit,
    ::HandSlot        handSlot,
    ::Block const*    targetBlock,
    bool              isFirstEvent
) {
    PlaceHookGuard guard;
    ::BlockPos     placePos = resolveBuildPlacePos(*this, at, face);
    bool const     shuffle  = shifted::Mod::getInstance().isShuffleEnabled();
    if (shuffle && handSlot == ::HandSlot::Mainhand) {
        if (guard.outermost() || !shifted::HotbarShuffler::isHoldBuildActive()) {
            syncItemFromSelected(this->mPlayer, item);
            if (looksLikePlaceableBlock(item)) {
                shifted::HotbarShuffler::prepareForPlace(this->mPlayer, placePos);
                syncItemFromSelected(this->mPlayer, item);
            }
        } else {
            syncItemFromSelected(this->mPlayer, item);
        }
    }
    bool const wasPlaceable = looksLikePlaceableBlock(item);
    auto       result       = origin(item, at, face, hit, handSlot, targetBlock, isFirstEvent);
    if (shuffle && guard.outermost() && result.mSuccess && wasPlaceable
        && handSlot == ::HandSlot::Mainhand) {
        tryShuffleAfterPlace(this->mPlayer, placePos, "GameMode::useItemOn");
        shifted::HotbarShuffler::reassertHeldSlot(this->mPlayer);
    }
    return result;
}

LL_REGISTER_MOD(shifted::Mod, shifted::Mod::getInstance());
