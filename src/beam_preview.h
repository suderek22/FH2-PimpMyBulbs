#pragma once

#include "fh2mod.h"
#include "lighting.h"

bool install_beam_preview(const FH2ModApi& api, FH2Mod* mod, const void* image);
void set_beam_preview(std::uintptr_t context, std::uintptr_t car, const bulbs::Lighting& colours);
void clear_beam_preview();
bulbs::Lighting confirmed_car_colours(std::uintptr_t car);
void log_editor_glass_models(std::uintptr_t car);
void remember_car_colours(std::uintptr_t car, const bulbs::Lighting& colours);
