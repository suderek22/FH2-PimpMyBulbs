#include "beam_preview.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <tuple>

namespace {

constexpr std::uintptr_t upload_rva = 0x10F6C40;
constexpr std::uintptr_t glow_upload_rva = 0x10F6970;
constexpr std::uintptr_t garage_getter_rva = 0x2DCAB0;
constexpr std::uintptr_t car_update_site_rva = 0x2A9436;
constexpr std::uintptr_t photo_update_site_rva = 0xDCF3EA;
constexpr std::uintptr_t pause_update_site_rva = 0xDCE672;
constexpr std::uintptr_t car_model_offset = 0x118;
constexpr std::uintptr_t car_kind_offset = 0x4D08;
constexpr ULONGLONG vehicle_update_window_ms = 1500;
constexpr ULONGLONG menu_entry_window_ms = 5000;
constexpr std::size_t light_stride = 0x40;
constexpr std::size_t mapping_stride = 24;
constexpr std::size_t max_lamp_instances = 512;
constexpr unsigned invalid_index = ~0u;

struct Rgb {
    float r, g, b;
};

struct PresetChange {
    std::uintptr_t preset;
    Rgb before;
    std::array<Rgb, 3> glow_layers;
    std::array<float, 2> daylight;
    unsigned references;
    bool rear;
    bool mixed_groups;
};

struct LightLayout {
    std::size_t manager, mapping, records, presets, stride;
    std::size_t preset_index, colour, daylight, users;
    unsigned preset_index_mask;
};

constexpr LightLayout beam_layout{8, 0, 0, 0x38, 0xC0, 0x30, 0x50, 0x9C, 0x30, invalid_index};
// GlowColour is copied from the parsed glow descriptor into the native preset.
constexpr LightLayout glow_layout{0x18, 4, 0x678, 0x6B0, 0x120, 0xC, 0x10, 0x44, 0xEC, 0x7FFF};
constexpr std::array<std::size_t, 3> glow_layer_offsets{0x58, 0x88, 0xB4};

using Upload = void (*)(void*, void*);
using GarageGetter = unsigned (*)(void*);
using CarKey = std::tuple<std::uintptr_t, unsigned, unsigned>;

const FH2ModApi* platform = nullptr;
FH2Mod* mod = nullptr;
std::uintptr_t base = 0;
void* original_upload = nullptr;
void* original_glow_upload = nullptr;
void* original_garage_getter = nullptr;
std::atomic<std::uintptr_t> renderer{0};
std::atomic<std::uintptr_t> renderer_asset{0};
std::atomic<std::uintptr_t> editor_context{0};
std::atomic<std::uintptr_t> editor_car{0};
constexpr std::uint64_t no_colours = ~std::uint64_t{0};
std::atomic<std::uint64_t> packed_colours{no_colours};
std::atomic<unsigned> reported{0};
std::atomic<unsigned> reported_glow{0};
std::atomic<unsigned> reported_shared_glow{0};
thread_local void* last_tinted_system = nullptr;
std::mutex garage_mutex;
std::map<CarKey, bulbs::Lighting> garage_colours;
std::optional<bulbs::LightingStore> lighting_store;
std::uint64_t saved_profile = 0;
std::uintptr_t garage_profile = 0;
unsigned garage_id = 0;
std::atomic<std::uintptr_t> driven_car{0};
std::atomic<ULONGLONG> driven_seen{0};
std::atomic<bool> reported_driving{false};
struct MenuVehicle {
    std::atomic<std::uintptr_t> car{0};
    std::atomic<ULONGLONG> seen{0};
};
MenuVehicle photo, pause;
std::atomic<bool> reported_photo{false};
std::atomic<bool> reported_pause{false};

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

enum class GlassModel { front, rear, centre_brake, other };

struct GameString {
    std::array<char, 16> storage;
    std::size_t length, capacity;
};

GlassModel glass_model(std::uintptr_t model) {
    std::uintptr_t table = 0;
    GameString path{};
    if (!read(model, table) || table != base + 0x2EA8B68 ||
        !read(model + 8, path) || !path.length || path.length > 255 ||
        path.capacity < path.length || path.capacity < 16) return GlassModel::other;

    std::uintptr_t chars = 0;
    std::memcpy(&chars, path.storage.data(), sizeof(chars));
    std::array<char, 256> buffer{};
    SIZE_T size = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(chars),
                           buffer.data(), path.length, &size) || size != path.length) return GlassModel::other;

    for (std::size_t i = 0; i < path.length; ++i) {
        buffer[i] = buffer[i] == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(buffer[i])));
    }
    const std::string_view model_path(buffer.data(), path.length);
    const auto slash = model_path.find_last_of('/');
    if (slash == std::string_view::npos) return GlassModel::other;
    const auto name = model_path.substr(slash + 1);
    const auto separator = name.find_first_of("_.");
    const auto part = name.substr(0, separator);
    if (model_path.find("/primarylights/") != std::string_view::npos &&
        (part == "glasslhl" || part == "glassrhl")) return GlassModel::front;
    if (model_path.find("/secondarylights/") == std::string_view::npos) return GlassModel::other;
    if (part == "glassctl" || part == "glasschmsl") return GlassModel::centre_brake;
    if (part == "glassltl" || part == "glassrtl" || part == "glasstaillightcustom") return GlassModel::rear;
    return GlassModel::other;
}

std::uintptr_t model_list_head(std::uintptr_t part) {
    std::uintptr_t table = 0, list_getter = 0, head = 0;
    if (!read(part, table) || !read(table + 0x38, list_getter)) return 0;
    // Both accessors are leaf functions. Follow only the two verified
    // list layouts without invoking a game virtual function on the UI thread.
    if (list_getter == base + 0x11940A0) read(part + 0x98, head);
    if (list_getter == base + 0x11940D0) {
        std::uintptr_t active = 0;
        if (read(part + 0xA0, active) && active) read(active + 8, head);
    }
    return head;
}

template <typename Callback>
void each_glass_model(std::uintptr_t asset, Callback callback) {
    Range parts{};
    if (!read(asset + 0x340, parts) || !parts.valid(sizeof(std::uintptr_t), 64)) return;
    for (auto entry = parts.start; entry < parts.end; entry += sizeof(std::uintptr_t)) {
        std::uintptr_t part = 0, node = 0;
        if (!read(entry, part)) continue;
        const auto head = model_list_head(part);
        if (!head || !read(head, node)) continue;
        for (unsigned i = 0; node && node != head && i < 256; ++i) {
            std::uintptr_t model = 0;
            if (read(node + 0x10, model)) {
                const auto group = glass_model(model);
                if (group != GlassModel::other) callback(model, group);
            }
            if (!read(node, node)) break;
        }
    }
}

constexpr std::uintptr_t model_colour_override_rva = 0x11B61E0;
constexpr std::uintptr_t material_slot_rva = 0x13F0860;
constexpr std::uintptr_t ensure_material_parameter_rva = 0x10BE220;
constexpr std::uintptr_t remove_material_parameter_rva = 0x10E4470;
constexpr unsigned opacity_parameter = 0xC20EBA8D; // OpacityA_floatVal
constexpr unsigned glass_colour_parameter = 0x1925D9BF; // GlassColorColorParam
constexpr unsigned seed_parameter = 0x66D3EA8B; // PimpMyBulbsLensMaterial
constexpr float default_glass_opacity = 0.02f;
constexpr float painted_glass_opacity = 0.55f;
bool glass_materials_ready = false;

float linear(unsigned channel);

template <std::size_t N>
GameString long_game_string(const char (&name)[N]) {
    static_assert(N > 16);
    GameString text{{}, N - 1, N - 1};
    const char* chars = name;
    std::memcpy(text.storage.data(), &chars, sizeof(chars));
    return text;
}

void remove_material_parameter(std::uintptr_t material, int type, unsigned hash) {
    using RemoveParameter = void (*)(void*, int, unsigned);
    reinterpret_cast<RemoveParameter>(base + remove_material_parameter_rva)(
        reinterpret_cast<void*>(material), type, hash);
}

bool glass_material_key(const GameString& name) {
    if (name.length < 4 || name.length > 255 || name.capacity < name.length) return false;
    if (name.capacity < 16) return std::memcmp(name.storage.data(), "gls_", 4) == 0;
    std::uintptr_t chars = 0;
    std::memcpy(&chars, name.storage.data(), sizeof(chars));
    std::array<char, 4> prefix{};
    return read(chars, prefix) && std::memcmp(prefix.data(), "gls_", prefix.size()) == 0;
}

std::uintptr_t material_parameter(std::uintptr_t material, unsigned type, unsigned hash) {
    Range parameters{};
    if (!material || !read(material + 0x60 + type * 0x18, parameters) || !parameters.valid(16, 128)) return 0;
    for (auto entry = parameters.start; entry < parameters.end; entry += 16) {
        std::uintptr_t parameter = 0, value = 0;
        unsigned name = 0;
        if (read(entry, parameter) && read(parameter + 8, name) &&
            name == hash && read(parameter + 0x10, value)) return value;
    }
    return 0;
}

struct GlassMaterialSlot {
    std::uintptr_t stock = 0;
    std::uintptr_t override_slot = 0;
};

GlassMaterialSlot find_glass_material(std::uintptr_t model, const GameString* key) {
    std::uintptr_t instance = 0, definition = 0, entries = 0, stock = 0;
    Range overrides{};
    if (!read(model + 0x28, instance) || !instance || !read(instance + 0x48, definition) || !definition ||
        !read(definition + 0x98, entries) || !entries ||
        !read(instance + 0x78, overrides) || !overrides.valid(0x78, 512)) return {};
    using FindSlot = std::size_t (*)(void*, const GameString*);
    const auto index = reinterpret_cast<FindSlot>(base + material_slot_rva)(reinterpret_cast<void*>(instance), key);
    if (index >= (overrides.end - overrides.start) / 0x78 ||
        !read(entries + index * 0x1A0 + 0x88, stock) || !stock) return {};
    return {stock, overrides.start + index * 0x78};
}

bool apply_glass_opacity(GlassMaterialSlot slot, float opacity, bool& changed) {
    std::uintptr_t material = 0;
    if (!read(slot.override_slot, material) || !material || material == slot.stock) return false;

    std::uintptr_t table = 0, dirty = 0;
    if (!read(material, table) || !read(table + 0x28, dirty) ||
        dirty < base + 0x1000 || dirty >= base + 0x1DB4000) return false;
    using EnsureParameter = bool (*)(void*, int, unsigned);
    const auto stock_value = material_parameter(slot.stock, 1, opacity_parameter);
    auto value = material_parameter(material, 1, opacity_parameter);
    if (stock_value && value == stock_value) {
        // The native material clone can still reference the stock parameter.
        // Detach that reference from the private material before creating its value.
        remove_material_parameter(material, 1, opacity_parameter);
        value = 0;
    }
    if (!value) {
        reinterpret_cast<EnsureParameter>(base + ensure_material_parameter_rva)(
            reinterpret_cast<void*>(material), 1, opacity_parameter);
        value = material_parameter(material, 1, opacity_parameter);
    }
    float current = 0;
    if (!value || value == stock_value || !read(value, current)) return false;
    if (current == opacity) return true;
    if (!write(value, opacity)) return false;
    reinterpret_cast<void (*)(void*, bool)>(dirty)(reinterpret_cast<void*>(material), true);
    changed = true;
    return true;
}

void refresh_glass_model(std::uintptr_t model) {
    std::uintptr_t table = 0, self = 0, scene = 0, owner = 0, is_visible = 0;
    std::uint16_t active = 0, model_mask = 0;
    std::uint8_t alternate = 0;
    if (!read(model, table) || table != base + 0x2EA8B68 ||
        !read(model + 0x588, self) || !self || self + 0x10 != model ||
        !read(model + 0x318, scene) || !scene || !read(scene + 0x40, owner) || !owner ||
        !read(owner + 0xA0, active) || !read(model + 0x1C2, model_mask) ||
        !read(model + 0x330, alternate) || !read(table + 0xC0, is_visible) ||
        is_visible < base + 0x1000 || is_visible >= base + 0x1DB4000) return;
    const auto mask = static_cast<std::uint16_t>(active & model_mask);
    if (!mask) return;
    // Match CarRenderModel11's user-colour invalidation for both draw groups.
    constexpr std::array<std::uintptr_t, 2> passes{0xE3C, 0xE64};
    constexpr std::array<std::uintptr_t, 2> masks{0xE24, 0xE4C};
    for (std::size_t i = 0; i < passes.size(); ++i) {
        unsigned pass = 0;
        std::uint16_t queued = 0;
        if (!read(owner + passes[i], pass) || pass > 1 || !read(owner + masks[i], queued)) continue;
        if (pass == 0 ? !reinterpret_cast<bool (*)(void*)>(is_visible)(reinterpret_cast<void*>(model))
                      : !alternate) continue;
        write(owner + masks[i], static_cast<std::uint16_t>(queued | mask));
        write(model + 0x350 + pass * sizeof(unsigned), 1u);
    }
}

void apply_glass_colours(std::uintptr_t system, std::uintptr_t presentation,
                         std::uintptr_t expected_asset, std::uint64_t colours, bool editor) {
    if (!glass_materials_ready) return;
    std::uintptr_t context = 0, manager = 0, lights = 0, asset = 0;
    if (!valid_renderer(presentation) || !read(presentation + 0x10, context) ||
        !read(context + 0x380, manager) || !read(manager + 8, lights) || lights != system ||
        !read(presentation + 0x1278, asset) || !asset ||
        (expected_asset && expected_asset != asset)) return;
    struct GlassState {
        std::uintptr_t asset = 0;
        std::uint64_t applied = no_colours;
        std::uint64_t requested = no_colours;
        ULONGLONG next_retry = 0;
        unsigned pending = 0;
        bool reported = false;
    };
    static thread_local GlassState editor_state, driven_state;
    auto& state = editor_state.asset == asset ? editor_state :
                  driven_state.asset == asset ? driven_state :
                  editor ? editor_state : driven_state;
    if (asset != state.asset) state = {asset};
    if (colours == no_colours && state.applied == no_colours && !state.pending) return;
    const auto now = GetTickCount64();
    if (colours == state.requested && now < state.next_retry) return;
    state.requested = colours;
    // The renderer can rebuild its lens instances and discard private
    // overrides without changing either the car asset or the saved swatch.
    state.next_retry = now + 250;

    // This helper is called by the stock car user-colour path. It clones the
    // selected model's material on its first override, then updates the named vector.
    static constexpr char parameter_name[] = "GlassColorColorParam";
    static constexpr char seed_name[] = "PimpMyBulbsLensMaterial";
    const auto parameter = long_game_string(parameter_name);
    const auto seed = long_game_string(seed_name);
    using Override = bool (*)(void*, const void*, const GameString*, const float*);
    const auto set_colour = reinterpret_cast<Override>(base + model_colour_override_rva);
    unsigned groups = 0;
    unsigned attempted_groups = 0;
    unsigned failed_groups = 0;
    each_glass_model(asset, [&](std::uintptr_t model, GlassModel group) {
        const unsigned shift = group == GlassModel::front ? 0u : 32u;
        const unsigned group_bit = shift ? 2u : 1u;
        const auto requested = static_cast<unsigned>(colours >> shift);
        if (requested == invalid_index && requested == static_cast<unsigned>(state.applied >> shift) &&
            !(state.pending & group_bit)) return;
        std::uintptr_t instance = 0, definition = 0, entries = 0, names = 0;
        std::size_t draw_count = 0, name_count = 0;
        if (!read(model + 0x28, instance) || !instance || !read(instance + 0x48, definition) || !definition ||
            !read(definition + 0x98, entries) || !entries || !read(definition + 0xA0, draw_count) ||
            draw_count > 256 || !read(definition + 0xD8, names) || !names ||
            !read(definition + 0xE0, name_count) || name_count > 256) return;
        std::array<bool, 256> seen{};
        bool model_changed = false;
        for (std::size_t i = 0; i < draw_count; ++i) {
            std::uint16_t name = 0;
            if (!read(entries + i * 0x1A0 + 0x120, name) || name >= name_count || seen[name]) continue;
            seen[name] = true;
            const auto address = names + name * 0x38 + 8;
            GameString material{};
            if (!read(address, material) || !glass_material_key(material) ||
                (material.length == 10 && material.capacity == 15 &&
                 std::memcmp(material.storage.data(), "gls_opaque", 10) == 0)) continue;
            const auto* key = reinterpret_cast<const GameString*>(address);
            const auto slot = find_glass_material(model, key);
            if (!slot.stock) continue;
            attempted_groups |= group_bit;

            alignas(16) std::array<float, 4> rgba{1.0f, 1.0f, 1.0f, 1.0f};
            std::uintptr_t material_override = 0;
            read(slot.override_slot, material_override);
            if (!material_override || material_override == slot.stock) {
                if (requested == invalid_index) continue;
                // Create the override with an unbound name before touching
                // any shader parameter that may still belong to the stock material.
                set_colour(reinterpret_cast<void*>(model), key, &seed, rgba.data());
                if (!read(slot.override_slot, material_override) || !material_override ||
                    material_override == slot.stock) {
                    failed_groups |= group_bit;
                    continue;
                }
                remove_material_parameter(material_override, 3, seed_parameter);
            }
            float opacity = default_glass_opacity;
            const auto stock_colour = material_parameter(slot.stock, 3, glass_colour_parameter);
            if (stock_colour && material_parameter(material_override, 3, glass_colour_parameter) == stock_colour) {
                remove_material_parameter(material_override, 3, glass_colour_parameter);
            }
            if (requested == invalid_index) {
                const auto stock_opacity = material_parameter(slot.stock, 1, opacity_parameter);
                if (stock_colour) read(stock_colour, rgba);
                if (stock_opacity) read(stock_opacity, opacity);
            } else {
                rgba = {linear(requested & 255), linear((requested >> 8) & 255),
                        linear((requested >> 16) & 255), 1.0f};
                opacity = painted_glass_opacity;
            }
            const auto colour_value = material_parameter(material_override, 3, glass_colour_parameter);
            std::array<float, 4> current{};
            if (!colour_value || !read(colour_value, current) || current != rgba) {
                model_changed |= set_colour(reinterpret_cast<void*>(model), key, &parameter, rgba.data());
            }
            if (apply_glass_opacity(slot, opacity, model_changed)) groups |= group_bit;
            else failed_groups |= group_bit;
        }
        if (model_changed) refresh_glass_model(model);
    });
    if (attempted_groups & 1) state.applied = (state.applied & 0xFFFFFFFF00000000ull) | static_cast<unsigned>(colours);
    if (attempted_groups & 2) state.applied = (state.applied & 0xFFFFFFFFull) | (colours & 0xFFFFFFFF00000000ull);
    state.pending = (state.pending & ~attempted_groups) | failed_groups;
    if (groups && !state.reported) {
        state.reported = true;
        platform->log(mod, "Applied the lamp swatch to the selected car's glass.");
    }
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

bulbs::GarageKey storage_key(const CarKey& key) {
    const auto [profile, vehicle, model] = key;
    return {saved_profile, (std::uint64_t{vehicle} << 32) | model};
}

std::uint64_t local_save_profile(const std::filesystem::path& directory) {
    // The local player slot contains a User_<hex ID> container alongside liveries and photos.
    // A single user container identifies the local profile without reading game save contents.
    const auto slot = directory / "data" / "titles" / "1A96545B" / "saves" / "player-1";
    std::error_code error;
    std::uint64_t profile = 0;
    for (auto entry = std::filesystem::directory_iterator(slot, error);
         !error && entry != std::filesystem::directory_iterator{}; entry.increment(error)) {
        if (!entry->is_directory(error)) continue;
        const auto name = entry->path().filename().u8string();
        if (name.compare(0, 5, "User_") != 0) continue;
        const char* end = name.data() + name.size();
        std::uint64_t candidate = 0;
        const auto id = std::from_chars(name.data() + 5, end, candidate, 16);
        if (id.ec != std::errc{} || id.ptr != end || !candidate) continue;
        if (profile) return 0;
        profile = candidate;
    }
    return error ? 0 : profile;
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

void observe_menu_vehicle(FH2Context*, void* data) {
    auto& menu = *static_cast<MenuVehicle*>(data);
    const auto now = GetTickCount64();
    if (now - driven_seen.load() < menu_entry_window_ms) {
        menu.car = driven_car.load();
    } else if (now - menu.seen.load() >= vehicle_update_window_ms) {
        menu.car = 0;
    }
    menu.seen = now;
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
                         const LightLayout& layout, std::array<PresetChange, 32>& changes) {
    std::uintptr_t context = 0, manager = 0, backing = 0, asset = 0;
    Range instances{}, mappings{}, lights{}, presets{};
    if (!valid_renderer(car) || !read(car + 0x10, context) ||
        !read(context + 0x380, manager) || !read(manager + layout.manager, backing) || backing != system ||
        !read(car + 0x1278, asset) || !asset || (expected_asset && asset != expected_asset) ||
        !read(asset + 0x4BE0, instances) || !instances.valid(8, max_lamp_instances) ||
        !read(manager + 0x28, mappings) || !mappings.valid(mapping_stride, 100000) ||
        !read(system + layout.records, lights) || !lights.valid(light_stride, 100000) ||
        !read(system + layout.presets, presets) || !presets.valid(layout.stride, 100000)) return 0;

    std::array<unsigned, max_lamp_instances> seen{};
    std::size_t seen_count = 0;
    std::size_t count = 0;
    for (auto entry = instances.start; entry < instances.end; entry += 8) {
        std::uintptr_t instance = 0;
        std::uint16_t type = 0;
        unsigned handle = invalid_index, light = invalid_index, preset_index = invalid_index;
        if (!read(entry, instance) || !read(instance + 4, type)) continue;
        const auto group = lamp_group(type);
        if (!group || !read(instance + 0x50, handle)) continue;
        const auto mapping = mappings.record(handle, mapping_stride);
        if (!mapping || !read(mapping + layout.mapping, light)) continue;
        const auto record = lights.record(light, light_stride);
        if (!record || !read(record + layout.preset_index, preset_index)) continue;
        preset_index &= layout.preset_index_mask;
        if (preset_index == layout.preset_index_mask) continue;
        const auto preset = presets.record(preset_index, layout.stride);
        if (!preset) continue;

        bool duplicate = false;
        for (std::size_t i = 0; i < seen_count; ++i) duplicate |= seen[i] == light;
        if (duplicate) continue;
        seen[seen_count++] = light;

        std::size_t i = 0;
        while (i < count && changes[i].preset != preset) ++i;
        if (i == count) {
            if (count == changes.size()) return 0;
            changes[i].preset = preset;
            changes[i].rear = group == bulbs::LampGroup::taillights;
            if (!read(preset + layout.colour, changes[i].before) ||
                !read(preset + layout.daylight, changes[i].daylight)) continue;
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

bool tint_glow_layers(PresetChange& change, const Rgb& tint) {
    for (std::size_t i = 0; i < glow_layer_offsets.size(); ++i) {
        if (!read(change.preset + glow_layer_offsets[i], change.glow_layers[i])) return false;
    }

    for (std::size_t i = 0; i < glow_layer_offsets.size(); ++i) {
        const auto& stock = change.glow_layers[i];
        const float strength = std::max({stock.r, stock.g, stock.b});
        const Rgb layer{strength * tint.r, strength * tint.g, strength * tint.b};
        if (write(change.preset + glow_layer_offsets[i], layer)) continue;
        for (std::size_t j = 0; j < i; ++j) {
            write(change.preset + glow_layer_offsets[j], change.glow_layers[j]);
        }
        return false;
    }
    return true;
}

void restore_glow_layers(const PresetChange& change) {
    for (std::size_t i = 0; i < glow_layer_offsets.size(); ++i) {
        write(change.preset + glow_layer_offsets[i], change.glow_layers[i]);
    }
}

void upload_lamps(void* system, void* graphics, bool glow) {
    const auto original = reinterpret_cast<Upload>(glow ? original_glow_upload : original_upload);
    const auto& layout = glow ? glow_layout : beam_layout;
    const auto address = reinterpret_cast<std::uintptr_t>(system);
    auto colours = packed_colours.load();
    std::array<PresetChange, 32> changes{};
    std::size_t count = 0;
    bool editor_tint = false;
    {
        const auto editor = editor_context.load();
        std::uintptr_t current = 0;
        if (editor && read(editor + 0x6F0, current) && current && current == editor_car.load()) {
            const auto presentation = renderer.load();
            const auto asset = renderer_asset.load();
            count = find_presets(address, presentation, asset, layout, changes);
            editor_tint = count != 0;
            if (!glow) apply_glass_colours(address, presentation, asset, colours, true);
        }
    }
    const auto now = GetTickCount64();
    const auto photo_seen = photo.seen.load();
    const auto pause_seen = pause.seen.load();
    const bool photo_tint = photo_seen > pause_seen && now - photo_seen < vehicle_update_window_ms;
    const bool pause_tint = !photo_tint && pause_seen && now - pause_seen < vehicle_update_window_ms;
    if (!editor_tint && (photo_tint || pause_tint || now - driven_seen.load() < vehicle_update_window_ms)) {
        const auto car = photo_tint ? photo.car.load() : pause_tint ? pause.car.load() : driven_car.load();
        std::uintptr_t presentation = 0;
        if (player_car(car) && find_renderer(car, presentation)) {
            colours = pack_colours(confirmed_car_colours(car));
            if (!glow) apply_glass_colours(address, presentation, 0, colours, false);
            if (colours != no_colours) count = find_presets(address, presentation, 0, layout, changes);
        }
    }
    std::size_t applied = 0;
    unsigned groups = 0;
    if (colours != no_colours) {
        for (std::size_t i = 0; i < count; ++i) {
            auto& change = changes[i];
            const auto colour = static_cast<unsigned>(change.rear ? colours >> 32 : colours);
            if (change.mixed_groups || colour == invalid_index) continue;
            const Rgb tint{linear(colour & 255), linear((colour >> 8) & 255), linear((colour >> 16) & 255)};
            unsigned users = 0;
            // A preset with any other consumer is ineligible for a temporary tint.
            if (!read(change.preset + layout.users, users)) continue;
            if (users != change.references) {
                const unsigned group = change.rear ? 2u : 1u;
                if (glow && !(reported_shared_glow.fetch_or(group) & group)) {
                    const auto message = std::string(change.rear ? "Rear" : "Front") +
                        " glow preset is shared. Matching lamp records " + std::to_string(change.references) +
                        ", total references " + std::to_string(users) + ".";
                    platform->log(mod, message.c_str());
                }
                continue;
            }
            if (!write(change.preset + layout.colour, tint)) continue;
            if (glow && !tint_glow_layers(change, tint)) {
                write(change.preset + layout.colour, change.before);
                continue;
            }
            constexpr std::array<float, 2> daylight{};
            if (editor_tint && !write(change.preset + layout.daylight, daylight)) {
                write(change.preset + layout.colour, change.before);
                if (glow) restore_glow_layers(change);
                continue;
            }
            groups |= change.rear ? 2u : 1u;
            changes[applied++] = change;
        }
    }

    if (!glow && (applied || last_tinted_system == system)) {
        constexpr std::uint8_t dirty = 1;
        write(address + 0x100, dirty);
        last_tinted_system = applied ? system : nullptr;
    }
    original(system, graphics);
    for (std::size_t i = 0; i < applied; ++i) {
        write(changes[i].preset + layout.colour, changes[i].before);
        if (glow) restore_glow_layers(changes[i]);
        if (editor_tint) write(changes[i].preset + layout.daylight, changes[i].daylight);
    }
    if (!groups) return;
    if (glow) {
        const unsigned first = groups & ~reported_glow.fetch_or(groups);
        if (first & 1) platform->log(mod, "Uploaded recoloured headlight bulb glow.");
        if (first & 2) platform->log(mod, "Uploaded recoloured taillight bulb glow.");
    } else if (editor_tint) {
        const unsigned first = groups & ~reported.fetch_or(groups);
        if (first & 1) platform->log(mod, "Uploaded recoloured headlight beams for the Paint Car preview vehicle.");
        if (first & 2) platform->log(mod, "Uploaded recoloured taillight beams for the Paint Car preview vehicle.");
    } else if (photo_tint) {
        if (!reported_photo.exchange(true)) platform->log(mod, "Applied the confirmed lamp colours in Photo Mode.");
    } else if (pause_tint) {
        if (!reported_pause.exchange(true)) platform->log(mod, "Applied the confirmed lamp colours in the pause menu.");
    } else if (!reported_driving.exchange(true)) {
        platform->log(mod, "Applied the confirmed lamp colours to the driven garage vehicle.");
    }
}

void upload_beams(void* system, void* graphics) {
    upload_lamps(system, graphics, false);
}

void upload_glows(void* system, void* graphics) {
    upload_lamps(system, graphics, true);
}

} // namespace

bool install_beam_preview(const FH2ModApi& api, FH2Mod* handle, const void* image) {
    platform = &api;
    mod = handle;
    base = reinterpret_cast<std::uintptr_t>(image);
    constexpr unsigned char override_bytes[]{0x48, 0x8B, 0xC4, 0x57, 0x41, 0x54, 0x41, 0x55};
    constexpr unsigned char slot_bytes[]{0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C};
    constexpr unsigned char parameter_bytes[]{0x48, 0x8B, 0xC4, 0x57, 0x41, 0x56, 0x41, 0x57};
    constexpr unsigned char remove_bytes[]{0x48, 0x8B, 0xC4, 0x41, 0x54, 0x41, 0x56, 0x41, 0x57};
    glass_materials_ready = original_code_matches(api, model_colour_override_rva, override_bytes) &&
        original_code_matches(api, material_slot_rva, slot_bytes) &&
        original_code_matches(api, ensure_material_parameter_rva, parameter_bytes) &&
        original_code_matches(api, remove_material_parameter_rva, remove_bytes);
    if (!glass_materials_ready) api.log(handle, "Lamp glass recolouring is unavailable on this game build.");
    if (api.azimuth_dir && *api.azimuth_dir) {
        const std::filesystem::path directory(api.azimuth_dir);
        saved_profile = local_save_profile(directory);
        if (saved_profile) lighting_store.emplace(directory / "fh2-mods" / "PimpMyBulbs" / "garage-colours");
    }
    constexpr unsigned char upload_bytes[]{0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55};
    constexpr unsigned char glow_upload_bytes[]{0x4C, 0x8B, 0xDC, 0x49, 0x89, 0x5B, 0x20, 0x49, 0x89, 0x53, 0x10};
    constexpr unsigned char garage_bytes[]{0x40, 0x53, 0x48, 0x83, 0xEC, 0x40, 0x48, 0xC7};
    constexpr unsigned char update_bytes[]{0x48, 0x83, 0xBB, 0x80, 0x4F, 0x00, 0x00, 0x00};
    constexpr unsigned char photo_bytes[]{0x48, 0x8B, 0xF9, 0x8B, 0x89, 0x94, 0x11, 0x00, 0x00};
    constexpr unsigned char pause_bytes[]{0x48, 0x8B, 0x07, 0x48, 0x8B, 0xCF};
    if (!original_code_matches(api, upload_rva, upload_bytes)) {
        api.log(handle, "Headlight beam preview was disabled because its upload code could not be verified.");
        return false;
    }
    const bool upload_ready = api.hook_function(handle, "Car lamp beam upload",
        reinterpret_cast<void*>(base + upload_rva), reinterpret_cast<void*>(upload_beams), &original_upload) != nullptr;
    if (!original_code_matches(api, glow_upload_rva, glow_upload_bytes) ||
        !api.hook_function(handle, "Car lamp glow upload", reinterpret_cast<void*>(base + glow_upload_rva),
            reinterpret_cast<void*>(upload_glows), &original_glow_upload)) {
        api.log(handle, "Bulb glow recolouring is unavailable because its upload hook could not be verified.");
    }
    if (upload_ready && original_code_matches(api, garage_getter_rva, garage_bytes) &&
        original_code_matches(api, car_update_site_rva, update_bytes)) {
        auto* garage = api.hook_function(handle, "Owned garage vehicle identity",
            reinterpret_cast<void*>(base + garage_getter_rva), reinterpret_cast<void*>(read_garage),
            &original_garage_getter);
        if (garage && api.hook_instruction(handle, "Driven vehicle for lamp colours",
                reinterpret_cast<void*>(base + car_update_site_rva), observe_player, nullptr)) {
            if (!original_code_matches(api, photo_update_site_rva, photo_bytes) ||
                !api.hook_instruction(handle, "Photo Mode vehicle for lamp colours",
                    reinterpret_cast<void*>(base + photo_update_site_rva), observe_menu_vehicle, &photo)) {
                api.log(handle, "Photo Mode lamp colours are unavailable because its update hook could not be verified.");
            }
            if (!original_code_matches(api, pause_update_site_rva, pause_bytes) ||
                !api.hook_instruction(handle, "Pause menu vehicle for lamp colours",
                    reinterpret_cast<void*>(base + pause_update_site_rva), observe_menu_vehicle, &pause)) {
                api.log(handle, "Pause menu lamp colours are unavailable because its update hook could not be verified.");
            }
            return true;
        }
    }
    api.log(handle, "Free-roam lamp colours are unavailable because the garage identity or player car hook could not be verified.");
    return upload_ready;
}

void set_beam_preview(std::uintptr_t context, std::uintptr_t car, const bulbs::Lighting& colours) {
    std::uintptr_t actual = 0, asset = 0;
    if (!context || !car ||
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
    const auto key = current_key(car);
    if (key == CarKey{}) return {};
    const auto found = garage_colours.find(key);
    if (found != garage_colours.end()) return found->second;
    const auto saved = lighting_store ? lighting_store->load(storage_key(key)) : bulbs::Lighting{};
    return garage_colours.emplace(key, saved).first->second;
}

void log_editor_glass_models(std::uintptr_t car) {
    std::uintptr_t presentation = 0, asset = 0;
    if (!find_renderer(car, presentation) || !read(presentation + 0x1278, asset) || !asset) return;

    std::array<unsigned, 3> count{};
    each_glass_model(asset, [&](std::uintptr_t, GlassModel group) {
        ++count[static_cast<std::size_t>(group)];
    });
    const auto message = "Editor lens models resolved. Front " + std::to_string(count[0]) +
        ", rear " + std::to_string(count[1]) + ", centre brake " + std::to_string(count[2]) + ".";
    platform->log(mod, message.c_str());
}

void remember_car_colours(std::uintptr_t car, const bulbs::Lighting& colours) {
    bool associated = false;
    bool saved = false;
    {
        std::lock_guard lock(garage_mutex);
        const auto key = current_key(car);
        if (key != CarKey{}) {
            garage_colours[key] = colours;
            saved = lighting_store && lighting_store->save(storage_key(key), colours);
            reported_driving = false;
            associated = true;
        }
    }
    if (saved) {
        platform->log(mod, "Saved the lamp colours for the active owned garage vehicle.");
    } else if (associated) {
        platform->log(mod, "Applied the lamp colours for this session. They could not be saved to the local profile.");
    } else {
        platform->log(mod, "Kept the lamp colours in the editor because the active garage vehicle was not identified.");
    }
}

void clear_beam_preview() {
    packed_colours = no_colours;
    renderer = 0;
    renderer_asset = 0;
    editor_context = 0;
    editor_car = 0;
    reported = 0;
    reported_glow = 0;
}
