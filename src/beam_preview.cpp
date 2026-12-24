#include "beam_preview.h"

#include <windows.h>

#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>

namespace {

constexpr std::uintptr_t upload_rva = 0x10F6C40;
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

const FH2ModApi* platform = nullptr;
FH2Mod* mod = nullptr;
std::uintptr_t base = 0;
void* original_upload = nullptr;
std::atomic<std::uintptr_t> renderer{0};
std::atomic<std::uintptr_t> renderer_asset{0};
std::atomic<std::uintptr_t> editor_context{0};
std::atomic<std::uintptr_t> editor_car{0};
constexpr std::uint64_t no_colours = ~std::uint64_t{0};
std::atomic<std::uint64_t> packed_colours{no_colours};
std::atomic<unsigned> reported{0};
thread_local void* last_tinted_system = nullptr;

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

bool original_upload_matches(const FH2ModApi& api) {
    constexpr unsigned char expected[]{0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55};
    unsigned char actual[sizeof(expected)]{};
    if (!read(base + upload_rva, actual)) return false;
    if (std::memcmp(actual, expected, sizeof(actual)) == 0) return true;
    // Platform function hooks share a site. Verify the verified build's
    // original prologue on disk and let the platform check the live chain.
    if (actual[0] != 0xE9 || !api.game_dir || !*api.game_dir) return false;
    const auto path = std::filesystem::path(api.game_dir) / L"forza_durango_release_final.exe";
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER offset{};
    offset.QuadPart = upload_rva - 0x1000 + 0x600;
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

std::size_t find_presets(std::uintptr_t system, std::array<PresetChange, 32>& changes) {
    const auto car = renderer.load();
    const auto editor = editor_context.load();
    std::uintptr_t current_car = 0;
    std::uintptr_t context = 0, manager = 0, backing = 0, asset = 0;
    Range instances{}, mappings{}, beams{}, presets{};
    if (!editor || !read(editor + 0x6F0, current_car) || !current_car ||
        current_car != editor_car.load() || !valid_renderer(car) || !read(car + 0x10, context) ||
        !read(context + 0x380, manager) || !read(manager + 8, backing) || backing != system ||
        !read(car + 0x1278, asset) || !asset || asset != renderer_asset.load() ||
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
        if (!read(entry, instance) || !read(instance + 4, type) ||
            (type != 13 && type != 17 && type != 69) ||
            !read(instance + 0x50, handle)) continue;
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
            changes[i].rear = type == 69;
            if (!read(preset + 0x50, changes[i].before) || !read(preset + 0x9C, changes[i].daylight)) continue;
            ++count;
        }
        changes[i].mixed_groups |= changes[i].rear != (type == 69);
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
    const auto colours = packed_colours.load();
    std::array<PresetChange, 32> changes{};
    std::size_t applied = 0;
    unsigned groups = 0;
    if (colours != no_colours) {
        const auto count = find_presets(address, changes);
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
            if (!write(change.preset + 0x9C, daylight)) {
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
        write(changes[i].preset + 0x9C, changes[i].daylight);
    }
    if (!groups) return;
    const unsigned first = groups & ~reported.fetch_or(groups);
    if (first & 1) platform->log(mod, "Uploaded recoloured headlight beams for the Paint Car preview vehicle.");
    if (first & 2) platform->log(mod, "Uploaded recoloured taillight beams for the Paint Car preview vehicle.");
}

} // namespace

bool install_beam_preview(const FH2ModApi& api, FH2Mod* handle, const void* image) {
    platform = &api;
    mod = handle;
    base = reinterpret_cast<std::uintptr_t>(image);
    if (!original_upload_matches(api)) {
        api.log(handle, "Headlight beam preview was disabled because its upload code could not be verified.");
        return false;
    }
    return api.hook_function(handle, "Paint Car headlight beam upload", reinterpret_cast<void*>(base + upload_rva),
                             reinterpret_cast<void*>(upload_beams), &original_upload) != nullptr;
}

void set_beam_preview(std::uintptr_t context, std::uintptr_t car, const bulbs::Lighting& colours) {
    std::uintptr_t proxy = 0, actual = 0, asset = 0;
    if ((!colours.front && !colours.rear) || !context || !car ||
        !read(car + 0x4D38, proxy) || !read(proxy + 8, actual) ||
        !valid_renderer(actual) || !read(actual + 0x1278, asset) || !asset) {
        clear_beam_preview();
        return;
    }
    const auto pack = [](const bulbs::Colour& colour) {
        if (!colour) return invalid_index;
        return unsigned(colour->red) | (unsigned(colour->green) << 8) | (unsigned(colour->blue) << 16);
    };
    editor_context = context;
    editor_car = car;
    renderer_asset = asset;
    renderer = actual;
    packed_colours = pack(colours.front) | (std::uint64_t{pack(colours.rear)} << 32);
}

void clear_beam_preview() {
    packed_colours = no_colours;
    renderer = 0;
    renderer_asset = 0;
    editor_context = 0;
    editor_car = 0;
    reported = 0;
}
