#include "lighting.h"

#include <windows.h>

#include <array>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>
#include <utility>

namespace bulbs {
namespace {

// Version 1 stores two optional RGB lamp colours. Version 2 appends two
// optional RGB glass tints with an independent opacity byte per lens group.
using Record = std::array<std::uint8_t, 23>;
constexpr Record empty_record{'P', 'M', 'B', 'L'};
constexpr std::size_t lamp_record_size = 13;
constexpr std::size_t front_offset = 5;
constexpr std::size_t rear_offset = 9;
constexpr std::size_t front_glass_offset = lamp_record_size;
constexpr std::size_t rear_glass_offset = 18;

Colour decode(const Record& bytes, std::size_t offset) {
    if (bytes[offset] == 0) return {};
    return Rgb{bytes[offset + 1], bytes[offset + 2], bytes[offset + 3]};
}

void encode(Record& bytes, std::size_t offset, const Colour& colour) {
    if (!colour) return;
    bytes[offset] = 1;
    bytes[offset + 1] = colour->red;
    bytes[offset + 2] = colour->green;
    bytes[offset + 3] = colour->blue;
}

std::optional<GlassTint> decode_glass(const Record& bytes, std::size_t offset) {
    const auto colour = decode(bytes, offset);
    if (!colour) return {};
    return GlassTint{*colour, bytes[offset + 4]};
}

void encode_glass(Record& bytes, std::size_t offset, const std::optional<GlassTint>& tint) {
    if (!tint) return;
    encode(bytes, offset, tint->colour);
    bytes[offset + 4] = tint->opacity;
}

Colour& select(Lighting& lighting, LampGroup group) {
    return group == LampGroup::headlights ? lighting.front : lighting.rear;
}

} // namespace

LightingStore::LightingStore(std::filesystem::path directory)
    : directory_(std::move(directory)) {}

std::filesystem::path LightingStore::record_path(GarageKey key) const {
    std::wostringstream name;
    name.imbue(std::locale::classic());
    name << std::hex << std::setfill(L'0') << std::setw(16) << key.profile
         << L'-' << std::setw(16) << key.vehicle << L".pmb";
    return directory_ / name.str();
}

Lighting LightingStore::load(GarageKey key) const {
    std::ifstream input(record_path(key), std::ios::binary);
    Record bytes{};
    if (!input.read(reinterpret_cast<char*>(bytes.data()), lamp_record_size)) return {};
    for (std::size_t i = 0; i < front_offset - 1; ++i) {
        if (bytes[i] != empty_record[i]) return {};
    }
    const auto version = bytes[front_offset - 1];
    if (version == 2) {
        if (!input.read(reinterpret_cast<char*>(bytes.data() + lamp_record_size),
                        bytes.size() - lamp_record_size) ||
            bytes[front_glass_offset] > 1 || bytes[rear_glass_offset] > 1) return {};
    } else if (version != 1) {
        return {};
    }
    if (input.peek() != std::char_traits<char>::eof()) return {};
    if (bytes[front_offset] > 1 || bytes[rear_offset] > 1) return {};
    return {decode(bytes, front_offset), decode(bytes, rear_offset),
            decode_glass(bytes, front_glass_offset), decode_glass(bytes, rear_glass_offset)};
}

bool LightingStore::save(GarageKey key, const Lighting& lighting) const {
    std::error_code error;
    std::filesystem::create_directories(directory_, error);
    if (error) return false;

    const auto destination = record_path(key);
    Record bytes = empty_record;
    const bool has_glass = lighting.front_glass || lighting.rear_glass;
    bytes[front_offset - 1] = has_glass ? 2 : 1;
    const DWORD record_size = has_glass ? static_cast<DWORD>(bytes.size()) : lamp_record_size;
    encode(bytes, front_offset, lighting.front);
    encode(bytes, rear_offset, lighting.rear);
    encode_glass(bytes, front_glass_offset, lighting.front_glass);
    encode_glass(bytes, rear_glass_offset, lighting.rear_glass);

    wchar_t temporary[MAX_PATH]{};
    if (!GetTempFileNameW(directory_.c_str(), L"pmb", 0, temporary)) return false;

    bool written = false;
    HANDLE file = CreateFileW(temporary, GENERIC_WRITE, 0, nullptr, TRUNCATE_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        DWORD count = 0;
        written = WriteFile(file, bytes.data(), record_size, &count, nullptr)
                  && count == record_size && FlushFileBuffers(file);
        CloseHandle(file);
    }

    if (written && MoveFileExW(temporary, destination.c_str(),
                               MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFileW(temporary);
    return false;
}

LightingEdit::LightingEdit(GarageKey key, Lighting saved)
    : key_(key), saved_(saved), pending_(saved) {}

void LightingEdit::begin_picker(LampGroup group) {
    picker_ = Picker{group, select(pending_, group)};
}

void LightingEdit::preview(Colour colour) {
    if (picker_) picker_->colour = colour;
}

void LightingEdit::confirm_picker() {
    if (!picker_) return;
    select(pending_, picker_->group) = picker_->colour;
    picker_.reset();
}

void LightingEdit::cancel_picker() {
    picker_.reset();
}

void LightingEdit::discard() {
    picker_.reset();
    pending_ = saved_;
}

Lighting LightingEdit::visible() const {
    Lighting lighting = pending_;
    if (picker_) select(lighting, picker_->group) = picker_->colour;
    return lighting;
}

bool LightingEdit::save(const LightingStore& store) {
    if (picker_ || !store.save(key_, pending_)) return false;
    saved_ = pending_;
    return true;
}

} // namespace bulbs
