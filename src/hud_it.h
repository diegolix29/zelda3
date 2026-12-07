#ifndef ZELDA3_HUD_IT_H_
#define ZELDA3_HUD_IT_H_

#include "types.h"

// Menu Start in italiano (lingua dei dialoghi "it"): le scritte si disegnano
// con caratteri piu' stretti di quelli del gioco in caselle del BG3 libere
// mentre il menu e' aperto (quelle del testo dei dialoghi)
bool HudIt_Active(void);
// Spanish dialogue language ("es"): the options menu, the modern item menu
// and the button hints in Spanish
bool HudEs_Active(void);
// French ("fr", the European French of the PAL game, and "fr-c") and German
// ("de"): menus and game graphics in the words of the official SNES versions
bool HudFr_Active(void);
bool HudDe_Active(void);
// The game's own graphics translated (life, maps, Start menu): Italian or
// Spanish
bool HudIt_MenuActive(void);

// French and German with the HUD of their official version in the assets
// (extracted from the translated ROM with the dialogue): the Start menu
// draws its tilemaps, which have no ITEM and DO headers
bool HudLang_Official(void);
enum {
  kHudLang_Items,      // 560 words: item names (320), bottles (128), powder,
                       // flute (32), mirror, bows (48), as in the US ROM
  kHudLang_Abilities,  // 80
  kHudLang_Gloves,     // 20
  kHudLang_Pendants,   // 90
  kHudLang_Crystals,   // 90
  kHudLang_Equipment,  // 16
  kHudLang_LifeRow,    // 12: the right part of the HUD's first row
  kHudLang_Tables,
};
// The 3bpp sprite sheet of the official version that has words drawn in it
// (title, ending, floors of the map), or NULL
const uint8 *HudLang_SpriteSheet(int sheet);
// The French version writes the floors in its own way (RC, 1e, -1)
bool HudLang_FrenchFloors(void);
// The table of the official version, or NULL
const uint16 *HudLang_Table(int table);
// Writes n map entries of the official version; the German tiles 0x200 and
// up (its extra Start menu words) are copied to the BG3 tiles of the
// dialogue text from tile, one for each entry
void HudLang_Put(uint16 *dst, const uint16 *src, int n, int tile);
// Name of an item the official tables don't have (gold potion, not
// assigned), drawn like HudIt_DrawItemName; false if the official one is used
bool HudLang_DrawModItemName(uint16 *dst, int item, int btn_index);

// Intestazioni dei riquadri
enum {
  kHudItLabel_Item,       // "STRUMENTO" (ITEM)
  kHudItLabel_Do,         // "AZIONE" (DO)
  kHudItLabel_Equipment,  // "EQUIPAGGIAMENTO" (EQUIPMENT)
  kHudItLabel_Dungeon,    // "LABIRINTO" (DUNGEON ITEM)
  kHudItLabel_Pendants,   // "AMULETI" (PENDANTS)
  kHudItLabel_Crystals,   // "CRISTALLI" (CRYSTALS)
};
// Scrive l'intestazione a partire da dst (n caselle)
void HudIt_DrawLabel(uint16 *dst, int label);
void HudIt_DrawFsSwordsLabel(uint16 *dst);
const char *HudIt_FsSwordsName(void);
// Lettera del carattere piccolo delle intestazioni (5 righe, '#' acceso;
// solo maiuscole, punto, apostrofo e spazio), NULL se manca
const char *const *HudIt_SmallGlyph(char c);
// Letter of the narrow font of the item names (6 rows, '#' lit; capitals,
// apostrophe, full stop, exclamation mark, space, 1-3), NULL if missing
const char *const *HudIt_NarrowGlyph(char c);

// Abilita' del riquadro AZIONE (0 ALZA, 1 LEGGI, 2 PARLA, 3 TIRA, 4 CORRI,
// 5 NUOTA) nella riga di 5 caselle dst; level e' il livello di ALZA (1-3);
// wide: lettere larghe del gioco (le colonne devono essere staccate)
void HudIt_DrawAbility(uint16 *dst, int ability, int level, bool wide);

// Nome dell'oggetto selezionato nel riquadro 8x2 (dst = prima casella in alto
// a sinistra, righe da 32 caselle)
void HudIt_DrawItemName(uint16 *dst, int item, int btn_index);
// Italian name of an item, with '\n' where the classic box breaks the line
const char *HudIt_ItemNameFor(int item);

typedef struct Ppu Ppu;
// "VITA" al posto di "LIFE" nell'HUD, "MAPPA" e "LIVELLO" al posto di "MAP"
// e "LEVEL" nella mappa dei labirinti, solo mentre la PPU disegna il fotogramma
void HudIt_BeforeRender(Ppu *ppu);
void HudIt_AfterRender(Ppu *ppu);
// French and German: the HUD graphics and the life label of their official
// version while the PPU draws, before and after every other change
void HudLang_BeforeRender(Ppu *ppu);
void HudLang_AfterRender(Ppu *ppu);
// The letters of the weathervane in the dialogue language: the 8x8 tile to
// use, not flipped, for quadrant q of a map16 block with these four map8
// entries (the tile graphics at chr_base), or NULL to use the game's tile
const uint16 *HudIt_AreaChr(const Ppu *ppu, int chr_base, const uint16 *entries, int q);

#endif  // ZELDA3_HUD_IT_H_
