#pragma once

#include "fh2mod.h"

#include <array>
#include <cstring>

namespace bulbs {

inline const wchar_t* lamp_label(const FH2ModApi& api, unsigned group) {
    struct Translation {
        const char* locale;
        std::array<const wchar_t*, 2> names;
    };
    static constexpr Translation translations[]{
        {"EN", {L"PAINT HEADLIGHTS", L"PAINT TAILLIGHTS"}},
        {"GB", {L"PAINT HEADLIGHTS", L"PAINT TAILLIGHTS"}},
        {"BR", {L"PINTAR FARÓIS", L"PINTAR LANTERNAS TRASEIRAS"}},
        {"CHT", {L"車頭燈", L"車尾燈"}},
        {"CZ", {L"NALAKOVAT SVĚTLOMETY", L"NALAKOVAT ZADNÍ SVĚTLA"}},
        {"DE", {L"SCHEINWERFER LACKIEREN", L"RÜCKLEUCHTEN LACKIEREN"}},
        {"ES", {L"PINTAR FAROS", L"PINTAR PILOTOS TRASEROS"}},
        {"FR", {L"PEINDRE LES PHARES", L"PEINDRE LES FEUX ARRIÈRE"}},
        {"HU", {L"FÉNYSZÓRÓK FESTÉSE", L"HÁTSÓ LÁMPÁK FESTÉSE"}},
        {"IT", {L"VERNICIA FARI", L"VERNICIA LUCI POSTERIORI"}},
        {"JP", {L"ヘッドライト", L"テールライト"}},
        {"KO", {L"전조등 도색", L"후미등 도색"}},
        {"MX", {L"PINTAR FAROS", L"PINTAR LUCES TRASERAS"}},
        {"NL", {L"KOPLAMPEN SPUITEN", L"ACHTERLICHTEN SPUITEN"}},
        {"PL", {L"MALUJ REFLEKTORY", L"MALUJ TYLNE ŚWIATŁA"}},
        {"RU", {L"ПОКРАСИТЬ ФАРЫ", L"ПОКРАСИТЬ ЗАДНИЕ ФОНАРИ"}},
    };

#if FH2MOD_API_VERSION >= 10
    constexpr auto required_size = offsetof(FH2ModApi, game_language) + sizeof(api.game_language);
    char locale[16]{};
    if (api.api_version >= 10 && api.size >= required_size && api.game_language &&
        api.game_language(locale, sizeof(locale))) {
        for (const auto& entry : translations) {
            if (std::strcmp(locale, entry.locale) == 0) return entry.names[group];
        }
    }
#else
    (void)api;
#endif
    return translations[0].names[group];
}

} // namespace bulbs
