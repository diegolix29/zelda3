// Transizioni veloci: passaggio fra aree esterne e fra stanze che sembra
// continuo (vedi hd_trans.h). Si tocca solo il disegno.
//
// Link: nell'originale resta fermo mentre il gioco carica e mentre la
// telecamera scorre, poi scatta di 4-8 pixel per frame, salta sulla soglia
// della porta e finisce a 2 pixel per frame. Qui si disegna in un punto che
// avanza a velocita' costante verso la posizione in cui il giocatore
// riprende il controllo, calcolata dalle tabelle del gioco (Dungeon_ /
// Overworld_TransitionPlan): a fine transizione coincide con quella vera.
//
// Camera: the view moves at a constant speed, as on the SNES (it used to
// start slowly, speed up and slow down), and gets exactly where and when the
// game's does. Non puo' arrivare dopo: finito lo
// scorrimento il gioco riusa subito la VRAM rimasta indietro.
//
// Durata: ogni transizione dura kHdTransFrames frame. Lo scorrimento del
// gioco fa 1 o 2 passi per frame (HdTrans_ScrollSteps) in base ai frame che
// restano; la vista segue il tempo e non i passi, cosi' non si vede
// l'alternanza.
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "hd_trans.h"
#include "zelda_rtl.h"
#include "variables.h"
#include "features.h"
#include "hd_fx.h"
#include "hd_world.h"
#include "hd_light.h"
#include "assets.h"
#include "snes/ppu.h"

int g_trans_link_dx, g_trans_link_dy;

enum {
  kKind_None,
  kKind_Dungeon,
  kKind_Outdoors,
};

static struct {
  int kind, axis, dir;
  float link;         // coordinata di Link disegnato lungo l'asse
  float link_off;     // dopo la transizione: distanza che resta da recuperare
  int last_cam;       // telecamera del gioco nel frame precedente
  int elapsed;        // frame della transizione gia' fatti
  bool scrolling;     // lo scorrimento e' cominciato
  int scroll_t;       // frame di scorrimento gia' fatti
  int steps_total;    // passi di scorrimento di tutta la transizione
  int cam_start, cam_end;
  float b0x, b0y;     // spostamento della vista a inizio transizione
  int bt;
  float prog;         // view progress 0..1 (HdTrans_ViewProgress)
} s;

static int Round(float v) {
  return (int)floorf(v + 0.5f);
}

// Frame di scorrimento che restano (compreso il prossimo) dopo "done" frame
// della transizione: quanti ne servono per arrivare a kHdTransFrames, ma
// almeno uno ogni max_steps passi e al massimo uno per passo
static int ScrollFramesLeft(const HdTransPlan *p, int done) {
  if (p->steps_left <= 0)
    return 0;
  int f = kHdTransFrames - done - p->frames_before - p->frames_after;
  int lo = (p->steps_left + p->max_steps - 1) / p->max_steps;
  return f < lo ? lo : f > p->steps_left ? p->steps_left : f;
}

// I passi doppi si spargono in modo uniforme lungo lo scorrimento
int HdTrans_ScrollSteps(const HdTransPlan *p) {
  if (s.kind == kKind_None)
    return 2;
  int f = ScrollFramesLeft(p, s.elapsed);
  if (f <= 0)
    return 1;
  if (!s.scrolling)
    s.steps_total = p->steps_left;
  int done = s.steps_total - p->steps_left, t = s.scrolling ? s.scroll_t : 0;
  int total = done + p->steps_left;
  int want = (2 * total * (t + 1) + (t + f)) / (2 * (t + f)) - done;  // arrotondato
  int lo = p->steps_left - p->max_steps * (f - 1);  // altrimenti non si arriva in tempo
  if (want < lo) want = lo;
  if (want < 1) want = 1;
  return want > p->max_steps ? p->max_steps : want;
}

static int CurrentKind(HdTransPlan *plan) {
  if (!(enhanced_features0 & kFeatures0_FastTransitions))
    return kKind_None;
  if (HdFx_RoomScroll())
    return Dungeon_TransitionPlan(plan) ? kKind_Dungeon : kKind_None;
  if (main_module_index == 9)
    return Overworld_TransitionPlan(plan) ? kKind_Outdoors : kKind_None;
  return kKind_None;
}

bool HdTrans_Update(int prev_dx, int prev_dy, int *bias_x, int *bias_y) {
  HdTransPlan plan;
  int kind = CurrentKind(&plan);
  *bias_x = *bias_y = 0;
  g_trans_link_dx = g_trans_link_dy = 0;

  if (kind == kKind_None) {
    if (s.kind != kKind_None) {
      // transizione finita: Link disegnato raggiunge quello vero
      int link = s.axis ? link_y_coord : link_x_coord;
      s.link_off = s.link - link;
      s.kind = kKind_None;
    }
    if (s.link_off != 0) {
      if (main_module_index != 7 && main_module_index != 9) {
        s.link_off = 0;  // altro modulo (menu, mappa, caricamento): niente scie
      } else {
        s.link_off *= 0.7f;
        if (fabsf(s.link_off) < 0.5f)
          s.link_off = 0;
      }
      int o = Round(s.link_off);
      *(s.axis ? &g_trans_link_dy : &g_trans_link_dx) = o;
    }
    return false;
  }

  int link = plan.axis ? link_y_coord : link_x_coord;
  int cam = plan.axis ? BG2VOFS_copy2 : BG2HOFS_copy2;
  if (s.kind != kind || s.axis != plan.axis || s.dir != plan.dir) {
    // comincia una transizione (se la precedente si stava ancora ricucendo,
    // si parte da dove Link e' disegnato)
    float off = s.axis == plan.axis ? s.link_off : 0;
    s.kind = kind, s.axis = plan.axis, s.dir = plan.dir;
    s.link = link + off;
    s.link_off = 0;
    s.last_cam = cam;
    s.elapsed = 0;
    s.scrolling = false;
    s.b0x = (float)prev_dx, s.b0y = (float)prev_dy;
    s.bt = 0;
  }

  s.elapsed++;
  int scroll_left = ScrollFramesLeft(&plan, s.elapsed);
  int frames = plan.frames_before + scroll_left + plan.frames_after;

  // Link: velocita' costante fino alla posizione finale
  float rem = (plan.link_final - s.link) * s.dir;
  if (rem > 0) {
    float v = frames > 0 ? rem / (frames + 1) : rem;
    if (v > 3.0f) v = 3.0f;
    if (v < 0.5f) v = 0.5f;
    if (v > rem) v = rem;
    s.link += v * s.dir;
  } else if (frames == 0) {
    s.link = (float)link;
  }
  *(s.axis ? &g_trans_link_dy : &g_trans_link_dx) = Round(s.link) - link;

  // Telecamera
  int bias = 0;
  if (!s.scrolling && cam != s.last_cam && abs(cam - s.last_cam) <= 32) {
    s.scrolling = true;
    s.cam_start = s.last_cam;
    s.cam_end = plan.cam_end;
    s.scroll_t = 0;
  }
  // la vista segue la curva nel tempo dello scorrimento e arriva insieme
  // alla telecamera del gioco
  int d = s.cam_end - s.cam_start;
  s.prog = s.scrolling ? 1.0f : 0.0f;
  if (s.scrolling && d != 0 && (s.cam_end - cam) * d > 0) {
    s.scroll_t++;
    float u = (float)s.scroll_t / (s.scroll_t + scroll_left);
    bias = Round(s.cam_start + d * u) - cam;
    s.prog = u;
  }
  s.last_cam = cam;
  *(s.axis ? bias_y : bias_x) = bias;

  // lo spostamento della vista di prima torna a zero in 10 frame invece che di colpo
  float k = s.bt < 10 ? 1.0f - (s.bt + 1) / 10.0f : 0;
  s.bt++;
  *bias_x += Round(s.b0x * k);
  *bias_y += Round(s.b0y * k);
  return true;
}

// Transition in progress: its axis, where the game camera stops on it and
// how far the view is (0 before the scroll, 1 after, smooth in between)
bool HdTrans_ViewProgress(int *axis, int *cam_end, float *prog) {
  if (s.kind == kKind_None)
    return false;
  HdTransPlan plan;
  if (CurrentKind(&plan) == kKind_None)
    return false;
  *axis = plan.axis, *cam_end = plan.cam_end, *prog = s.prog;
  return true;
}

// ---------------------------------------------------------------------------
// Old area of an outdoor scroll passage (without the continuous world)
//
// The game loads the new area's tile graphics and colours as the passage
// starts (Overworld_LoadPalettes, Module09_LoadAuxGFX), while the old area
// stays on the screen until the scroll is over: its part was drawn with the
// new area's tiles and colours (the castle with the sanctuary's roofs, the
// green soldiers of the area left recoloured), more of it on the wide screen
// and with the fast transitions' view ahead of the game camera. The VRAM and
// the colours of before the change are kept, and during the passage the frame
// is drawn a second time with them (a copy of the PPU): the pixels of the old
// area come from that drawing. Only the graphics the area change loads are
// taken back (background sheets, the area's sprite sheets, the colours past
// the HUD's): Link's own pieces and the animated tiles stay the game's
//
// The same in a scroll from room to room: the new room's sprite sheets are
// sent to VRAM during the scroll, while the sprites of the room left are
// still drawn there (the game keeps them, ExecuteCachedSprites): they were
// drawn with the new room's sheets (the Chomps of the Palace of the Four
// Swords as pieces of Stalfos)

enum { kOldBgLo = 0x2000, kOldBgHi = 0x4000, kOldObjLo = 0x5000, kOldObjHi = 0x6000 };

static struct {
  bool kept;            // a passage in progress, its old state kept
  int area;             // the area being left
  int room;             // the room being left, -1 outdoors
  uint16 vram[0x8000];  // VRAM before the change
  uint16 cgram[0x100];  // colours shown before the change
  uint16 pal[0x100];    // main_palette_buffer before the change
  uint16 aux[0x100];    // aux_palette_buffer (the true colours) before it
  // A room's layers and colour math before the change (OldLayers): the new
  // room's took their place at once, and the water of a room with it on a
  // layer of its own vanished from the room left while it scrolled away
  struct {
    uint8 screenEnabled[2], screenWindowed[2];
    uint8 window1left, window1right, window2left, window2right;
    uint32 windowsel;
    uint8 clipMode, preventMathMode, mathEnabled;
    bool addSubscreen, subtractColor, halfColor;
    uint8 fixedColorR, fixedColorG, fixedColorB, gbaBlend;
    BgLayer bg[4];
  } layers;
} s_old;
static uint16 s_old_words[(kOldBgHi - kOldBgLo) + (kOldObjHi - kOldObjLo)];
static int s_old_n;
static bool s_old_colour[0x100];
static bool s_old_ready, s_old_drawn;
static Ppu *s_old_ppu;
static uint32 *s_old_pix;
static void OldLayersApply(Ppu *p);
static int s_old_w, s_old_h;

void HdTrans_OwAreaLeaving(void) {
  Ppu *ppu = g_zenv.ppu;
  s_old.area = BYTE(overworld_screen_index);
  s_old.room = -1;
  memcpy(s_old.vram, ppu->vram, sizeof(s_old.vram));
  memcpy(s_old.cgram, ppu->cgram, sizeof(s_old.cgram));
  memcpy(s_old.pal, main_palette_buffer, sizeof(s_old.pal));
  memcpy(s_old.aux, aux_palette_buffer, sizeof(s_old.aux));
  s_old.kept = true;
}

// Rectangle of the old area on the frame (columns x0..x1, rows y0..y1, the
// wide bands included); false if it is out of sight
static bool OldAreaOnFrame(int width, int height, int *x0, int *y0, int *x1, int *y1) {
  Ppu *ppu = g_zenv.ppu;
  int i = s_old.area & 0x3f;
  int ax = kOverworld_OffsetBaseX[i], ay = kOverworld_OffsetBaseY[i];
  int as = kOverworldMapIsSmall[i] ? 512 : 1024;
  if (s_old.room >= 0)  // a room: its 512 px square in the dungeon's grid
    ax = (s_old.room & 15) * 512, ay = (s_old.room >> 4 & 15) * 512, as = 512;
  // the world position of the PPU's scroll (10 bits) near the game camera
  int gx = BG2HOFS_copy2 + (((ppu->bgLayer[1].hScroll - BG2HOFS_copy2 + 512) & 0x3ff) - 512);
  int gy = BG2VOFS_copy2 + (((ppu->bgLayer[1].vScroll - BG2VOFS_copy2 + 512) & 0x3ff) - 512);
  int vx = gx + ppu->bgBiasX - ppu->extraLeftRight, vy = gy + ppu->bgBiasY + 1;
  *x0 = IntMax(ax - vx, 0), *x1 = IntMin(ax + as - vx, width);
  *y0 = IntMax(ay - vy, 0), *y1 = IntMin(ay + as - vy, height);
  return *x0 < *x1 && *y0 < *y1;
}

void HdTrans_OldAreaPrepare(void) {
  s_old_ready = s_old_drawn = false;
  if (!s_old.kept)
    return;
  // the scroll passage, phases 1-8 (the mosaic ones and the end of the
  // passage drop the old state)
  bool room = s_old.room >= 0;
  if (room ? main_module_index != 7 || submodule_index != 2 || !player_is_indoors :
      main_module_index != 9 || submodule_index < 1 || submodule_index > 8 || player_is_indoors ||
      BYTE(overworld_screen_index) >= 0x80 || HdWorld_Active()) {
    s_old.kept = false;
    return;
  }
  Ppu *ppu = g_zenv.ppu;
  int anim = animated_tile_vram_addr;
  s_old_n = 0;
  for (int pass = 0; pass < 2; pass++) {
    int lo = pass ? kOldObjLo : kOldBgLo, hi = pass ? kOldObjHi : kOldBgHi;
    for (int w = lo; w < hi; w++)
      if (ppu->vram[w] != s_old.vram[w] && !(w >= anim && w < anim + 0x200))
        s_old_words[s_old_n++] = (uint16)w;
  }
  bool colours = false;
  // A colour only darkened by the game (the fade into or out of a dark
  // room, ApplyPaletteFilter_bounce: the true colour is the same) is the
  // same in both rooms: the room left kept the bright one, and its sprites
  // stayed lit while everything else went dark
  for (int i = 0; i < 0x100; i++) {
    bool filtered = aux_palette_buffer[i] == s_old.aux[i] && main_palette_buffer[i] != aux_palette_buffer[i];
    colours |= s_old_colour[i] = i >= 0x20 && main_palette_buffer[i] != s_old.pal[i] && !filtered;
  }
  s_old_ready = s_old_n || colours || room;
}

void HdTrans_OldAreaRender(int width, int height) {
  int x0, y0, x1, y1;
  if (!s_old_ready || !OldAreaOnFrame(width, height, &x0, &y0, &x1, &y1))
    return;
  if (!s_old_ppu && !(s_old_ppu = malloc(sizeof(Ppu))))
    return;
  if (!s_old_pix || s_old_w != width || s_old_h != height) {
    free(s_old_pix);
    s_old_pix = malloc((size_t)width * height * 4);
    s_old_w = width, s_old_h = height;
    if (!s_old_pix)
      return;
  }
  Ppu *mp = g_zenv.ppu, *p = s_old_ppu;
  memcpy(p, mp, sizeof(Ppu));
  for (int i = 0; i < s_old_n; i++)
    p->vram[s_old_words[i]] = s_old.vram[s_old_words[i]];
  for (int i = 0; i < 0x100; i++)
    if (s_old_colour[i])
      p->cgram[i] = s_old.cgram[i];
  if (s_old.room >= 0)
    OldLayersApply(p);
  // nothing written outside of its own frame
  p->objShadowOut = NULL;
  p->hdMarkPass1 = p->hdMarkSolid = p->hdMarkFlags = NULL;
  PpuBeginDrawing(p, (uint8 *)s_old_pix, width * 4, mp->renderFlags);
  for (int i = 0; i <= y1; i++)
    ppu_runLine(p, i);
  s_old_drawn = true;
}

void HdTrans_OldAreaComposite(uint8 *pixels, int pitch, int width, int height) {
  int x0, y0, x1, y1;
  if (!s_old_drawn || width != s_old_w || height != s_old_h ||
      !OldAreaOnFrame(width, height, &x0, &y0, &x1, &y1))
    return;
  for (int y = y0; y < y1; y++)
    memcpy(pixels + y * pitch + x0 * 4, s_old_pix + y * width + x0, (size_t)(x1 - x0) * 4);
}

// Copies the layer settings of the PPU a into b (s_old.layers)
#define OLD_LAYERS_COPY(a, b) do { \
    memcpy((b)->screenEnabled, (a)->screenEnabled, 2); \
    memcpy((b)->screenWindowed, (a)->screenWindowed, 2); \
    (b)->window1left = (a)->window1left, (b)->window1right = (a)->window1right; \
    (b)->window2left = (a)->window2left, (b)->window2right = (a)->window2right; \
    (b)->windowsel = (a)->windowsel; \
    (b)->clipMode = (a)->clipMode, (b)->preventMathMode = (a)->preventMathMode; \
    (b)->mathEnabled = (a)->mathEnabled; \
    (b)->addSubscreen = (a)->addSubscreen, (b)->subtractColor = (a)->subtractColor; \
    (b)->halfColor = (a)->halfColor; \
    (b)->fixedColorR = (a)->fixedColorR, (b)->fixedColorG = (a)->fixedColorG; \
    (b)->fixedColorB = (a)->fixedColorB, (b)->gbaBlend = (a)->gbaBlend; \
  } while (0)

// The old room's layers on the copy of the PPU: each layer keeps the offset
// it had from BG2 (the camera's), the scroll is today's
static void OldLayersApply(Ppu *p) {
  OLD_LAYERS_COPY(&s_old.layers, p);
  HdLight_SuspendDark(p);
  for (int i = 0; i < 4; i++) {
    if (i == 1)
      continue;
    BgLayer *o = &s_old.layers.bg[i], *o2 = &s_old.layers.bg[1];
    uint16 h = p->bgLayer[1].hScroll + (o->hScroll - o2->hScroll);
    uint16 v = p->bgLayer[1].vScroll + (o->vScroll - o2->vScroll);
    if (i == 2)  // the HUD's layer stays as it is
      continue;
    p->bgLayer[i] = *o;
    p->bgLayer[i].hScroll = h, p->bgLayer[i].vScroll = v;
  }
}

void HdTrans_RoomLeaving(int room) {
  Ppu *ppu = g_zenv.ppu;
  s_old.room = room & 0xff;
  OLD_LAYERS_COPY(ppu, &s_old.layers);
  memcpy(s_old.layers.bg, ppu->bgLayer, sizeof(s_old.layers.bg));
  memcpy(s_old.vram, ppu->vram, sizeof(s_old.vram));
  memcpy(s_old.cgram, ppu->cgram, sizeof(s_old.cgram));
  memcpy(s_old.pal, main_palette_buffer, sizeof(s_old.pal));
  memcpy(s_old.aux, aux_palette_buffer, sizeof(s_old.aux));
  s_old.kept = true;
}

int HdTrans_OldRoomSquare(void) {
  return s_old.kept && s_old.room >= 0 ? s_old.room : -1;
}

// After loading a quick save: no transition in progress
void HdTrans_ResetAfterLoad(void) {
  s.kind = kKind_None;
  s.link_off = 0;
  s.elapsed = 0, s.scrolling = false;
  s_old.kept = false;
}
