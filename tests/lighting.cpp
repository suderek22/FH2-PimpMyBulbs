#include "lighting.h"

#include <windows.h>

#include <cstdlib>
#include <fstream>
#include <iostream>

namespace {

void check(bool condition, const char* message) {
    if (condition) return;
    std::cerr << message << '\n';
    std::exit(1);
}

bool is_colour(const bulbs::Colour& colour, bulbs::Rgb expected) {
    return colour && colour->red == expected.red && colour->green == expected.green
           && colour->blue == expected.blue;
}

} // namespace

int main() {
    using namespace bulbs;

    const auto root = std::filesystem::temp_directory_path();
    wchar_t temporary[MAX_PATH]{};
    check(GetTempFileNameW(root.c_str(), L"pmb", 0, temporary) != 0, "Test storage allocation failed");
    const std::filesystem::path directory(temporary);
    check(std::filesystem::remove(directory), "Test storage setup failed");
    const LightingStore store(directory);
    const GarageKey car{1, 2};
    const Rgb blue{0, 40, 255};
    const Rgb red{255, 0, 10};
    LightingEdit edit(car, store.load(car));
    check(!edit.visible().front && !edit.visible().rear, "Missing records must use factory colours");

    edit.begin_picker(LampGroup::headlights);
    edit.preview(blue);
    check(is_colour(edit.visible().front, blue) && !edit.visible().rear, "Front preview changed rear");
    edit.cancel_picker();
    check(!edit.visible().front, "Cancelling must restore the prior selection");

    edit.begin_picker(LampGroup::headlights);
    edit.preview(blue);
    edit.confirm_picker();
    edit.begin_picker(LampGroup::taillights);
    edit.preview(red);
    check(!edit.save(store), "An unconfirmed preview must never be saved");
    edit.confirm_picker();
    check(edit.save(store), "Confirmed colours failed to save");
    auto saved = store.load(car);
    check(is_colour(saved.front, blue) && is_colour(saved.rear, red), "Saved pair did not round-trip");
    check(!store.load({1, 3}).front && !store.load({2, 2}).rear, "Garage or profile identity leaked");

    edit.begin_picker(LampGroup::headlights);
    edit.preview({});
    edit.confirm_picker();
    edit.discard();
    check(is_colour(edit.visible().front, blue), "Discard must restore the last saved record");

    edit.begin_picker(LampGroup::headlights);
    edit.preview({});
    edit.confirm_picker();
    check(edit.save(store), "Factory reset failed to save");
    saved = store.load(car);
    check(!saved.front && is_colour(saved.rear, red), "Factory reset must affect only its own group");

    const auto path = std::filesystem::directory_iterator(directory)->path();
    check(std::filesystem::file_size(path) == 13 && !saved.front_glass && !saved.rear_glass,
          "Existing lamp-only records must stay compatible");
    const HANDLE locked = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                     OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    check(locked != INVALID_HANDLE_VALUE, "Could not set up a failed replacement");
    edit.begin_picker(LampGroup::headlights);
    edit.preview(blue);
    edit.confirm_picker();
    check(!edit.save(store), "Replacement should fail while the record cannot be deleted");
    CloseHandle(locked);
    edit.discard();
    check(!edit.visible().front && is_colour(store.load(car).rear, red), "Failed save changed the saved record");

    saved = store.load(car);
    saved.front_glass = GlassTint{blue, 61};
    saved.rear_glass = GlassTint{red, 173};
    check(store.save(car, saved), "Glass tints failed to save");
    saved = store.load(car);
    check(!saved.front && is_colour(saved.rear, red), "Adding glass tints changed the bulb colours");
    check(saved.front_glass && is_colour(saved.front_glass->colour, blue) && saved.front_glass->opacity == 61,
          "Front glass tint did not round-trip");
    check(saved.rear_glass && is_colour(saved.rear_glass->colour, red) && saved.rear_glass->opacity == 173,
          "Rear glass tint did not round-trip");
    LightingEdit tinted(car, saved);
    tinted.begin_picker(LampGroup::headlights);
    tinted.preview(red);
    tinted.confirm_picker();
    check(tinted.save(store) && store.load(car).front_glass && store.load(car).rear_glass,
          "Saving a bulb colour discarded glass tints");

    std::ofstream(path, std::ios::binary | std::ios::trunc) << "invalid";
    saved = store.load(car);
    check(!saved.front && !saved.rear && !saved.front_glass && !saved.rear_glass,
          "Invalid records must fall back to factory colours");
    check(std::filesystem::remove(path), "Could not remove the test record");
    check(std::filesystem::remove(directory), "Test storage still contains temporary files");
}
