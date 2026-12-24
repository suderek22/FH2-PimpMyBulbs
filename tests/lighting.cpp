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

    std::ofstream(path, std::ios::binary | std::ios::trunc) << "invalid";
    saved = store.load(car);
    check(!saved.front && !saved.rear, "Invalid records must fall back to factory colours");
    check(std::filesystem::remove(path), "Could not remove the test record");
    check(std::filesystem::remove(directory), "Test storage still contains temporary files");
}
