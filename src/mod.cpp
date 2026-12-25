#include "fh2mod.h"
#include "selector.h"

#include <windows.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

constexpr auto minimum_platform = "2.9.10";
constexpr std::uint32_t minimum_api = 9;
constexpr DWORD fh2_timestamp = 0x565501ED;
constexpr DWORD fh2_image_size = 0x03A18000;

const FH2ModApi* platform = nullptr;
FH2Mod* mod = nullptr;

bool supported_platform(const char* version) {
    unsigned major = 0;
    unsigned minor = 0;
    unsigned patch = 0;
    if (!version || std::sscanf(version, "%u.%u.%u", &major, &minor, &patch) != 3) return false;
    if (major != 2) return major > 2;
    if (minor != 9) return minor > 9;
    return patch >= 10;
}

template <typename T>
bool read_game(std::uintptr_t address, T& result) {
    SIZE_T size = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                             &result, sizeof(result), &size) && size == sizeof(result);
}

bool supported_game(const void* image) {
    const auto base = reinterpret_cast<std::uintptr_t>(image);
    IMAGE_DOS_HEADER dos{};
    if (!read_game(base, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
        dos.e_lfanew < static_cast<LONG>(sizeof(dos)) || dos.e_lfanew > 0x1000) return false;

    IMAGE_NT_HEADERS64 nt{};
    return read_game(base + dos.e_lfanew, nt) && nt.Signature == IMAGE_NT_SIGNATURE
           && nt.FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64
           && nt.FileHeader.TimeDateStamp == fh2_timestamp
           && nt.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC
           && nt.OptionalHeader.SizeOfImage == fh2_image_size;
}

#if PIMP_MY_BULBS_TRACE
enum class Observation { event, stock_tile, focused_tile };

struct ProbeBytes {
    std::uint8_t data[8];
    std::size_t length;
};

struct Probe {
    std::uintptr_t rva;
    ProbeBytes expected;
    const char* name;
    const char* reached;
    Observation observation = Observation::event;
    std::atomic<bool> observed{false};
};

// The stock append sites have the item in RBX and the backing collection in RAX.
constexpr ProbeBytes append_bytes{{0x4C, 0x8B, 0xC3, 0x8B, 0x50, 0x30}, 6};

// Instruction boundaries after the prologues in the verified FH2 image.
Probe probes[]{
    {0xD3D14B, {{0x48, 0x8B, 0xF1, 0xE8, 0x2D, 0xBC, 0xFB, 0xFF}, 8},
     "Paint Car initialization", "The native Paint Car scene initialized."},
    {0xD39D57, {{0x48, 0x8B, 0xF9, 0x45, 0x33, 0xFF}, 6},
     "Paint colour picker initialization", "The native livery colour picker initialized."},
    {0x92F4C3, {{0xB2, 0x01, 0x48, 0x8B, 0xCB}, 5},
     "UI vehicle headlight activation", "The native UI vehicle headlight activation path ran."},
    {0xD4CC3A, append_bytes,
     "Paint Car stock tile 1", nullptr, Observation::stock_tile},
    {0xD4CD77, append_bytes,
     "Paint Car stock tile 2", nullptr, Observation::stock_tile},
    {0xD4CEB1, append_bytes,
     "Paint Car stock tile 3", nullptr, Observation::stock_tile},
    {0xD4CFE9, append_bytes,
     "Paint Car stock tile 4", nullptr, Observation::stock_tile},
    {0xD4D103, append_bytes,
     "Paint Car stock tile 5", nullptr, Observation::stock_tile},
    {0xD4D223, append_bytes,
     "Paint Car stock tile 6", nullptr, Observation::stock_tile},
    {0xD40A8E, {{0x48, 0x8D, 0x93, 0x80, 0x00, 0x00, 0x00}, 7},
     "Paint Car stock focus", nullptr, Observation::focused_tile},
};

bool describe_tile(const FH2Context& context, const Probe& probe, char* message, std::size_t capacity) {
    // LiveryPaintItemData stores the part ID at +0x78 and the stock identifier at +0x80.
    constexpr std::uintptr_t part_offset = 0x78;
    constexpr std::uintptr_t name_offset = 0x80;
    constexpr std::uintptr_t string_size_offset = 0x10;
    constexpr std::uintptr_t string_capacity_offset = 0x18;
    constexpr std::uintptr_t collection_count_offset = 0x30;
    const auto item = context.rbx;
    const auto identifier = item + name_offset;
    std::uint32_t part = 0;
    std::uint64_t size = 0;
    std::uint64_t storage = 0;
    if (!item || !read_game(item + part_offset, part) ||
        !read_game(identifier + string_size_offset, size) ||
        !read_game(identifier + string_capacity_offset, storage) ||
        size == 0 || size > 63 || size > storage) return false;

    std::uintptr_t chars = identifier;
    if (storage >= 16 && !read_game(identifier, chars)) return false;
    char name[64]{};
    SIZE_T copied = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(chars), name,
                           static_cast<SIZE_T>(size), &copied) || copied != size) return false;
    for (std::size_t i = 0; i < size; ++i) {
        const auto c = static_cast<unsigned char>(name[i]);
        if (c < 0x20 || c > 0x7E) return false;
    }

    if (probe.observation == Observation::focused_tile) {
        std::snprintf(message, capacity, "Paint Car focused stock tile %s (part %u).", name, part);
        return true;
    }

    std::uint32_t index = 0;
    if (!context.rax || !read_game(context.rax + collection_count_offset, index) || index > 64) return false;
    std::snprintf(message, capacity, "Paint Car stock append at index %u: %s (part %u).", index, name, part);
    return true;
}

void observe(FH2Context* context, void* user) {
    auto& probe = *static_cast<Probe*>(user);
    if (probe.observed.load(std::memory_order_relaxed)) return;
    char message[160];
    const char* text = probe.reached;
    if (probe.observation != Observation::event) {
        if (!describe_tile(*context, probe, message, sizeof(message))) return;
        text = message;
    }
    if (!probe.observed.exchange(true, std::memory_order_relaxed)) platform->log(mod, text);
}

void install_probes(const void* image) {
    constexpr auto hook_size = offsetof(FH2ModApi, hook_instruction)
                               + sizeof(platform->hook_instruction);
    if (platform->size < hook_size || !platform->hook_instruction || !platform->enable_hooks) return;

    const auto base = reinterpret_cast<std::uintptr_t>(image);
    for (auto& probe : probes) {
        const auto address = base + probe.rva;
        std::uint8_t actual[sizeof(probe.expected.data)]{};
        if (!read_game(address, actual) ||
            std::memcmp(actual, probe.expected.data, probe.expected.length) != 0) {
            char message[128];
            std::snprintf(message, sizeof(message), "Skipped the %s probe because its game bytes could not be verified.", probe.name);
            platform->log(mod, message);
            continue;
        }

        if (FH2Hook* hook = platform->hook_instruction(mod, probe.name, reinterpret_cast<void*>(address),
                                                       observe, &probe)) {
            platform->enable_hooks(mod, hook);
        }
    }
}
#endif

DWORD WINAPI check_game(LPVOID) {
    const void* image = platform->wait_for_code(INFINITE);
    if (!image || !supported_game(image)) {
        platform->log(mod, "The game image could not be verified for Pimp My Bulbs.");
        return 0;
    }

    platform->log(mod, "The FH2 game image was verified.");
    // Let the platform's startup hook registrations settle before installing
    // the palette group on loader builds that start many mod workers at once.
    Sleep(8000);
    install_selector(*platform, mod, image);
#if PIMP_MY_BULBS_TRACE
    install_probes(image);
#endif
    return 0;
}

} // namespace

FH2MOD_EXPORT int fh2mod_init(const FH2ModApi* api) {
    constexpr auto required_size = offsetof(FH2ModApi, wait_for_code) + sizeof(api->wait_for_code);
    if (!api || api->size < required_size || api->api_version < minimum_api ||
        !api->register_mod || !api->log || !api->wait_for_code) return 0;

    FH2ModInfo info{};
    info.size = sizeof(info);
    info.name = "FH2 Pimp My Bulbs";
    info.version = PIMP_MY_BULBS_VERSION;
    info.platform_version = minimum_platform;
    info.description = "Paint headlight and taillight bulbs, beams, and glass for each owned car.";
    info.github_repo = "suderek22/FH2-PimpMyBulbs";
    info.check_updates = 1;
    mod = api->register_mod(&info);
    if (!mod) return 0;

    if (!supported_platform(api->platform_version)) {
        api->log(mod, "Pimp My Bulbs requires FH2 Mod Platform 2.9.10 or later.");
        return 0;
    }

    platform = api;
    if (!register_selector_icons(*api, mod)) {
        api->log(mod, "The Paint Car selector icons could not be registered.");
        return 0;
    }
    if (HANDLE worker = CreateThread(nullptr, 0, check_game, nullptr, 0, nullptr)) {
        CloseHandle(worker);
    } else {
        api->log(mod, "The Pimp My Bulbs startup check could not be started.");
    }
    return 0;
}
