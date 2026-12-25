#include "selector.h"
#include "beam_preview.h"
#include "labels.h"
#include "lighting.h"

#include <windows.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

constexpr std::uintptr_t tile_factory_rva = 0xD1B8C0;
constexpr std::uintptr_t destroy_item_rva = 0x257730;
constexpr std::uintptr_t make_text_rva = 0x140CF20;
constexpr std::uintptr_t make_wide_text_rva = 0x140CFA0;
constexpr std::uintptr_t set_title_rva = 0xD4B760;
constexpr std::uintptr_t set_icon_rva = 0xD4AED0;
constexpr std::uintptr_t select_part_rva = 0xD3DD30;
constexpr std::uintptr_t after_stock_append_rva = 0xD4D22D;
constexpr std::uintptr_t stock_item_vtable_rva = 0x2DFA738;
constexpr std::uintptr_t swatch_focus_rva = 0xD36610;
constexpr std::uintptr_t swatch_confirm_rva = 0xD36910;
constexpr std::uintptr_t current_swatch_rva = 0xD29360;
constexpr std::uintptr_t picker_destroy_rva = 0xAFA1C0;
constexpr std::uintptr_t picker_ready_rva = 0xD3AC88;
constexpr std::uintptr_t camera_call_rva = 0xD4A49B;
constexpr std::uintptr_t camera_manager_rva = 0x34E4588;
constexpr std::uintptr_t set_camera_rva = 0xB693E0;
constexpr std::uintptr_t fine_preview_call_rva = 0xDCFC60;
constexpr std::uintptr_t fine_back_call_rva = 0xD36C44;
constexpr std::uintptr_t fine_accept_call_rva = 0xD36DF1;
constexpr std::uintptr_t colour_handle_cleanup_rva = 0x1DD1100;
constexpr unsigned wheel_part = 13;
constexpr unsigned first_custom_part = 0x504D4200;

struct Tile {
    const char* id;
    const char* label;
    const char* icon;
    const char* camera;
};

std::array<Tile, 2> tiles{{
    {"PimpMyBulbs_Headlights", "PAINT HEADLIGHTS", "GAME:\\Media\\UI\\Textures\\Data_Bound\\PimpMyBulbs\\headlights.swatchbin", "LiveryPaintMenu_Hood"},
    {"PimpMyBulbs_Taillights", "PAINT TAILLIGHTS", "GAME:\\Media\\UI\\Textures\\Data_Bound\\PimpMyBulbs\\taillights.swatchbin", "LiveryPaintMenu_Wing"},
}};

using Factory = void** (*)(void**, const unsigned*, const char*, const unsigned char*, void**);
using MakeText = void** (*)(void**, const char*);
using MakeWideText = void** (*)(void**, const wchar_t*);
using SetProperty = void (*)(void*, void**);
using Insert = void (*)(void*, unsigned, void*);
using Destroy = void (*)(void*);
using SelectPart = void (*)(void*, unsigned, unsigned char, void**);
using Focus = void (*)(void*, void*);
using SceneAction = void (*)(void*);
using CurrentSwatch = void** (*)(void*, void**);
using SetCamera = void (*)(void*, const char*);

const FH2ModApi* platform = nullptr;
FH2Mod* mod = nullptr;
std::uintptr_t base = 0;
void* select_original = nullptr;
void* focus_original = nullptr;
void* confirm_original = nullptr;
void* destroy_original = nullptr;
void* camera_original = nullptr;
void* fine_preview_original = nullptr;
void* fine_back_original = nullptr;
void* fine_accept_original = nullptr;
void* active_picker = nullptr;
std::uintptr_t active_context = 0;
std::uintptr_t preview_car = 0;
unsigned active_group = 0;
bool opening = false;
std::uint8_t prior_headlights = 0;
bool headlights_forced = false;
std::uintptr_t editor_context = 0;
std::uintptr_t editor_car = 0;
bulbs::Lighting confirmed;
bulbs::Colour adjusted_colour;
bulbs::Colour adjusted_base;

template <typename T>
T game_function(std::uintptr_t address) {
    return reinterpret_cast<T>(base + address);
}

template <typename T>
bool read(std::uintptr_t address, T& value) {
    SIZE_T count = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                             &value, sizeof(value), &count) && count == sizeof(value);
}

template <std::size_t N>
bool match(std::uintptr_t rva, const unsigned char (&expected)[N]) {
    unsigned char actual[N]{};
    return read(base + rva, actual) && std::memcmp(actual, expected, N) == 0;
}

bool in_game_code(std::uintptr_t address) {
    return address >= base + 0x1000 && address < base + 0x1DB4000;
}

void release_native_item(void* item) {
    if (!item) return;
    auto* references = reinterpret_cast<volatile LONG*>(static_cast<unsigned char*>(item) + 0x10);
    if (InterlockedDecrement(references) == 0) game_function<Destroy>(destroy_item_rva)(item);
}

void sync_editor(std::uintptr_t scene) {
    std::uintptr_t context = 0;
    std::uintptr_t car = 0;
    if (!read(scene + 0x410, context) || !context || !read(context + 0x6F0, car)) return;
    if (editor_context == context && editor_car == car) return;
    clear_beam_preview();
    editor_context = context;
    editor_car = car;
    confirmed = confirmed_car_colours(car);
    set_beam_preview(context, car, confirmed);
#if PIMP_MY_BULBS_TRACE
    log_editor_glass_models(car);
#endif
}

void focus_camera(void* manager, const char* name) {
    const auto original = reinterpret_cast<SetCamera>(camera_original);
    if (name) {
        for (const auto& tile : tiles) {
            if (std::strcmp(name, tile.id) == 0) {
                original(manager, tile.camera);
                return;
            }
        }
    }
    original(manager, name);
}

void append_tiles(FH2Context* ctx, void*) {
    // At this site the sixth stock tile has been inserted. The scene and
    // stock item are still held by the original Paint Car list builder.
    constexpr std::uintptr_t collection_offset = 0x438;
    std::uintptr_t collection = 0;
    std::uintptr_t collection_table = 0;
    std::uintptr_t collection_data = 0;
    std::uintptr_t insert = 0;
    std::uintptr_t stock_table = 0;
    unsigned count = 0;
    if (!read(ctx->rbx, stock_table) || stock_table != base + stock_item_vtable_rva ||
        !read(ctx->r15 + collection_offset, collection) || !collection ||
        !read(collection, collection_table) || !collection_table ||
        !read(collection + 0x50, collection_data) || !collection_data ||
        !read(collection_table + 0x40, insert) || !in_game_code(insert) ||
        !read(collection_data + 0x30, count) || count != 6) return;
    sync_editor(ctx->r15);

    std::array<void*, tiles.size()> items{};
    const auto factory = game_function<Factory>(tile_factory_rva);
    const auto make_text = game_function<MakeText>(make_text_rva);
    const auto make_wide_text = game_function<MakeWideText>(make_wide_text_rva);
    const auto set_title = game_function<SetProperty>(set_title_rva);
    const auto set_icon = game_function<SetProperty>(set_icon_rva);
    for (unsigned index = 0; index < items.size(); ++index) {
        const unsigned part = first_custom_part + index;
        const unsigned char available = 1;
        void* payload = nullptr;
        factory(&items[index], &part, tiles[index].id, &available, &payload);
        if (!items[index]) {
            for (auto* item : items) release_native_item(item);
            return;
        }
        void* title = nullptr;
        make_wide_text(&title, bulbs::lamp_label(*platform, index));
        set_title(items[index], &title);
        void* icon = nullptr;
        make_text(&icon, tiles[index].icon);
        set_icon(items[index], &icon);
    }

    const auto append = reinterpret_cast<Insert>(insert);
    for (auto* item : items) {
        append(reinterpret_cast<void*>(collection), count++, item);
        release_native_item(item);
    }
    platform->log(mod, "Added the headlight and taillight colour selectors to Paint Car.");
}

void end_preview() {
    std::uintptr_t current = 0;
    const bool same_car = active_context && read(active_context + 0x6F0, current) &&
                          current && current == editor_car && active_context == editor_context;
    if (headlights_forced && same_car && current == preview_car) {
        game_function<void (*)(void*, unsigned char)>(0xF74EE0)(
            reinterpret_cast<void*>(current), prior_headlights);
    }
    if (same_car) set_beam_preview(active_context, current, confirmed);
    else if (active_context) clear_beam_preview();
    active_picker = nullptr;
    active_context = 0;
    preview_car = 0;
    headlights_forced = false;
    opening = false;
    adjusted_colour.reset();
    adjusted_base.reset();
}

bool read_native_colour(std::uintptr_t native, bulbs::Colour& colour) {
    colour.reset();
    if (!native) return true;
    std::uint8_t present = 0;
    if (!read(native + 0x10, present)) return false;
    if (present) {
        bulbs::Rgb rgb{};
        if (!read(native + 0x14, rgb)) return false;
        colour = rgb;
    }
    return true;
}

bool read_swatch(void* scene, bulbs::Colour& colour) {
    std::uintptr_t collection = 0;
    std::uintptr_t sliders = 0;
    const auto address = reinterpret_cast<std::uintptr_t>(scene);
    if (!read(address + 0x448, collection) || !collection ||
        !read(address + 0x450, sliders) || !sliders) return false;

    void* item = nullptr;
    game_function<CurrentSwatch>(current_swatch_rva)(scene, &item);
    if (!item) return false;

    // The game checks CLiveryColor's first-channel presence byte before
    // converting its RGB. None can have a colour object with no active channel.
    std::uintptr_t native = 0;
    const bool ok = read(reinterpret_cast<std::uintptr_t>(item) + 0xB8, native) &&
                    read_native_colour(native, colour);
    release_native_item(item);
    return ok;
}

void use_adjusted_colour(bulbs::Colour& colour) {
    if (!adjusted_colour) return;
    if (colour && adjusted_base && colour->red == adjusted_base->red &&
        colour->green == adjusted_base->green && colour->blue == adjusted_base->blue) {
        colour = adjusted_colour;
    } else {
        adjusted_colour.reset();
        adjusted_base.reset();
    }
}

void preview_colour(const bulbs::Colour& colour) {
    auto preview = confirmed;
    (active_group == 0 ? preview.front : preview.rear) = colour;
    set_beam_preview(active_context, preview_car, preview);
}

bool preview_swatch(void* scene) {
    bulbs::Colour colour;
    if (!read_swatch(scene, colour)) return false;
    use_adjusted_colour(colour);
    preview_colour(colour);
    return true;
}

enum class FineAction { preview, back, accept };

template <FineAction action>
void handle_fine_tune(void* context, void* colour_handle) {
    using Apply = void (*)(void*, void*);
    void* original = action == FineAction::preview ? fine_preview_original :
                     action == FineAction::back ? fine_back_original : fine_accept_original;
    std::uintptr_t current = 0;
    if (!active_picker || reinterpret_cast<std::uintptr_t>(context) != active_context ||
        !read(active_context + 0x6F0, current) || !current || current != preview_car) {
        reinterpret_cast<Apply>(original)(context, colour_handle);
        return;
    }

    // The paint callee consumes the native colour handle. Match its release
    // sequence when routing the action to the lamp preview.
    std::uintptr_t native = 0, table = 0, release = 0;
    void* cleanup = nullptr;
    if (!read(reinterpret_cast<std::uintptr_t>(colour_handle) + 0x28, native) ||
        !read(base + colour_handle_cleanup_rva, cleanup) || !cleanup ||
        (native && (!read(native, table) || !read(table + 0x18, release) || !in_game_code(release)))) return;
    bulbs::Colour colour;
    const bool valid = read_native_colour(native, colour);
    if (native) reinterpret_cast<SceneAction>(release)(reinterpret_cast<void*>(native));
    reinterpret_cast<SceneAction>(cleanup)(colour_handle);

    if constexpr (action == FineAction::back) {
        preview_swatch(active_picker);
    } else if (valid) {
        if constexpr (action == FineAction::accept) {
            if (read_swatch(active_picker, adjusted_base)) adjusted_colour = colour;
        }
        preview_colour(colour);
    }
}

void picker_ready(FH2Context* ctx, void*) {
    if (!opening) return;
    std::uintptr_t context = 0;
    if (!read(ctx->rdi + 0x410, context) || context != active_context) return;
    active_picker = reinterpret_cast<void*>(ctx->rdi);
    opening = false;
    if (read(context + 0x6F0, preview_car) && preview_car &&
        read(preview_car + 0x51A1, prior_headlights) && prior_headlights <= 1) {
        game_function<void (*)(void*, unsigned char)>(0xF74EE0)(
            reinterpret_cast<void*>(preview_car), 1);
        headlights_forced = true;
    }
    if (!preview_swatch(active_picker)) set_beam_preview(context, preview_car, confirmed);
    void* manager = nullptr;
    if (camera_original && read(base + camera_manager_rva, manager) && manager) {
        reinterpret_cast<SetCamera>(camera_original)(manager, tiles[active_group].camera);
    }
    platform->log(mod, "Opened the native Paint Car colour palette for the lamp tile.");
}

void focus_swatch(void* scene, void* sender) {
    if (scene != active_picker && !opening) {
        reinterpret_cast<Focus>(focus_original)(scene, sender);
        return;
    }
    // A native paint preview would modify the wheel. The palette's own
    // selection remains active while the lamp preview consumes it here.
    if (scene == active_picker) preview_swatch(scene);
}

void confirm_swatch(void* scene) {
    if (scene != active_picker) {
        reinterpret_cast<SceneAction>(confirm_original)(scene);
        return;
    }

    std::uintptr_t table = 0;
    std::uintptr_t close = 0;
    if (!read(reinterpret_cast<std::uintptr_t>(scene), table) || !table ||
        !read(table + 0x518, close) || !in_game_code(close)) return;

    bulbs::Colour colour;
    if (!read_swatch(scene, colour)) return;
    use_adjusted_colour(colour);
    if (active_group == 0) confirmed.front = colour;
    else confirmed.rear = colour;
    remember_car_colours(editor_car, confirmed);
    if (colour) {
        char message[128];
        std::snprintf(message, sizeof(message), "%s native palette confirmed RGB %u, %u, %u.",
                      tiles[active_group].label, static_cast<unsigned>(colour->red),
                      static_cast<unsigned>(colour->green), static_cast<unsigned>(colour->blue));
        platform->log(mod, message);
    } else {
        platform->log(mod, "The native palette confirmed the factory lamp colour.");
    }
    end_preview();
    reinterpret_cast<SceneAction>(close)(scene);
}

void destroy_picker(void* scene) {
    if (scene == active_picker) end_preview();
    reinterpret_cast<SceneAction>(destroy_original)(scene);
}

void select_part(void* scene, unsigned part, unsigned char flag, void** payload) {
    const auto original = reinterpret_cast<SelectPart>(select_original);
    if (part < first_custom_part || part - first_custom_part >= tiles.size()) {
        original(scene, part, flag, payload);
        return;
    }

    end_preview();
    sync_editor(reinterpret_cast<std::uintptr_t>(scene));
    if (!read(reinterpret_cast<std::uintptr_t>(scene) + 0x410, active_context) || !active_context) return;
    active_group = part - first_custom_part;
    opening = true;
    original(scene, wheel_part, 1, payload);
}

} // namespace

void install_selector(const FH2ModApi& api, FH2Mod* handle, const void* image) {
    constexpr auto hook_size = offsetof(FH2ModApi, hook_instruction) + sizeof(api.hook_instruction);
    if (api.size < hook_size || !api.hook_function || !api.hook_instruction ||
        !api.hook_call || !api.enable_hooks) return;
    base = reinterpret_cast<std::uintptr_t>(image);
    platform = &api;
    mod = handle;

    if (!match(tile_factory_rva, {0x48, 0x8B, 0xC4, 0x56, 0x57, 0x41, 0x54}) ||
        !match(destroy_item_rva, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9}) ||
        !match(make_text_rva, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x50}) ||
        !match(make_wide_text_rva, {0x48, 0x89, 0x4C, 0x24, 0x08, 0x41, 0x56}) ||
        !match(set_title_rva, {0x48, 0x89, 0x54, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x30}) ||
        !match(set_icon_rva, {0x48, 0x89, 0x54, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x30}) ||
        !match(select_part_rva, {0x4C, 0x89, 0x4C, 0x24, 0x20, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x50}) ||
        !match(after_stock_append_rva, {0xE8, 0x5E, 0xAE, 0x00, 0x00, 0x48, 0x8B, 0xD0})) {
        api.log(handle, "The Paint Car selector was disabled because its game code could not be verified.");
        return;
    }

    if (!match(swatch_focus_rva, {0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54}) ||
        !match(swatch_confirm_rva, {0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x56}) ||
        !match(current_swatch_rva, {0x48, 0x89, 0x54, 0x24, 0x10, 0x53, 0x55}) ||
        !match(picker_destroy_rva, {0x48, 0x89, 0x4C, 0x24, 0x08, 0x57}) ||
        !match(picker_ready_rva, {0x90, 0x48, 0x8B, 0x4D, 0xD0}) ||
        !match(fine_preview_call_rva, {0xE8, 0xBB, 0x5E, 0x52, 0xFF}) ||
        !match(fine_back_call_rva, {0xE8, 0xD7, 0xEE, 0x5B, 0xFF}) ||
        !match(fine_accept_call_rva, {0xE8, 0x2A, 0xED, 0x5B, 0xFF}) ||
        !match(0x2F5ED2, {0xFF, 0x15, 0x28, 0xB2, 0xAD, 0x01}) ||
        !match(camera_call_rva, {0xE8, 0x40, 0xEF, 0xE1, 0xFF}) ||
        !match(set_camera_rva, {0x48, 0x8B, 0xC4, 0x57, 0x48, 0x83, 0xEC, 0x60}) ||
        !match(0xF74EE0, {0x88, 0x91, 0xA1, 0x51, 0, 0, 0xC3})) {
        api.log(handle, "The native palette was disabled because its game code could not be verified.");
        return;
    }

    auto hook = [&](const char* name, std::uintptr_t rva, auto callback, void** original) {
        return api.hook_function(handle, name, game_function<void*>(rva),
                                 reinterpret_cast<void*>(callback), original);
    };
    api.log(handle, "Installing the native Paint Car palette hooks.");
    if (!hook("Paint Car lamp selection", select_part_rva, select_part, &select_original) ||
        !hook("Lamp palette swatch focus", swatch_focus_rva, focus_swatch, &focus_original) ||
        !hook("Lamp palette confirmation", swatch_confirm_rva, confirm_swatch, &confirm_original) ||
        !hook("Lamp palette lifetime", picker_destroy_rva, destroy_picker, &destroy_original) ||
        !api.hook_call(handle, "Lamp fine-tune preview", game_function<void*>(fine_preview_call_rva),
                       reinterpret_cast<void*>(handle_fine_tune<FineAction::preview>), &fine_preview_original) ||
        !api.hook_call(handle, "Lamp fine-tune back", game_function<void*>(fine_back_call_rva),
                       reinterpret_cast<void*>(handle_fine_tune<FineAction::back>), &fine_back_original) ||
        !api.hook_call(handle, "Lamp fine-tune acceptance", game_function<void*>(fine_accept_call_rva),
                       reinterpret_cast<void*>(handle_fine_tune<FineAction::accept>), &fine_accept_original) ||
        !api.hook_call(handle, "Paint Car lamp camera", game_function<void*>(camera_call_rva),
                       reinterpret_cast<void*>(focus_camera), &camera_original) ||
        !api.hook_instruction(handle, "Lamp palette initialized",
                              game_function<void*>(picker_ready_rva), picker_ready, nullptr) ||
        !api.hook_instruction(handle, "Paint Car lamp tile append",
                              game_function<void*>(after_stock_append_rva), append_tiles, nullptr)) return;

    install_beam_preview(api, handle, image);
    api.enable_hooks(handle, nullptr);
}

bool register_selector_icons(const FH2ModApi& api, FH2Mod* handle) {
    HMODULE module = nullptr;
    if (!api.set_file || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                            reinterpret_cast<LPCWSTR>(&register_selector_icons), &module)) return false;
    constexpr const char* paths[]{
        "ui/textures/data_bound/PimpMyBulbs/headlights.swatchbin",
        "ui/textures/data_bound/PimpMyBulbs/taillights.swatchbin",
    };
    for (unsigned index = 0; index < std::size(paths); ++index) {
        HRSRC resource = FindResourceW(module, MAKEINTRESOURCEW(101 + index), MAKEINTRESOURCEW(10));
        if (!resource) return false;
        const DWORD size = SizeofResource(module, resource);
        const void* data = LockResource(LoadResource(module, resource));
        if (!data || !size || !api.set_file(handle, paths[index], data, size)) return false;
    }
    return true;
}
