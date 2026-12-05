// Modern item menu (option ModernItemMenu): the START menu drawn in HD over
// the game in two pages, Items (the item grid) and Quest (equipment, pendants
// and crystals), with the name of what the cursor is on. The game logic of
// the menu stays the original one (hud.c); only the drawing is new and the
// original menu (BG3) is not shown.
#ifndef ZELDA3_HD_INV_H_
#define ZELDA3_HD_INV_H_

#include "types.h"

typedef struct Ppu Ppu;

// Option ModernItemMenu on (it brings the extended inventory with it)
bool HdInv_Option(void);
// Option on and START menu open during the game (also while it opens/closes)
bool HdInv_Enabled(void);
// The cursor is on a side arrow of the modern menu (A there changes page)
bool HdInv_OnSideArrow(void);
// The modern menu shows its map page
bool HdInv_OnMapPage(void);
// Pixels of BG3VOFS per frame while the menu opens and closes (the scroll of
// the original menu only times the opening)
int HdInv_MenuStep(void);
// From Hud_NormalMenu: page change and the Quest page; true = keys used
bool HdInv_HandleInput(void);
// Around the PPU drawing: the original menu (BG3) is hidden
void HdInv_BeforeRender(Ppu *ppu);
void HdInv_AfterRender(Ppu *ppu);
// Draws the menu in the frame (at the SNES resolution times scale); also
// the modern dungeon map opened by itself
void HdInv_Draw(uint8 *pixels, int pitch, int width, int height, int scale);

// Modern dungeon map (option ModernDungeonMap). With X for items and the
// modern item menu it is the third page of the menu: from
// Module07_00_PlayerControl, true = the map button opens the menu on it.
bool HdInv_OpenMapPage(void);
// Otherwise it is drawn over the dungeon map module (14/3), with the game
// kept on the screen behind it instead of the fades to black
bool HdInv_MapScreen(void);
bool HdInv_MapHasGame(void);
bool HdInv_MapShotScroll(int *x, int *y);
// From DungeonMap_HandleMovementInput: the arrows choose the floor; true =
// the original floor scroll does not run
bool HdInv_MapHandleInput(void);
// From ZeldaDrawPpuFrame before the menu blur: keeps the game frame while
// the map opens and puts it back while the map is on
void HdInv_MapBackdrop(uint8 *pixels, int pitch, int width, int height);

#endif  // ZELDA3_HD_INV_H_
