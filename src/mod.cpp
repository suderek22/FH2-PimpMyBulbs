#include "fh2mod.h"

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
struct Probe {
    std::uintptr_t rva;
    std::uint8_t expected[8];
    std::size_t length;
    const char* name;
    const char* reached;
    std::atomic<bool> observed{false};
};

// Instruction boundaries after the prologues in the verified FH2 image.
Probe probes[]{
    {0xD3D14B, {0x48, 0x8B, 0xF1, 0xE8, 0x2D, 0xBC, 0xFB, 0xFF}, 8,
     "Paint Car initialization", "The native Paint Car scene initialized."},
    {0xD39D57, {0x48, 0x8B, 0xF9, 0x45, 0x33, 0xFF}, 6,
     "Paint colour picker initialization", "The native livery colour picker initialized."},
    {0x92F4C3, {0xB2, 0x01, 0x48, 0x8B, 0xCB}, 5,
     "UI vehicle headlight activation", "The native UI vehicle headlight activation path ran."},
};

void observe(FH2Context*, void* user) {
    auto& probe = *static_cast<Probe*>(user);
    if (!probe.observed.exchange(true, std::memory_order_relaxed)) {
        platform->log(mod, probe.reached);
    }
}

void install_probes(const void* image) {
    constexpr auto hook_size = offsetof(FH2ModApi, hook_instruction)
                               + sizeof(platform->hook_instruction);
    if (platform->size < hook_size || !platform->hook_instruction || !platform->enable_hooks) return;

    const auto base = reinterpret_cast<std::uintptr_t>(image);
    for (auto& probe : probes) {
        const auto address = base + probe.rva;
        std::uint8_t actual[sizeof(probe.expected)]{};
        if (!read_game(address, actual) || std::memcmp(actual, probe.expected, probe.length) != 0) {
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
    info.description = "Development build for Paint Car headlight and taillight colour.";
    info.offline_only = 1;
    mod = api->register_mod(&info);
    if (!mod) return 0;

    if (!supported_platform(api->platform_version)) {
        api->log(mod, "Pimp My Bulbs requires FH2 Mod Platform 2.9.10 or later.");
        return 0;
    }

    platform = api;
    if (HANDLE worker = CreateThread(nullptr, 0, check_game, nullptr, 0, nullptr)) {
        CloseHandle(worker);
    } else {
        api->log(mod, "The Pimp My Bulbs startup check could not be started.");
    }
    return 0;
}
