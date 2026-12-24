#include "beam_preview.h"

#include <windows.h>

#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <tuple>

namespace {

constexpr std::uintptr_t upload_rva = 0x10F6C40;
constexpr std::uintptr_t garage_getter_rva = 0x2DCAB0;
constexpr std::uintptr_t car_update_site_rva = 0x2A9436;
constexpr std::uintptr_t photo_update_site_rva = 0xDCF3EA;
constexpr std::uintptr_t car_model_offset = 0x118;
constexpr std::uintptr_t car_kind_offset = 0x4D08;
constexpr ULONGLONG vehicle_update_window_ms = 1500;
constexpr ULONGLONG photo_entry_window_ms = 5000;
constexpr std::size_t beam_stride = 0x40;
constexpr std::size_t preset_stride = 0xC0;
constexpr std::size_t mapping_stride = 24;
constexpr unsigned invalid_index = ~0u;

struct Rgb {
    float r, g, b;
};

struct PresetChange {
    std::uintptr_t preset;
    Rgb before;
    std::array<float, 2> daylight;
    unsigned references;
    bool rear;
    bool mixed_groups;
};

using Upload = void (*)(void*, void*);
using GarageGetter = unsigned (*)(void*);
using CarKey = std::tuple<std::uintptr_t, unsigned, unsigned>;

const FH2ModApi* platform = nullptr;
FH2Mod* mod = nullptr;
std::uintptr_t base = 0;
void* original_upload = nullptr;
void* original_garage_getter = nullptr;
std::atomic<std::uintptr_t> renderer{0};
std::atomic<std::uintptr_t> renderer_asset{0};
std::atomic<std::uintptr_t> editor_context{0};
std::atomic<std::uintptr_t> editor_car{0};
constexpr std::uint64_t no_colours = ~std::uint64_t{0};
std::atomic<std::uint64_t> packed_colours{no_colours};
std::atomic<unsigned> reported{0};
thread_local void* last_tinted_system = nullptr;
std::mutex garage_mutex;
std::map<CarKey, bulbs::Lighting> garage_colours;
std::uintptr_t garage_profile = 0;
unsigned garage_id = 0;
std::atomic<std::uintptr_t> driven_car{0};
std::atomic<ULONGLONG> driven_seen{0};
std::atomic<bool> reported_driving{false};
std::atomic<std::uintptr_t> photo_car{0};
std::atomic<ULONGLONG> photo_seen{0};
std::atomic<bool> reported_photo{false};

template <typename T>
bool read(std::uintptr_t address, T& data) {
    SIZE_T size = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                             &data, sizeof(data), &size) && size == sizeof(data);
}

template <typename T>
bool write(std::uintptr_t address, const T& data) {
    SIZE_T size = 0;
    return WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(address),
                              &data, sizeof(data), &size) && size == sizeof(data);
}

template <std::size_t N>
bool original_code_matches(const FH2ModApi& api, std::uintptr_t rva, const unsigned char (&expected)[N]) {
    unsigned char actual[sizeof(expected)]{};
    if (!read(base + rva, actual)) return false;
    if (std::memcmp(actual, expected, sizeof(actual)) == 0) return true;
    // Platform function hooks share a site. Verify the verified build's
    // original prologue on disk and let the platform check the live chain.
    if (actual[0] != 0xE9 || !api.game_dir || !*api.game_dir) return false;
    const auto path = std::filesystem::path(api.game_dir) / L"forza_durango_release_final.exe";
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER offset{};
    offset.QuadPart = rva - 0x1000 + 0x600;
    DWORD size = 0;
    const bool matches = SetFilePointerEx(file, offset, nullptr, FILE_BEGIN) &&
                         ReadFile(file, actual, sizeof(actual), &size, nullptr) &&
                         size == sizeof(actual) && std::memcmp(actual, expected, sizeof(actual)) == 0;
    CloseHandle(file);
    return matches;
}

struct Range {
    std::uintptr_t start, end;

    bool valid(std::size_t stride, std::size_t limit) const {
        return start && end >= start && (end - start) % stride == 0 &&
               (end - start) / stride <= limit;
    }

    std::uintptr_t record(unsigned index, std::size_t stride) const {
        return index < (end - start) / stride ? start + index * stride : 0;
    }
};

bool valid_renderer(std::uintptr_t car) {
    std::uintptr_t table = 0;
    return car && read(car, table) && (table == base + 0x2EC1450 || table == base + 0x2EC2B70);
}

bool find_renderer(std::uintptr_t vehicle, std::uintptr_t& result) {
    std::uintptr_t proxy = 0;
    if (!vehicle || !read(vehicle + 0x4D38, proxy) || !proxy) return false;
    if (valid_renderer(proxy)) {
        result = proxy;
        return true;
    }
    std::uintptr_t table = 0;
    return read(proxy, table) && table == base + 0x2EBEF68 &&
           read(proxy + 8, result) && valid_renderer(result);
}

bool player_car(std::uintptr_t car) {
    unsigned kind = 0;
    return car && read(car + car_kind_offset, kind) && kind == 0;
}

CarKey current_key(std::uintptr_t car) {
    unsigned model = 0;
    if (!garage_profile || !garage_id || !car || !read(car + car_model_offset, model) ||
        !model || model >= 100000) return {};
    return {garage_profile, garage_id, model};
}

unsigned read_garage(void* holder) {
    const unsigned value = reinterpret_cast<GarageGetter>(original_garage_getter)(holder);
    std::uintptr_t profile = 0;
    if (holder) read(reinterpret_cast<std::uintptr_t>(holder) + 8, profile);
    std::lock_guard lock(garage_mutex);
    garage_profile = profile;
    garage_id = value < 2000000000u ? value : 0;
    return value;
}

void observe_player(FH2Context* ctx, void*) {
    if (!player_car(ctx->rbx)) return;
    if (driven_car.exchange(ctx->rbx) != ctx->rbx) reported_driving = false;
    driven_seen = GetTickCount64();
}

void observe_photo_mode(FH2Context*, void*) {
    const auto now = GetTickCount64();
    if (now - photo_seen.load() >= vehicle_update_window_ms) {
        photo_car = now - driven_seen.load() < photo_entry_window_ms ? driven_car.load() : 0;
        reported_photo = false;
    }
    photo_seen = now;
}

std::optional<bulbs::LampGroup> lamp_group(std::uint16_t amount) {
    switch (amount) {
    case 13: // Headlight
    case 17: // High beam
    case 37: // Separate high beam
        return bulbs::LampGroup::headlights;
    case 0:  // Brake
    case 19: // Sequential brake
    case 32: // Taillight
    case 33: // Pulsed brake
    case 34: // Sequential brake segments
    case 35:
    case 36:
    case 69: // Combined tail and brake
        return bulbs::LampGroup::taillights;
    default:
        return {};
    }
}

std::uint64_t pack_colours(const bulbs::Lighting& colours) {
    const auto pack = [](const bulbs::Colour& colour) {
        if (!colour) return invalid_index;
        return unsigned(colour->red) | (unsigned(colour->green) << 8) | (unsigned(colour->blue) << 16);
    };
    return pack(colours.front) | (std::uint64_t{pack(colours.rear)} << 32);
}

std::size_t find_presets(std::uintptr_t system, std::uintptr_t car, std::uintptr_t expected_asset,
                         std::array<PresetChange, 32>& changes) {
    std::uintptr_t context = 0, manager = 0, backing = 0, asset = 0;
    Range instances{}, mappings{}, beams{}, presets{};
    if (!valid_renderer(car) || !read(car + 0x10, context) ||
        !read(context + 0x380, manager) || !read(manager + 8, backing) || backing != system ||
        !read(car + 0x1278, asset) || !asset || (expected_asset && asset != expected_asset) ||
        !read(asset + 0x4BE0, instances) || !instances.valid(8, 512) ||
        !read(manager + 0x28, mappings) || !mappings.valid(mapping_stride, 100000) ||
        !read(system, beams) || !beams.valid(beam_stride, 100000) ||
        !read(system + 0x38, presets) || !presets.valid(preset_stride, 100000)) return 0;

    std::array<unsigned, 32> seen{};
    std::size_t seen_count = 0;
    std::size_t count = 0;
    for (auto entry = instances.start; entry < instances.end && seen_count < seen.size(); entry += 8) {
        std::uintptr_t instance = 0;
        std::uint16_t type = 0;
        unsigned handle = invalid_index, light = invalid_index, preset_index = invalid_index;
        if (!read(entry, instance) || !read(instance + 4, type)) continue;
        const auto group = lamp_group(type);
        if (!group || !read(instance + 0x50, handle)) continue;
        const auto mapping = mappings.record(handle, mapping_stride);
        if (!mapping || !read(mapping, light)) continue;
        const auto record = beams.record(light, beam_stride);
        if (!record || !read(record + 0x30, preset_index)) continue;
        const auto preset = presets.record(preset_index, preset_stride);
        if (!preset) continue;

        bool duplicate = false;
        for (std::size_t i = 0; i < seen_count; ++i) duplicate |= seen[i] == light;
        if (duplicate) continue;
        seen[seen_count++] = light;

        std::size_t i = 0;
        while (i < count && changes[i].preset != preset) ++i;
        if (i == count) {
            changes[i].preset = preset;
            changes[i].rear = group == bulbs::LampGroup::taillights;
            if (!read(preset + 0x50, changes[i].before) || !read(preset + 0x9C, changes[i].daylight)) continue;
            ++count;
        }
        changes[i].mixed_groups |= changes[i].rear != (group == bulbs::LampGroup::taillights);
        ++changes[i].references;
    }
    return count;
}

float linear(unsigned channel) {
    const float value = static_cast<float>(channel) / 255.0f;
    return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
}

void upload_beams(void* system, void* graphics) {
    const auto original = reinterpret_cast<Upload>(original_upload);
    const auto address = reinterpret_cast<std::uintptr_t>(system);
    auto colours = packed_colours.load();
    std::array<PresetChange, 32> changes{};
    std::size_t count = 0;
    bool editor_tint = false;
    if (colours != no_colours) {
        const auto editor = editor_context.load();
        std::uintptr_t current = 0;
        if (editor && read(editor + 0x6F0, current) && current && current == editor_car.load()) {
            count = find_presets(address, renderer.load(), renderer_asset.load(), changes);
            editor_tint = count != 0;
        }
    }
    const auto now = GetTickCount64();
    const bool photo_tint = now - photo_seen.load() < vehicle_update_window_ms;
    if (!editor_tint && (photo_tint || now - driven_seen.load() < vehicle_update_window_ms)) {
        const auto car = photo_tint ? photo_car.load() : driven_car.load();
        std::uintptr_t presentation = 0;
        if (player_car(car) && find_renderer(car, presentation)) {
            colours = pack_colours(confirmed_car_colours(car));
            if (colours != no_colours) count = find_presets(address, presentation, 0, changes);
        }
    }
    std::size_t applied = 0;
    unsigned groups = 0;
    if (colours != no_colours) {
        for (std::size_t i = 0; i < count; ++i) {
            const auto& change = changes[i];
            const auto colour = static_cast<unsigned>(change.rear ? colours >> 32 : colours);
            if (change.mixed_groups || colour == invalid_index) continue;
            const Rgb tint{linear(colour & 255), linear((colour >> 8) & 255), linear((colour >> 16) & 255)};
            unsigned users = 0;
            // A preset with any other consumer is ineligible for a temporary tint.
            if (!read(change.preset + 0x30, users) || users != change.references ||
                !write(change.preset + 0x50, tint)) continue;
            constexpr std::array<float, 2> daylight{};
            if (editor_tint && !write(change.preset + 0x9C, daylight)) {
                write(change.preset + 0x50, change.before);
                continue;
            }
            groups |= change.rear ? 2u : 1u;
            changes[applied++] = change;
        }
    }

    if (applied || last_tinted_system == system) {
        constexpr std::uint8_t dirty = 1;
        write(address + 0x100, dirty);
        last_tinted_system = applied ? system : nullptr;
    }
    original(system, graphics);
    for (std::size_t i = 0; i < applied; ++i) {
        write(changes[i].preset + 0x50, changes[i].before);
        if (editor_tint) write(changes[i].preset + 0x9C, changes[i].daylight);
    }
    if (!groups) return;
    if (editor_tint) {
        const unsigned first = groups & ~reported.fetch_or(groups);
        if (first & 1) platform->log(mod, "Uploaded recoloured headlight beams for the Paint Car preview vehicle.");
        if (first & 2) platform->log(mod, "Uploaded recoloured taillight beams for the Paint Car preview vehicle.");
    } else if (photo_tint) {
        if (!reported_photo.exchange(true)) platform->log(mod, "Applied the confirmed lamp colours in Photo Mode.");
    } else if (!reported_driving.exchange(true)) {
        platform->log(mod, "Applied the confirmed lamp colours to the driven garage vehicle.");
    }
}

} // namespace

bool install_beam_preview(const FH2ModApi& api, FH2Mod* handle, const void* image) {
    platform = &api;
    mod = handle;
    base = reinterpret_cast<std::uintptr_t>(image);
    constexpr unsigned char upload_bytes[]{0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55};
    constexpr unsigned char garage_bytes[]{0x40, 0x53, 0x48, 0x83, 0xEC, 0x40, 0x48, 0xC7};
    constexpr unsigned char update_bytes[]{0x48, 0x83, 0xBB, 0x80, 0x4F, 0x00, 0x00, 0x00};
    constexpr unsigned char photo_bytes[]{0x48, 0x8B, 0xF9, 0x8B, 0x89, 0x94, 0x11, 0x00, 0x00};
    if (!original_code_matches(api, upload_rva, upload_bytes)) {
        api.log(handle, "Headlight beam preview was disabled because its upload code could not be verified.");
        return false;
    }
    const bool upload_ready = api.hook_function(handle, "Car lamp beam upload",
        reinterpret_cast<void*>(base + upload_rva), reinterpret_cast<void*>(upload_beams), &original_upload) != nullptr;
    if (upload_ready && original_code_matches(api, garage_getter_rva, garage_bytes) &&
        original_code_matches(api, car_update_site_rva, update_bytes)) {
        auto* garage = api.hook_function(handle, "Owned garage vehicle identity",
            reinterpret_cast<void*>(base + garage_getter_rva), reinterpret_cast<void*>(read_garage),
            &original_garage_getter);
        if (garage && api.hook_instruction(handle, "Driven vehicle for lamp colours",
                reinterpret_cast<void*>(base + car_update_site_rva), observe_player, nullptr)) {
            if (!original_code_matches(api, photo_update_site_rva, photo_bytes) ||
                !api.hook_instruction(handle, "Photo Mode vehicle for lamp colours",
                    reinterpret_cast<void*>(base + photo_update_site_rva), observe_photo_mode, nullptr)) {
                api.log(handle, "Photo Mode lamp colours are unavailable because its update hook could not be verified.");
            }
            return true;
        }
    }
    api.log(handle, "Free-roam lamp colours are unavailable because the garage identity or player car hook could not be verified.");
    return upload_ready;
}

void set_beam_preview(std::uintptr_t context, std::uintptr_t car, const bulbs::Lighting& colours) {
    std::uintptr_t actual = 0, asset = 0;
    if ((!colours.front && !colours.rear) || !context || !car ||
        !find_renderer(car, actual) || !read(actual + 0x1278, asset) || !asset) {
        clear_beam_preview();
        return;
    }
    editor_context = context;
    editor_car = car;
    renderer_asset = asset;
    renderer = actual;
    packed_colours = pack_colours(colours);
}

bulbs::Lighting confirmed_car_colours(std::uintptr_t car) {
    std::lock_guard lock(garage_mutex);
    const auto found = garage_colours.find(current_key(car));
    return found == garage_colours.end() ? bulbs::Lighting{} : found->second;
}

void remember_car_colours(std::uintptr_t car, const bulbs::Lighting& colours) {
    bool associated = false;
    {
        std::lock_guard lock(garage_mutex);
        const auto key = current_key(car);
        if (key != CarKey{}) {
            if (colours.front || colours.rear) garage_colours[key] = colours;
            else garage_colours.erase(key);
            reported_driving = false;
            associated = true;
        }
    }
    platform->log(mod, associated
        ? "Updated the lamp colours for the active owned garage vehicle."
        : "Kept the lamp colours in the editor because the active garage vehicle was not identified.");
}

void clear_beam_preview() {
    packed_colours = no_colours;
    renderer = 0;
    renderer_asset = 0;
    editor_context = 0;
    editor_car = 0;
    reported = 0;
}
