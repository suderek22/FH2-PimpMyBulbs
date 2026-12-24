#include "fh2mod.h"

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>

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
bool read_header(std::uintptr_t address, T& result) {
    SIZE_T size = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                             &result, sizeof(result), &size) && size == sizeof(result);
}

bool supported_game(const void* image) {
    const auto base = reinterpret_cast<std::uintptr_t>(image);
    IMAGE_DOS_HEADER dos{};
    if (!read_header(base, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE ||
        dos.e_lfanew < static_cast<LONG>(sizeof(dos)) || dos.e_lfanew > 0x1000) return false;

    IMAGE_NT_HEADERS64 nt{};
    return read_header(base + dos.e_lfanew, nt) && nt.Signature == IMAGE_NT_SIGNATURE
           && nt.FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64
           && nt.FileHeader.TimeDateStamp == fh2_timestamp
           && nt.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC
           && nt.OptionalHeader.SizeOfImage == fh2_image_size;
}

DWORD WINAPI check_game(LPVOID) {
    const void* image = platform->wait_for_code(INFINITE);
    if (!image || !supported_game(image)) {
        platform->log(mod, "The game image could not be verified for Pimp My Bulbs.");
        return 0;
    }

    platform->log(mod, "The FH2 game image was verified. Paint Car and lighting integration is pending.");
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
