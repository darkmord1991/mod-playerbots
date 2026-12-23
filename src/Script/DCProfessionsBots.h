/*
 * DarkChaos addition to mod-playerbots.
 *
 * Greater glyphs (DC professions, phase 6): a greater glyph and the glyph it improves must never be inscribed
 * together. Players are refused by a cast check in the DC professions script; bots set glyphs with
 * Player::SetGlyph, which skips that check, so the glyph code here asks these instead.
 *
 * Mirror of the DC professions bot API. Declared rather than included: scripts.lib does not export its include
 * directory to modules.lib. Keep in sync with src/server/scripts/DC/Professions/dc_professions.h. These functions
 * only read what the worldserver loaded at startup, so any map thread may call them.
 */

#ifndef PLAYERBOTS_DCPROFESSIONSBOTS_H
#define PLAYERBOTS_DCPROFESSIONSBOTS_H

#include "Define.h"

class Player;

namespace DCProfessionsBots
{
    // The two glyphs (GlyphProperties ids) are a greater glyph and the glyph it improves.
    bool GlyphsLinked(uint32 glyph, uint32 other);

    // The glyph's partner sits in a glyph slot of the player's active spec other than slot.
    bool GlyphConflicts(Player const* player, uint32 glyph, uint8 slot);

    // The greater glyph that improves this one, or 0. The caller checks the level and class its item needs.
    uint32 GreaterGlyph(uint32 glyph);
}

#endif
