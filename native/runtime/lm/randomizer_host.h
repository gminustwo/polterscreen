// The randomizer (launcher.cpp), as the menu's host asks for it (overlay_host.cpp): rickfay's A Link Between Worlds
// Randomizer fetched, run on the player's dump, and its seeds kept as game mods.
#pragma once

#include <string>
#include "lm/randomizer.h"

unsigned lm_randomizer_changes(void);                               ///< Raised as the snapshot changes
bool lm_randomizer_snapshot(LM::Randomizer::Snapshot& out);        ///< True: the seeds or the one played changed since the last call
void lm_randomizer_options(const std::string& values);              ///< Kept in settings.ini [randomizer]
void lm_randomizer_make(const std::string& seed);
void lm_randomizer_cancel(void);
void lm_randomizer_use(const std::string& folder);
void lm_randomizer_page(void);
