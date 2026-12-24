#pragma once

#include "fh2mod.h"
#include "lighting.h"

bool install_beam_preview(const FH2ModApi& api, FH2Mod* mod, const void* image);
void set_beam_preview(std::uintptr_t context, std::uintptr_t car, const bulbs::Lighting& colours);
void clear_beam_preview();
