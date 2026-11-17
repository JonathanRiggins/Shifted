#include "mod/Config.h"

#include "ll/api/Config.h"

namespace shifted {

bool Config::load(std::filesystem::path const& configDir) {
    mConfigDir     = configDir;
    auto const path = configDir / "config.json";
    std::scoped_lock lock(mMutex);
    if (!ll::config::loadConfig(mData, path)) {
        return ll::config::saveConfig(mData, path);
    }
    // Clamp after load / migration.
    for (int i = 0; i < 9; ++i) {
        mData.setSlotWeight(i, mData.slotWeight(i));
    }
    if (mData.clumpSize < 1) mData.clumpSize = 1;
    if (mData.clumpSize > 8) mData.clumpSize = 8;
    if (mData.noiseScale < 0.05f) mData.noiseScale = 0.05f;
    if (mData.noiseScale > 1.0f) mData.noiseScale = 1.0f;
    if (mData.selectionMode < 0 || mData.selectionMode > 3) {
        mData.selectionMode = 0;
    }
    mData.version = 2;
    return true;
}

bool Config::save(std::filesystem::path const& configDir) const {
    std::scoped_lock lock(mMutex);
    return ll::config::saveConfig(mData, configDir / "config.json");
}

} // namespace shifted
