#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>

namespace bulbs {

struct Rgb {
    std::uint8_t red;
    std::uint8_t green;
    std::uint8_t blue;
};

using Colour = std::optional<Rgb>;

struct GlassTint {
    Rgb colour;
    std::uint8_t opacity;
};

enum class LampGroup { headlights, taillights };

struct Lighting {
    Colour front;
    Colour rear;
    std::optional<GlassTint> front_glass;
    std::optional<GlassTint> rear_glass;
};

struct GarageKey {
    std::uint64_t profile;
    std::uint64_t vehicle;
};

class LightingStore {
public:
    explicit LightingStore(std::filesystem::path directory);

    Lighting load(GarageKey key) const;
    bool save(GarageKey key, const Lighting& lighting) const;

private:
    std::filesystem::path record_path(GarageKey key) const;
    std::filesystem::path directory_;
};

class LightingEdit {
public:
    LightingEdit(GarageKey key, Lighting saved);

    void begin_picker(LampGroup group);
    void preview(Colour colour);
    void confirm_picker();
    void cancel_picker();
    void discard();

    Lighting visible() const;

    // Called after the stock paint save succeeds.
    bool save(const LightingStore& store);

private:
    struct Picker {
        LampGroup group;
        Colour colour;
    };

    GarageKey key_;
    Lighting saved_;
    Lighting pending_;
    std::optional<Picker> picker_;
};

} // namespace bulbs
