#pragma once

#include <array>
#include <filesystem>
#include <mutex>
#include <string>

namespace shifted {

enum class SelectionMode : int {
    WeightedRandom   = 0,
    OrganicNoise     = 1,
    VerticalGradient = 2,
    Checkerboard     = 3,
};

/// Persistable preferences (LeviLamina reflection requires an aggregate + version).
struct ConfigData {
    int version = 2;

    int  toggleKey    = 'R';
    bool showFeedback = true;

    // Category 1 — per-slot weights (0 = locked / excluded). Index 0 = hotbar slot 1.
    float slotWeight1 = 1.0f;
    float slotWeight2 = 1.0f;
    float slotWeight3 = 1.0f;
    float slotWeight4 = 1.0f;
    float slotWeight5 = 1.0f;
    float slotWeight6 = 1.0f;
    float slotWeight7 = 1.0f;
    float slotWeight8 = 1.0f;
    float slotWeight9 = 1.0f;

    bool ignoreNonFullBlocks = false;

    // Category 2 — distribution
    int  selectionMode = static_cast<int>(SelectionMode::WeightedRandom);
    bool noRepeat      = false;
    int  clumpSize     = 1;   // 1–8
    float noiseScale   = 0.2f; // 0.05–1.0

    // Category 3 — vertical gradient
    int gradientStartY = 64;
    int gradientEndY   = 128;

    [[nodiscard]] float slotWeight(int hotbarIndex) const {
        switch (hotbarIndex) {
        case 0:  return slotWeight1;
        case 1:  return slotWeight2;
        case 2:  return slotWeight3;
        case 3:  return slotWeight4;
        case 4:  return slotWeight5;
        case 5:  return slotWeight6;
        case 6:  return slotWeight7;
        case 7:  return slotWeight8;
        case 8:  return slotWeight9;
        default: return 0.0f;
        }
    }

    void setSlotWeight(int hotbarIndex, float value) {
        value = value < 0.0f ? 0.0f : (value > 10.0f ? 10.0f : value);
        switch (hotbarIndex) {
        case 0: slotWeight1 = value; break;
        case 1: slotWeight2 = value; break;
        case 2: slotWeight3 = value; break;
        case 3: slotWeight4 = value; break;
        case 4: slotWeight5 = value; break;
        case 5: slotWeight6 = value; break;
        case 6: slotWeight7 = value; break;
        case 7: slotWeight8 = value; break;
        case 8: slotWeight9 = value; break;
        default: break;
        }
    }

    [[nodiscard]] SelectionMode mode() const {
        int m = selectionMode;
        if (m < 0 || m > 3) {
            return SelectionMode::WeightedRandom;
        }
        return static_cast<SelectionMode>(m);
    }
};

class Config {
public:
    [[nodiscard]] ConfigData snapshot() const {
        std::scoped_lock lock(mMutex);
        return mData;
    }

    [[nodiscard]] ConfigData& dataUnlocked() { return mData; }

    template <class Fn>
    void modify(Fn&& fn) {
        std::scoped_lock lock(mMutex);
        fn(mData);
    }

    bool load(std::filesystem::path const& configDir);
    bool save(std::filesystem::path const& configDir) const;

    void setConfigDir(std::filesystem::path dir) { mConfigDir = std::move(dir); }
    [[nodiscard]] std::filesystem::path const& configDir() const { return mConfigDir; }

private:
    mutable std::mutex      mMutex;
    ConfigData              mData{};
    std::filesystem::path   mConfigDir;
};

} // namespace shifted
