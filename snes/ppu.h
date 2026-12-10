
#ifndef ZELDA3_SNES_PPU_H_
#define ZELDA3_SNES_PPU_H_

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include "snes/saveload.h"
typedef struct Ppu Ppu;

#include "src/types.h"

typedef struct BgLayer {
  uint16_t hScroll;
  uint16_t vScroll;
  // -- snapshot starts here
  bool tilemapWider;
  bool tilemapHigher;
  uint16_t tilemapAdr;
  // -- snapshot ends here
  uint16_t tileAdr;
} BgLayer;

enum {
  kPpuXPixels = 256 + kPpuExtraLeftRight * 2,
};

// Output layer (bits 24-27 of a pixel of the buffer) of the sprites drawn as
// background (Ppu.objAsBg: blocks and gravestones while they move). The
// shader paints it like the background (above 7 it is not HUD, sprite or
// water), while the HD effects do not take it for the floor: the water of
// the cell under a sliding block covered it
enum { kPpuLayerObjAsBg = 9 };
// Layer of BG3, the HUD: the shaders leave it as it is (hd_triforce.c)
enum { kPpuLayerHud = 2 };

typedef uint16_t PpuZbufType;

typedef struct PpuPixelPrioBufs {
  // This holds the prio in the upper 8 bits and the color in the lower 8 bits.
  PpuZbufType data[kPpuXPixels];
} PpuPixelPrioBufs;

enum {
  kPpuRenderFlags_NewRenderer = 1,
  // Render mode7 upsampled by 4x4
  kPpuRenderFlags_4x4Mode7 = 2,
  // Use 240 height instead of 224
  kPpuRenderFlags_Height240 = 4,
  // Disable sprite render limits
  kPpuRenderFlags_NoSpriteLimits = 8,
};


struct Ppu {
  bool lineHasSprites;
  uint8_t lastBrightnessMult;
  uint8_t lastMosaicModulo;
  uint8_t renderFlags;
  uint32_t renderPitch;
  uint8_t *renderBuffer;
  uint8_t extraLeftCur, extraRightCur, extraLeftRight, extraBottomCur;
  // Cerchio di transizione disegnato a parte: la finestra 1 vale per tutta la
  // riga, fasce laterali del widescreen comprese
  bool windowFullSides;
  // Posizione verticale vera (con il segno) di ogni sprite, quando la vista
  // e' spostata rispetto alla telecamera del gioco (vedi zelda_rtl.c)
  bool objYValid, objXValid;
  // sprite con y = 0xF0 da disegnare comunque (pezzi di Link e sprite spostati
  // dalla telecamera, g_oam_real_f0; vedi zelda_rtl.c)
  uint8_t objShowF0[128];
  // Sprite sempre davanti agli strati (mentre il fondale arriva da altrove)
  bool objOnTop;
  // Color math on the sprites of every palette, not only 4-7 (the dark rooms
  // of the GBA palace cover all the sprites with their darkness)
  bool objMathAll;
  // Sprite-only copies (hd_world.c): each pixel also carries its priority
  // level in bits 28-31 (bits 12-15 of the z-buffer: 2, 6, 10 or 14), to put
  // it behind the high-priority tiles of the backgrounds drawn elsewhere
  bool objPrioOut;
  // Cifre al massimo dell'HUD (BG3, palette 5, caselle 0x90-0x99): il colore 2
  // diventa il colore cgram[0x10], che nessuno strato mostra (vedi zelda_rtl.c)
  bool bg3MaxDigits;
  // BG3 characters drawn with colours chosen one by one (hud.c: the swords of
  // the Palace of the Four Swords in the item menu): a character in
  // [bg3RemapFirst, bg3RemapFirst + bg3RemapCount) shows its colour v (1-3)
  // with the CGRAM entry bg3RemapIdx[palette of the tile][v]. 0 = off
  uint16_t bg3RemapFirst, bg3RemapCount;
  uint8_t bg3RemapIdx[8][4];
  // HUD classico diviso ai lati dello schermo largo (hd_hud.c): 0 = spento,
  // altrimenti la larghezza di ogni fascia laterale (vedi PpuHudSplitSrc)
  uint8_t hudSplitExt;
  // distanza dell'HUD diviso dai due bordi (quella dell'HUD moderno)
  // empty pixels left and right of the split HUD (those of the original HUD)
  uint8_t hudSplitMargin, hudSplitMarginR;
  // tasti con un riquadro per gli oggetti oltre a Y: 1 = X, 2 = L e R
  uint8_t hudSplitButtons;
  // senza HUD diviso (4:3): riquadri di X/L/R in fila sotto i contatori
  bool hudBoxRow;
  // classic HUD laid out as on GBA (PpuHudGbaSrc); hudSplitExt = side bands
  bool hudGba;
  // width of the counters in the map from x 64 (up to the last used tile)
  uint8_t hudGbaCountersW;
  // 4 rupee digits in the classic HUD (Carry more rupees): the counters row
  // is one tile wider; the rupee icon is drawn 4 px to the left, centred on
  // the digits, and the other counters closer together (PpuHudRupeeSrc)
  bool hudRupeesWide;
  // rows the GBA HUD pieces go down beyond the scroll of BG3 (START menu)
  uint8_t hudGbaDrop;
  // BG3 (the layer of the original HUD) shown on each line of the main
  // screen: bit x of the 256 central columns, 0 where the game's windows
  // (transition circle, spotlight...) or its colour window hide it, all 0
  // with the layer off. The modern HUD (hd_hud.c) hides itself there too
  uint32_t bg3Shown[240][8];
  int16_t objY[128], objX[128];
  // Ombre morbide (hd_fx.c): per ogni voce OAM se fa ombra e, per ogni pixel
  // del fotogramma (objShadowStride per riga), se lo sprite disegnato li'
  // viene da una di quelle voci. objShadowOut = NULL: non serve
  uint8_t objCastShadow[128];
  uint8_t *objShadowOut;
  int objShadowStride;
  uint8_t objShadowLine[kPpuXPixels];
  // Floor map (hd_fx.c): where a BG1/BG2 tile won the pixel, 1 with low
  // priority (the floor), 2 with high priority: both cover the sprites of
  // the lower floor (priority 0 and 1). Per pixel of the frame
  // (floorCoverStride a row); NULL: not needed. A sprite pixel covered by
  // the floor (1) casts no soft shadow either. Written only
  // by floorCoverOwner: the copies of the PPU (hd_world.c) keep the pointer
  uint8_t *floorCoverOut;
  int floorCoverStride;
  struct Ppu *floorCoverOwner;
  // Ghiaccio (hd_fx.c): le voci OAM con objIce si disegnano con i blu dei
  // nemici congelati (palette 2), ogni colore v sostituito da iceRemap[objIce - 1][v]
  // (objIce - 1: the sprite palette whose brightness picks the blue)
  uint8_t objIce[128];
  uint8_t iceRemap[8][16];
  // Recoloured OAM entries (hd_fx.c, the pieces of a Deadrock broken by the
  // hammer): drawn with sprite palette (objRecolor & 15) - 1, every colour v
  // replaced by recolorRemap[objRecolor >> 4][v]
  uint8_t objRecolor[128];
  uint8_t recolorRemap[2][16];
  // Fewer flashes (GBA, hd_fx.c): OAM entries drawn in the flat grey of the
  // GBA (1: palettes 0-3, 2: palettes 4-7, for the colour math). Their pixels
  // take colour 0 of sprite palette 0/1 (4/5 with 2), which no layer shows and
  // which holds the grey while the frame is drawn
  uint8_t objGrey[128];
  // Fewer flashes (GBA): pixels added to the x of each OAM entry (an enemy
  // that is hit shakes, hd_fx.c)
  uint8_t objShake[128];
  // Link sott'acqua al chiuso (hd_fx.c): le voci OAM con objUnderWater restano
  // sopra il fondale ma si mescolano a meta' con lo schermo secondario
  // (l'acqua), come su GBA; nel buffer i loro pixel hanno il bit 0x800
  uint8_t objUnderWater[128];
  // Oggetti spinti che da fermi sono caselle del fondale (blocchi, lapidi;
  // hd_fx.c): le voci OAM con objAsBg escono con il layer kPpuLayerObjAsBg,
  // cosi' lo shader le dipinge anche mentre si muovono. Nel buffer i pixel hanno 0x900
  uint8_t objAsBg[128];
  // Scala delle voci OAM in 1/256 (0 = normale): lo sprite si disegna
  // ingrandito o rimpicciolito attorno al suo centro (super bomba, hd_fx.c)
  uint16_t objScale[128];
  // Vista 3D (hd_3d.c): strati da non disegnare (bit = indice dello strato:
  // 1 BG1, 2 BG2, 4 BG3, 8 BG4, 16 OBJ) e, per ogni pixel della riga, la voce
  // OAM (0-127) dello sprite che ci e' finito sopra
  uint8_t skipLayers;
  uint8_t objOwnerLine[kPpuXPixels];
  // OAM entries with objClipOn show only their rows from objClipY down (in
  // the game camera's rows, as objY): Link walking into the arch of a spiral
  // staircase (zelda_rtl.c SpiralArchClip)
  uint8_t objClipOn[128];
  int objClipY;
  // Sharp Triforce (hd_triforce.c): the OAM entries with objHdMark are the
  // polyhedron the game draws. With hdMarkPass1 set each line is drawn twice:
  // with them into hdMarkPass1 (a frame with the same pitch) and without them
  // into the frame. hdMarkFlags (a byte per pixel, hdMarkStride per row) gets
  // 1 where they show and 2 where they have a pixel covered by something else.
  // With hdMarkSolid set too, the line is drawn a third time into it with the
  // marked sprites as full squares, and the flags get 4 wherever something is
  // in front of them, also where their picture has no pixel
  uint8_t objHdMark[128];
  uint8_t *hdMarkPass1, *hdMarkSolid, *hdMarkFlags;
  int hdMarkStride;
  bool hdMarkHide, hdMarkFill;
  // hdMarkKeep: the marked sprites stay in the frame and hdMarkPass1 is drawn
  // without them instead (the flags come the same)
  bool hdMarkKeep;
  uint8_t hdMarkFillIndex;  // colour of the full squares (a bright one)
  uint8_t hdMarkLine[kPpuXPixels], hdMarkFillLine[kPpuXPixels];
  // The same for a polyhedron shown with background tiles (the crystal of the
  // maidens): hdMarkBg is the layer + 1 (0 none), and its tiles
  // hdMarkBgTile..+63 are the marked ones. hdMarkBgX/Y get the frame pixel of
  // the top left of the picture (hdMarkBgFound), hdMarkBgPal its palette
  uint8_t hdMarkBg, hdMarkBgPal;
  uint16_t hdMarkBgTile;
  bool hdMarkBgFound;
  int hdMarkBgX, hdMarkBgY;
  // Sprite trasparenti (hd_water.c): per ogni pixel del fotogramma
  // (objMathOut, objMathStride per riga) in cui la PPU somma uno sprite allo
  // schermo secondario, il colore dello sprite da solo con il bit 31 (bit 30:
  // somma a meta'; bit 24-26: strato del pixel dello schermo secondario).
  // Chi chiama azzera il buffer; NULL = non serve
  uint32_t *objMathOut;
  int objMathStride;
  float mode7PerspectiveLow, mode7PerspectiveHigh;
  // Spostamento visivo della telecamera fluida (non tocca la logica di gioco)
  int16_t bgBiasX, bgBiasY, objBiasX, objBiasY;
  // Cono della Lanterna: quadrante (0-3) della mappa di BG1 da tenere sullo
  // schermo secondario, -1 = nessun cono (vedi PpuClipLampCone)
  int8_t bg1ConeQuadrant;
  // Lantern cone kept with torches lit (GBA minor fixes): the room is darkened
  // as on GBA, to 1 - fixed / 16 (50% with one torch, 75% with two) instead
  // of subtracting the fixed colour, and the cone (BG1 on the subscreen) keeps
  // its tones: each pixel loses min(colour, cone) * fixed / 16, which with the
  // room still dark (fixed >= 16) is exactly the game's cone
  bool coneClampFixed;
  // Mappa del mondo (Mode 7): fuori dalla mappa di 512x512 invece del nero si
  // ripete la fascia di nuvole in alto (righe di caselle 0-7), vedi ppu.c
  bool m7CloudFill;
  // Mappa progressiva: maschera 512x512, un byte per pixel della mappa: 0 =
  // visibile, 1 = nuvola, 2 = contorno della nuvola (piu' scuro). NULL = mappa
  // tutta visibile (messaging.c, MapFog_BuildMask)
  const uint8 *m7Fog;
  // Mappa progressiva: fascia di nuvole di 16x64 caselle che si ripete senza
  // cuciture, seguita dalla mappa tutta coperta di 64x64 (MapFog_CloudTiles);
  // NULL = le prime 8 righe della mappa
  const uint8 *m7FogClouds;

  // TMW / TSW etc
  uint8 screenEnabled[2];
  uint8 screenWindowed[2];
  uint8 mosaicEnabled;
  uint8 mosaicSize;
  // object/sprites
  uint16_t objTileAdr1;
  uint16_t objTileAdr2;
  uint8_t objSize;
  // Window
  uint8_t window1left;
  uint8_t window1right;
  uint8_t window2left;
  uint8_t window2right;
  uint32_t windowsel;

  // color math
  uint8_t clipMode;
  uint8_t preventMathMode;
  bool addSubscreen;
  bool subtractColor;
  bool halfColor;
  uint8 mathEnabled;
  uint8_t fixedColorR, fixedColorG, fixedColorB;
  // settings
  bool forcedBlank;
  uint8_t brightness;
  uint8_t mode;

  // vram access
  uint16_t vramPointer;
  uint16_t vramIncrement;
  bool vramIncrementOnHigh;
  // cgram access
  uint8_t cgramPointer;
  bool cgramSecondWrite;
  uint8_t cgramBuffer;
  // oam access
  uint16_t oamAdr;
  bool oamSecondWrite;
  uint8_t oamBuffer;

  // background layers
  BgLayer bgLayer[4];
  uint8_t scrollPrev;
  uint8_t scrollPrev2;
  
  // mode 7
  int16_t m7matrix[8]; // a, b, c, d, x, y, h, v
  uint8_t m7prev;
  bool m7largeField;
  bool m7charFill;
  bool m7xFlip;
  bool m7yFlip;
  bool m7extBg_always_zero;
  // mode 7 internal
  int32_t m7startX;
  int32_t m7startY;

  uint16_t oam[0x110];
  
  // store 31 extra entries to remove the need for clamp
  uint8_t brightnessMult[32 + 31];
  uint8_t brightnessMultHalf[32 * 2];
  // Fusione come il GBA (BLDALPHA con EVA = EVB = gbaBlend/16, al massimo 16):
  // se non e' 0 prende il posto della somma a meta' (halfColor) fra schermo
  // principale e secondario. Lampi della pioggia con Meno flash GBA
  uint8_t gbaBlend, lastGbaBlend, lastGbaBlendBrightness;
  // Notte dell'inizio come il GBA (0x8070f6c): al posto della sottrazione del
  // colore fisso, il colore gbaTint (BGR555, 0 = spento) a 11/16 piu' la
  // scena a 10/16 (BLDALPHA 0x0a0b)
  uint16_t gbaTint;
  uint8_t brightnessMultBlend[32 * 2];
  uint16_t cgram[0x100];
  uint8_t mosaicModulo[kPpuXPixels];
  uint32_t colorMapRgb[256];
  PpuPixelPrioBufs bgBuffers[2];
  PpuPixelPrioBufs objBuffer;
  uint16_t vram[0x8000];
};

Ppu* ppu_init();
void ppu_free(Ppu* ppu);
void ppu_reset(Ppu* ppu);
void ppu_handleVblank(Ppu* ppu);
void ppu_runLine(Ppu* ppu, int line);
// Ridisegna la riga gia' valutata da ppu_runLine in un altro buffer, con altri
// strati nascosti (vista 3D). Solo con il NewRenderer e fuori dal Mode 7.
void ppu_redrawLine(Ppu *ppu, int line, uint8_t *buffer, size_t pitch, uint8_t skip_layers);
// Output rows [*y0, *y1) that the visible sprites can touch (same tests as
// ppu_evaluateSprites); *y0 >= *y1 when there are none
void PpuObjRows(Ppu *ppu, int height, int *y0, int *y1);
uint8_t ppu_read(Ppu* ppu, uint8_t adr);
void ppu_write(Ppu* ppu, uint8_t adr, uint8_t val);
void ppu_saveload(Ppu *ppu, SaveLoadFunc *func, void *ctx);
// BG3 shown at column x (screen picture, 0 = left edge of the 256 central
// columns; the bands take the nearest column) of picture row y (the rows
// below the original 224, extend_y, take row 223)
static inline bool PpuBg3Shown(const Ppu *ppu, int x, int y) {
  if (y < 0)
    return true;
  if (y > 223)
    y = 223;
  x = x < 0 ? 0 : x > 255 ? 255 : x;
  return ppu->bg3Shown[y][x >> 5] >> (x & 31) & 1;
}

void PpuBeginDrawing(Ppu *ppu, uint8_t *buffer, size_t pitch, uint32_t render_flags);

// Returns the current render scale, 1x = 256px, 2x=512px, 4x=1024px
int PpuGetCurrentRenderScale(Ppu *ppu, uint32_t render_flags);

void PpuSetMode7PerspectiveCorrection(Ppu *ppu, int low, int high);
void PpuSetExtraSideSpace(Ppu *ppu, int left, int right, int bottom);

#endif  // ZELDA3_SNES_PPU_H_
