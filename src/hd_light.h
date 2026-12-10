// Illuminazione dinamica (luci attorno al fuoco, stanze buie)
#ifndef ZELDA3_HD_LIGHT_H_
#define ZELDA3_HD_LIGHT_H_

#include "types.h"

typedef struct Ppu Ppu;


// Prima e dopo il disegno della PPU: sospende il buio originale delle stanze buie
void HdLight_BeforeRender(Ppu *ppu);
void HdLight_AfterRender(Ppu *ppu);
// The game's darkness (fixed color subtraction, Lantern cone on BG1 of the
// subscreen) was left out of this frame's render: HdLight_Apply replaces it
bool HdLight_DarkOverride(void);
// The darkness of the game suspended also on another copy of the PPU's layer
// settings (the room left, during the fast transitions)
void HdLight_SuspendDark(Ppu *ppu);
// Applica luci e buio all'immagine appena disegnata (pixel 0xLLRRGGBB, LL = layer)
// Warp door: the remembered lights of the room left move with it (hd_fx.h
// HdFx_WarpShift)
void HdLight_ShiftKept(int dx, int dy);
void HdLight_Apply(uint8 *pixels, int pitch, int width, int height, int bias_x, int bias_y);
// Vista 3D: la luce dell'ultimo HdLight_Apply sui pixel che non l'hanno avuta
// (kind 2 = terreno oltre lo schermo, 3 = sprite), nel punto uv dello schermo 2D
void HdLight_Projected(uint8 *pixels, int pitch, int width, int height, const uint32 *uv, const uint8 *kind);
// Alone delle fate, dopo l'acqua HD
void HdLight_FairyGlow(uint8 *pixels, int pitch, int width, int height);
// Colour c (0xRRGGBB) of screen pixel (x, y) with this frame's light, as
// HdLight_Apply gave the background: for what is drawn after it over the
// scenery (the frozen water); c unchanged when no light was applied
uint32 HdLight_Relight(int x, int y, uint32 c);

// Fiamme del frame, in coordinate dello schermo (sorgenti delle braci)
enum { kHdMaxFire = 400 };
typedef struct HdFire {
  float x, y, strength;
  int8 dir;  // verso delle braci: 0 in alto, -1 a sinistra, 1 a destra (torce sulle pareti laterali), 2 in basso (parete sud)
} HdFire;
extern HdFire g_hd_fire[kHdMaxFire];
extern int g_hd_num_fire;
// Colore sottratto da HdLight_Apply nel frame (stanze buie con 1-2 torce),
// 0 se non c'e'. L'acqua HD lo usa per rifare la stessa luce sui suoi colori
extern int g_hd_light_sub;

// After loading a quick save (zelda_rtl.c LoadSnesState)
void HdLight_ResetAfterLoad(void);
// After the HD state of a quick save is loaded (zelda_rtl.c HdResetAfterLoad)
void HdLight_AfterStateLoad(void);
// Rewind and quick saves: what moves with time (zelda_rtl.c HdAnim_IO),
// saved and loaded with the game
#include "snes/saveload.h"
void HdLight_RewindIO(SaveLoadFunc *func, void *ctx);
// Dark room without the Lantern and with no torch lit: the game shows it all
// black, so the HD scenery effects (water, pits, ice, fog...) are not drawn
bool HdLight_PitchBlack(void);

#endif  // ZELDA3_HD_LIGHT_H_
