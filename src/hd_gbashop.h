// GBA shop in the Village of Outcasts (DarkWorldShopsGba): the GBA version puts a
// shop in the ruined house of area 0x58, selling a Bee, a Golden Bee and a
// fairy (hd_gbashop.c)
#ifndef ZELDA3_HD_GBASHOP_H_
#define ZELDA3_HD_GBASHOP_H_

#include "types.h"

// Shop item kinds (sprite_subtype2 of sprite 0xBB), after the game's 7-13
enum {
  kGbaShop_GoldBeeShow = 14,  // the Golden Bee on show, not for sale
  kGbaShop_GoldBee = 15,      // 88 rupees
  kGbaShop_Fairy = 16,        // 77 rupees
  kGbaShop_Bee = 17,          // 8 rupees
};

// Overworld (area 0x58): the building is drawn in overworld.c
// (Overworld_GbaAddTiles). Entrance index (kOverworld_Entrance_*) for the door at pos, -1 if none
int GbaShop_Entrance(uint16 pos);
// Room: header, tiles, shopkeeper and items
const uint8 *GbaShop_Header(int room, const uint8 *p);
void GbaShop_AfterRoomDraw(void);
bool GbaShop_PrepShopkeeper(int k);
uint16 GbaShop_ClerkMessage(int k, uint16 msg);
void GbaShop_ClerkGreeted(int k, uint16 msg);
void GbaShop_Item(int k);
// Item receipt: bottle content for the fairy or Golden Bee just bought, 0 if none
int GbaShop_TakeBottleFill(uint8 item);

#endif  // ZELDA3_HD_GBASHOP_H_
