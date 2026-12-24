#include "selector.h"
#include "lighting.h"

#include <windows.h>
#include <commdlg.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

constexpr std::uintptr_t tile_factory_rva = 0xD1B8C0;
constexpr std::uintptr_t destroy_item_rva = 0x257730;
constexpr std::uintptr_t make_text_rva = 0x140CF20;
constexpr std::uintptr_t set_title_rva = 0xD4B760;
constexpr std::uintptr_t set_icon_rva = 0xD4AED0;
constexpr std::uintptr_t select_part_rva = 0xD3DD30;
constexpr std::uintptr_t after_stock_append_rva = 0xD4D22D;
constexpr std::uintptr_t stock_item_vtable_rva = 0x2DFA738;
constexpr unsigned first_custom_part = 0x504D4200;

struct Tile {
    const char* id;
    const char* label;
    const wchar_t* dialog_title;
    bulbs::Colour colour;
};

std::array<Tile, 2> tiles{{
    {"PimpMyBulbs_Headlights", "Paint Headlights", L"Paint Headlights", {}},
    {"PimpMyBulbs_Taillights", "Paint Taillights", L"Paint Taillights", {}},
}};

using Factory = void** (*)(void**, const unsigned*, const char*, const unsigned char*, void**);
using MakeText = void** (*)(void**, const char*);
using SetProperty = void (*)(void*, void**);
using Insert = void (*)(void*, unsigned, void*);
using Destroy = void (*)(void*);
using SelectPart = void (*)(void*, unsigned, unsigned char, void**);
using Release = void (*)(void*);

const FH2ModApi* platform = nullptr;
FH2Mod* mod = nullptr;
std::uintptr_t base = 0;
void* select_original = nullptr;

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

void append_tiles(FH2Context* ctx, void*) {
    // At this site the sixth stock tile has been inserted. The scene and
    // stock item are still held by the original Paint Car list builder.
    constexpr std::uintptr_t collection_offset = 0x438;
    std::uintptr_t collection = 0;
    std::uintptr_t collection_table = 0;
    std::uintptr_t collection_data = 0;
    std::uintptr_t insert = 0;
    std::uintptr_t stock_table = 0;
    void* stock_icon = nullptr;
    unsigned count = 0;
    if (!read(ctx->rbx, stock_table) || stock_table != base + stock_item_vtable_rva ||
        !read(ctx->rbx + 0x70, stock_icon) || !stock_icon ||
        !read(ctx->r15 + collection_offset, collection) || !collection ||
        !read(collection, collection_table) || !collection_table ||
        !read(collection + 0x50, collection_data) || !collection_data ||
        !read(collection_table + 0x40, insert) || !in_game_code(insert) ||
        !read(collection_data + 0x30, count) || count != 6) return;

    std::array<void*, tiles.size()> items{};
    const auto factory = game_function<Factory>(tile_factory_rva);
    const auto make_text = game_function<MakeText>(make_text_rva);
    const auto set_title = game_function<SetProperty>(set_title_rva);
    const auto set_icon = game_function<SetProperty>(set_icon_rva);
    // Reuse the stock tile's icon property during the selector prototype.
    // The setter consumes one reference and retains its own.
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
        make_text(&title, tiles[index].label);
        set_title(items[index], &title);
        auto* icon_references = reinterpret_cast<volatile LONG*>(
            static_cast<unsigned char*>(stock_icon) + 0x10);
        InterlockedIncrement(icon_references);
        void* icon = stock_icon;
        set_icon(items[index], &icon);
    }

    const auto append = reinterpret_cast<Insert>(insert);
    for (auto* item : items) {
        append(reinterpret_cast<void*>(collection), count++, item);
        release_native_item(item);
    }
    platform->log(mod, "Added the headlight and taillight colour selectors to Paint Car.");
}

UINT_PTR CALLBACK picker_hook(HWND window, UINT message, WPARAM, LPARAM params) {
    if (message == WM_INITDIALOG) {
        const auto* picker = reinterpret_cast<const CHOOSECOLORW*>(params);
        SetWindowTextW(window, reinterpret_cast<const wchar_t*>(picker->lCustData));
    }
    return 0;
}

void choose_colour(Tile& tile) {
    static std::array<COLORREF, 16> swatches{};
    CHOOSECOLORW picker{};
    picker.lStructSize = sizeof(picker);
    picker.hwndOwner = GetActiveWindow();
    picker.lpCustColors = swatches.data();
    picker.Flags = CC_FULLOPEN | CC_RGBINIT | CC_ENABLEHOOK;
    picker.lpfnHook = picker_hook;
    picker.lCustData = reinterpret_cast<LPARAM>(tile.dialog_title);
    const auto initial = tile.colour.value_or(bulbs::Rgb{255, 255, 255});
    picker.rgbResult = RGB(initial.red, initial.green, initial.blue);
    if (!ChooseColorW(&picker)) {
        if (CommDlgExtendedError()) platform->log(mod, "The colour selector could not be opened.");
        return;
    }

    const auto value = picker.rgbResult;
    tile.colour = bulbs::Rgb{GetRValue(value), GetGValue(value), GetBValue(value)};
    char message[128];
    std::snprintf(message, sizeof(message), "%s selected RGB %u, %u, %u for this session.",
                  tile.label, static_cast<unsigned>(tile.colour->red),
                  static_cast<unsigned>(tile.colour->green), static_cast<unsigned>(tile.colour->blue));
    platform->log(mod, message);
}

void select_part(void* scene, unsigned part, unsigned char flag, void** payload) {
    if (part < first_custom_part || part - first_custom_part >= tiles.size()) {
        reinterpret_cast<SelectPart>(select_original)(scene, part, flag, payload);
        return;
    }

    // The stock handler consumes the temporary reference supplied by the
    // caller. The prototype tiles have a null payload.
    std::uintptr_t object = 0;
    std::uintptr_t table = 0;
    std::uintptr_t release = 0;
    if (payload && read(reinterpret_cast<std::uintptr_t>(payload), object) && object &&
        read(object, table) && table && read(table + 0x18, release) && in_game_code(release)) {
        reinterpret_cast<Release>(release)(reinterpret_cast<void*>(object));
    }
    choose_colour(tiles[part - first_custom_part]);
}

} // namespace

void install_selector(const FH2ModApi& api, FH2Mod* handle, const void* image) {
    constexpr auto hook_size = offsetof(FH2ModApi, hook_instruction) + sizeof(api.hook_instruction);
    if (api.size < hook_size || !api.hook_function || !api.hook_instruction || !api.enable_hooks) return;
    base = reinterpret_cast<std::uintptr_t>(image);
    platform = &api;
    mod = handle;

    if (!match(tile_factory_rva, {0x48, 0x8B, 0xC4, 0x56, 0x57, 0x41, 0x54}) ||
        !match(destroy_item_rva, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9}) ||
        !match(make_text_rva, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x50}) ||
        !match(set_title_rva, {0x48, 0x89, 0x54, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x30}) ||
        !match(set_icon_rva, {0x48, 0x89, 0x54, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x30}) ||
        !match(select_part_rva, {0x4C, 0x89, 0x4C, 0x24, 0x20, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x50}) ||
        !match(after_stock_append_rva, {0xE8, 0x5E, 0xAE, 0x00, 0x00, 0x48, 0x8B, 0xD0})) {
        api.log(handle, "The Paint Car selector was disabled because its game code could not be verified.");
        return;
    }

    auto* select = api.hook_function(handle, "Paint Car custom colour selection",
                                     game_function<void*>(select_part_rva),
                                     reinterpret_cast<void*>(select_part), &select_original);
    if (!select || !api.enable_hooks(handle, select)) return;
    auto* append = api.hook_instruction(handle, "Paint Car custom tile append",
                                       game_function<void*>(after_stock_append_rva), append_tiles, nullptr);
    if (append) api.enable_hooks(handle, append);
}
