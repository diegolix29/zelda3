// Menu Start in italiano. I nomi italiani sono piu' lunghi di quelli inglesi
// e con le lettere del gioco (8 pixel l'una, 8 per riga) non ci stanno: si
// scrivono con un carattere stretto, alto come quello del gioco, e le
// intestazioni dei riquadri con un carattere piccolo come "ITEM". Le parole si
// disegnano in caselle del BG3 che il gioco usa solo per il testo dei dialoghi
// (0x180 in poi): mentre il menu e' aperto non serve, e il prossimo dialogo
// lo riscrive.
#include <string.h>
#include "hud_it.h"
#include "hud.h"
#include "zelda_rtl.h"
#include "variables.h"
#include "config.h"
#include "util.h"
#include "snes/ppu.h"
#include "screens_it.h"

enum {
  kTileBase = 0x180,       // prima casella usata (testo dei dialoghi)
  kTileItemName = kTileBase,         // 16 caselle: nome dell'oggetto
  kTileLabels = kTileBase + 16,      // intestazioni, una dopo l'altra (34 caselle)
  kTileAbilities = kTileBase + 50,   // 6 abilita' da 5 caselle
  kTileLevantar = kTileBase + 80,    // Spanish LEVANTAR with the level: 6 tiles
  kColorFg = 2, kColorBg = 3,        // come le lettere del gioco
  kTileAttr = 0x2400,                // palette 1 e priorita', come le scritte del menu
};

bool HudIt_Active(void) {
  return g_config.language && StringEqualsNoCase(g_config.language, "it");
}

bool HudEs_Active(void) {
  return g_config.language && StringEqualsNoCase(g_config.language, "es");
}

bool HudFr_Active(void) {
  return g_config.language && (StringEqualsNoCase(g_config.language, "fr") ||
                               StringEqualsNoCase(g_config.language, "fr-c"));
}

bool HudDe_Active(void) {
  return g_config.language && StringEqualsNoCase(g_config.language, "de");
}

bool HudIt_MenuActive(void) {
  return HudIt_Active() || HudEs_Active();
}

// Caratteri: ogni lettera e' una riga di testo per riga di pixel, '#' acceso.
// Stretto (nomi): alto 6, largo 4 (I e T 3, M, V, W e Y 5). Piccolo
// (intestazioni): alto 5, largo 3 (I 1, N 4, M e W 5), come "ITEM" del gioco.
typedef struct Glyph {
  char c;
  const char *rows[7];
} Glyph;

// Spanish accented capitals (Latin-1, as on the GBA: ACCION, MAGICO with
// their accents): the letter one row shorter under its accent, which takes
// the row above the others (glyphs one row taller, drawn one row higher)
static bool Accented(char c) {
  return (uint8)c == 0xc1 || (uint8)c == 0xc9 || (uint8)c == 0xcd || (uint8)c == 0xd3 || (uint8)c == 0xda;
}

static const Glyph kNarrow[] = {
  { 'A', { ".##.", "#..#", "#..#", "####", "#..#", "#..#" } },
  { 'B', { "###.", "#..#", "###.", "#..#", "#..#", "###." } },
  { 'C', { ".##.", "#..#", "#...", "#...", "#..#", ".##." } },
  { 'D', { "###.", "#..#", "#..#", "#..#", "#..#", "###." } },
  { 'E', { "####", "#...", "###.", "#...", "#...", "####" } },
  { 'F', { "####", "#...", "###.", "#...", "#...", "#..." } },
  { 'G', { ".##.", "#...", "#.##", "#..#", "#..#", ".###" } },
  { 'H', { "#..#", "#..#", "####", "#..#", "#..#", "#..#" } },
  { 'I', { "###", ".#.", ".#.", ".#.", ".#.", "###" } },
  { 'J', { "...#", "...#", "...#", "...#", "#..#", ".##." } },
  { 'K', { "#..#", "#.#.", "##..", "#.#.", "#..#", "#..#" } },
  { 'L', { "#...", "#...", "#...", "#...", "#...", "####" } },
  { 'M', { "#...#", "##.##", "#.#.#", "#...#", "#...#", "#...#" } },
  { 'N', { "#..#", "##.#", "#.##", "#..#", "#..#", "#..#" } },
  { 'O', { ".##.", "#..#", "#..#", "#..#", "#..#", ".##." } },
  { 'P', { "###.", "#..#", "#..#", "###.", "#...", "#..." } },
  { 'Q', { ".##.", "#..#", "#..#", "#..#", "#.#.", ".#.#" } },
  { 'R', { "###.", "#..#", "#..#", "###.", "#.#.", "#..#" } },
  { 'S', { ".###", "#...", ".##.", "...#", "...#", "###." } },
  { 'T', { "###", ".#.", ".#.", ".#.", ".#.", ".#." } },
  { 'U', { "#..#", "#..#", "#..#", "#..#", "#..#", ".##." } },
  { 'V', { "#...#", "#...#", "#...#", ".#.#.", ".#.#.", "..#.." } },
  { 'W', { "#...#", "#...#", "#...#", "#.#.#", "##.##", "#...#" } },
  { 'X', { "#..#", "#..#", ".##.", ".##.", "#..#", "#..#" } },
  { 'Y', { "#...#", "#...#", ".#.#.", "..#..", "..#..", "..#.." } },
  { 'Z', { "####", "...#", "..#.", ".#..", "#...", "####" } },
  { '\'', { "#", "#", ".", ".", ".", "." } },
  { '.', { ".", ".", ".", ".", ".", "#" } },
  { '1', { ".#.", "##.", ".#.", ".#.", ".#.", "###" } },
  { '2', { ".##.", "#..#", "..#.", ".#..", "#...", "####" } },
  { '3', { "###.", "...#", ".##.", "...#", "...#", "###." } },
  { ' ', { "..", "..", "..", "..", "..", ".." } },
  // '_': a space of one pixel (ARCO Y FLECHAS, 64 pixels as the line)
  { '_', { ".", ".", ".", ".", ".", "." } },
  { '!', { "#", "#", "#", "#", ".", "#" } },
  { '\xc1', { "..##", "....", ".##.", "#..#", "####", "#..#", "#..#" } },
  { '\xc9', { "..##", "....", "####", "#...", "###.", "#...", "####" } },
  { '\xcd', { ".##", "...", "###", ".#.", ".#.", ".#.", "###" } },
  { '\xd3', { "..##", "....", ".##.", "#..#", "#..#", "#..#", ".##." } },
  { '\xda', { "..##", "....", "#..#", "#..#", "#..#", "#..#", ".##." } },
};

static const Glyph kSmall[] = {
  { 'A', { ".#.", "#.#", "###", "#.#", "#.#" } },
  { 'B', { "##.", "#.#", "##.", "#.#", "##." } },
  { 'C', { ".##", "#..", "#..", "#..", ".##" } },
  { 'D', { "##.", "#.#", "#.#", "#.#", "##." } },
  { 'E', { "###", "#..", "##.", "#..", "###" } },
  { 'F', { "###", "#..", "##.", "#..", "#.." } },
  { 'G', { ".##", "#..", "#.#", "#.#", ".##" } },
  { 'H', { "#.#", "#.#", "###", "#.#", "#.#" } },
  { 'I', { "#", "#", "#", "#", "#" } },
  { 'J', { "..#", "..#", "..#", "#.#", ".#." } },
  { 'K', { "#.#", "#.#", "##.", "#.#", "#.#" } },
  { 'L', { "#..", "#..", "#..", "#..", "###" } },
  { 'M', { "#...#", "##.##", "#.#.#", "#...#", "#...#" } },
  { 'N', { "#..#", "##.#", "#.##", "#..#", "#..#" } },
  { 'O', { ".#.", "#.#", "#.#", "#.#", ".#." } },
  { 'P', { "##.", "#.#", "##.", "#..", "#.." } },
  { 'Q', { ".#.", "#.#", "#.#", "##.", ".##" } },
  { 'R', { "##.", "#.#", "##.", "#.#", "#.#" } },
  { 'S', { ".##", "#..", ".#.", "..#", "##." } },
  { 'T', { "###", ".#.", ".#.", ".#.", ".#." } },
  { 'U', { "#.#", "#.#", "#.#", "#.#", "###" } },
  { 'V', { "#.#", "#.#", "#.#", "#.#", ".#." } },
  { 'W', { "#...#", "#...#", "#.#.#", "##.##", "#...#" } },
  { 'X', { "#.#", "#.#", ".#.", "#.#", "#.#" } },
  { 'Y', { "#.#", "#.#", ".#.", ".#.", ".#." } },
  { 'Z', { "###", "..#", ".#.", "#..", "###" } },
  { '.', { ".", ".", ".", ".", "#" } },
  { '-', { "..", "..", "##", "..", ".." } },
  { '4', { "#.#", "#.#", "###", "..#", "..#" } },
  { '\'', { "#", "#", ".", ".", "." } },
  { ' ', { "..", "..", "..", "..", ".." } },
  { '!', { "#", "#", "#", ".", "#" } },
  { '\xd3', { "..#", "...", ".#.", "#.#", "#.#", ".#." } },
  { '\xc1', { "..#", "...", ".#.", "#.#", "###", "#.#" } },
};

static const Glyph *FindGlyph(const Glyph *font, int n, char c) {
  for (int i = 0; i < n; i++)
    if (font[i].c == c)
      return &font[i];
  return NULL;
}

const char *const *HudIt_SmallGlyph(char c) {
  const Glyph *g = FindGlyph(kSmall, (int)countof(kSmall), c);
  return g ? g->rows : NULL;
}

const char *const *HudIt_NarrowGlyph(char c) {
  const Glyph *g = FindGlyph(kNarrow, (int)countof(kNarrow), c);
  return g ? g->rows : NULL;
}

// Larghezza in pixel del testo (1 pixel fra una lettera e l'altra)
static int TextWidth(const Glyph *font, int n, const char *s) {
  int w = 0;
  for (; *s; s++) {
    const Glyph *g = FindGlyph(font, n, *s);
    if (g)
      w += (int)strlen(g->rows[0]) + (s[1] ? 1 : 0);
  }
  return w;
}

// Disegna il testo nelle caselle a partire da tile (larghe ntiles, una riga di
// caselle), x pixel dal bordo sinistro e y dall'alto; le caselle vanno
// cancellate prima con ClearTiles
static void DrawText(int tile, int ntiles, const Glyph *font, int n, int height,
                     const char *s, int x, int y) {
  uint16 *vram = g_zenv.vram;
  for (; *s; s++) {
    const Glyph *g = FindGlyph(font, n, *s);
    if (!g)
      continue;
    int w = (int)strlen(g->rows[0]), acc = Accented(*s);
    for (int r = 0; r < height + acc; r++) {
      for (int c = 0; c < w; c++) {
        int px = x + c, py = y - acc + r;
        if (g->rows[r][c] != '#' || px < 0 || px >= ntiles * 8 || py < 0 || py >= 8)
          continue;
        uint16 *word = &vram[(0x7000 + (tile + px / 8) * 8 + py) & 0x7fff];
        int bit = 7 - (px & 7);
        *word = (*word & ~(0x101 << bit)) | (kColorFg & 1) << bit | (kColorFg >> 1 & 1) << (bit + 8);
      }
    }
    x += w + 1;
  }
}

// Apostrofo largo: il gioco non ce l'ha, si disegna nella prima casella del
// nome (libera quando il nome usa le lettere larghe), tratto da 1 pixel
// come le lettere del gioco
static const Glyph kWideApostrophe = { '\'', { "...##", "....#" } };

// Vero se s sta in n lettere larghe e ha solo lettere che ci sono
static bool WideFits(const char *s, int len, int n) {
  if (len > n)
    return false;
  for (int i = 0; i < len; i++)
    if (s[i] != ' ' && s[i] != '\'' && !Accented(s[i]) && (s[i] < 'A' || s[i] > 'Z'))
      return false;
  return true;
}

static char Unaccented(char c) {
  switch ((uint8)c) {
  case 0xc1: return 'A';
  case 0xc9: return 'E';
  case 0xcd: return 'I';
  case 0xd3: return 'O';
  case 0xda: return 'U';
  }
  return c;
}

// An accented wide letter in a tile of the name (kTileItemName + 1 on, free
// with the wide letters): the game's letter (rows 1-6) without one row (the
// middle bar of the E stays), and the accent on row 0
static int g_wide_accents;
static int WideAccentTile(char c) {
  if (g_wide_accents >= 15)
    return 0xf5;
  int t = kTileItemName + 1 + g_wide_accents++;
  char base = Unaccented(c);
  const uint16 *src = &g_zenv.vram[(0x7000 + (0x150 + base - 'A') * 8) & 0x7fff];
  uint16 *dst = &g_zenv.vram[(0x7000 + t * 8) & 0x7fff];
  uint16 bg = (kColorBg & 1 ? 0xff : 0) | (kColorBg & 2 ? 0xff00 : 0);
  int drop = base == 'E' ? 4 : base == 'U' ? 1 : 2;
  dst[0] = bg, dst[1] = bg, dst[7] = src[7];
  for (int r = 2, k = 1; r <= 6; k++)
    if (k != drop)
      dst[r++] = src[k];
  // the accent: two pixels right of the middle, letter colour on row 0
  for (int x = 4; x <= 5; x++) {
    int b = 7 - x;
    dst[0] = (dst[0] & ~(0x101 << b)) | (kColorFg & 1) << b | (kColorFg >> 1 & 1) << (b + 8);
  }
  return t;
}

// Lettere larghe del gioco (8 pixel, come nei nomi inglesi): A-Z dalla
// casella 0x150, lo spazio e' 0xf5. Scrive in dst le caselle di s allineato
// a destra (right) o a sinistra in n caselle; falso se non ci sta o ha
// lettere che il gioco non ha
static bool DrawWide(uint16 *dst, int n, const char *s, uint16 attr, bool right) {
  int len = (int)strlen(s);
  if (!WideFits(s, len, n))
    return false;
  int x = right ? n - len : 0;
  for (int i = 0; i < n; i++) {
    int c = i - x;
    char ch = c >= 0 && c < len ? s[c] : ' ';
    dst[i] = attr | (ch == '\'' ? kTileItemName : Accented(ch) ? WideAccentTile(ch) :
                     ch != ' ' ? 0x150 + ch - 'A' : 0xf5);
  }
  return true;
}

static void ClearTiles(int tile, int ntiles) {
  uint16 fill = (kColorBg & 1 ? 0xff : 0) | (kColorBg & 2 ? 0xff00 : 0);
  for (int i = 0; i < ntiles * 8; i++)
    g_zenv.vram[(0x7000 + tile * 8 + i) & 0x7fff] = fill;
}

// Intestazioni: testo, caselle occupate
static const struct { const char *text; uint8 tiles; } kLabels[] = {
  { "STRUMENTO", 5 },
  { "AZIONE", 3 },
  { "EQUIPAGGIAMENTO", 8 },
  { "OGGETTI LABIRINTO", 8 },
  { "AMULETI", 5 },
  { "CRISTALLI", 5 },
};

// Spanish headers: the words of the modern item menu (hd_inv.c), within the
// same 34 tiles ("OBJETOS DE MAZMORRA" is 77 pixels, the box 64)
static const struct { const char *text; uint8 tiles; } kLabelsEs[] = {
  { "OBJETO", 3 },
  { "ACCI\xd3N", 3 },
  { "EQUIPO", 3 },
  { "OBJ. DE MAZMORRA", 8 },
  { "COLGANTES", 5 },
  { "CRISTALES", 5 },
};

void HudIt_DrawLabel(uint16 *dst, int label) {
  bool es = HudEs_Active();
  int tile = kTileLabels;
  for (int i = 0; i < label; i++)
    tile += es ? kLabelsEs[i].tiles : kLabels[i].tiles;
  int n = es ? kLabelsEs[label].tiles : kLabels[label].tiles;
  ClearTiles(tile, n);
  // il testo comincia dal primo pixel e sta fra la riga 1 e la 5, come "ITEM"
  DrawText(tile, n, kSmall, (int)countof(kSmall), 5, es ? kLabelsEs[label].text : kLabels[label].text, 0, 1);
  for (int i = 0; i < n; i++)
    dst[i] = kTileAttr | (tile + i);
}

// Header of the box of the four swords in the Palace of the Four Swords
// (FsPalace_MenuSwords), in every language, in the small letters of the
// headers. The words of the GBA box (French without accents as there; the
// GBA writes French, German and Spanish on two rows). Tiles 0x1E0-0x1E7: after those of the headers, the abilities and
// LEVANTAR, and after the French and German abilities (up to 0x1DB)
enum { kTileFsSwords = kTileBase + 96 };

const char *HudIt_FsSwordsName(void) {
  return HudIt_Active() ? "QUADRISPADA" : HudEs_Active() ? "ESPADA CU\xc1" "DRUPLE" :
                  HudFr_Active() ? "EPEE DE QUATRE" : HudDe_Active() ? "SCHWERT DER VIER" : "4-SWORD";
}

void HudIt_DrawFsSwordsLabel(uint16 *dst) {
  const char *s = HudIt_FsSwordsName();
  ClearTiles(kTileFsSwords, 8);
  DrawText(kTileFsSwords, 8, kSmall, (int)countof(kSmall), 5, s, 0, 1);
  for (int i = 0; i < 8; i++)
    dst[i] = kTileAttr | (kTileFsSwords + i);
}

// Nome italiano dell'oggetto, con '\n' dove va a capo (righe al massimo di
// 64 pixel); stessa scelta di Hud_DrawSelectedYButtonItem
static const char *ItemName(int item, int btn_index) {
  static const char *const kBottles[9] = {
    "FUNGO", "AMPOLLA", "POZIONE\nVITA", "POZIONE\nMAGICA", "POZIONE\nCURATUTTO",
    "FATA", "APE", "APE\nDORATA", "POZIONE\nD'ORO",
  };
  // items 1, 5, 13, 16 and 20 are named by the switch below
  static const char *const kItems[20] = {
    "", "BOOMERANG", "ARPIONE", "BOMBA", "",
    "BACCHETTA DEL\nFUOCO", "BACCHETTA DEL\nGHIACCIO", "FIAMMA", "ETERE", "SISMA",
    "LANTERNA", "MARTELLO\nMAGICO", "", "RETINO PER\nFARFALLE", "LIBRO DI\nMUDORA",
    "", "BASTONE DI\nSOMARIA", "BASTONE DI\nBYRNA", "MANTELLO\nMAGICO", "",
  };
  // inventario esteso: quattro bottiglie, la 16 e' la pala; in quello
  // originale la 16 e' la bottiglia scelta
  if (item >= kHudItem_Bottle1 && item <= kHudItem_Bottle4) {
    int bottle = link_bottle_info[item - kHudItem_Bottle1];
    return bottle >= 1 && bottle <= 9 ? kBottles[bottle - 1] : "";
  }
  if (item == kHudItem_BottleOld && !Hud_ExtendedInventory()) {
    int i = link_item_bottle_index;
    int bottle = i >= 1 && i <= 4 ? link_bottle_info[i - 1] : 0;
    return bottle >= 1 && bottle <= 9 ? kBottles[bottle - 1] : "";
  }
  switch (item) {
  case 0: return btn_index ? "NON\nASSEGNATO" : "";
  case 1: return link_item_bow == 2 ? "ARCO E FRECCE" : link_item_bow == 4 ? "ARCO E FRECCE\nD'ARGENTO" : "ARCO";
  case 5: return link_item_mushroom != 1 ? "POLVERE\nMAGICA" : "FUNGO";
  case kHudItem_Flute: return link_item_flute != 1 ? "OCARINA" : "PALA";
  case kHudItem_Shovel: return "PALA";
  case 20: return link_item_mirror != 1 ? "SPECCHIO\nMAGICO" : "";
  }
  return item >= 1 && item <= 20 ? kItems[item - 1] : "";
}

// Spanish name of the item for the classic box: the names of the modern
// item menu (hd_inv.c, from the GBA), with '\n' where the line breaks; a
// line over 8 letters takes the narrow letters (64 pixels)
static const char *ItemNameEs(int item, int btn_index) {
  static const char *const kBottles[9] = {
    "SETA", "BOTELLA", "POCI\xd3N\nROJA", "POCI\xd3N\nVERDE", "POCI\xd3N\nAZUL",
    "HADA", "ABEJA", "ABEJA\nDORADA", "POCI\xd3N\nDORADA",
  };
  static const char *const kItems[20] = {
    "", "", "GANCHO", "BOMBA", "",
    "CETRO\nDE FUEGO", "CETRO\nDE HIELO", "LLAMARADA", "HELADA", "TEMBLOR",
    "LINTERNA", "MARTILLO\nM\xc1GICO", "", "RED", "LIBRO DE\nMUDORA",
    "", "VARA DE\nSOMARIA", "VARA DE\nBYRNA", "CAPA\nM\xc1GICA", "",
  };
  if (item >= kHudItem_Bottle1 && item <= kHudItem_Bottle4) {
    int bottle = link_bottle_info[item - kHudItem_Bottle1];
    return bottle >= 1 && bottle <= 9 ? kBottles[bottle - 1] : "";
  }
  if (item == kHudItem_BottleOld && !Hud_ExtendedInventory()) {
    int i = link_item_bottle_index;
    int bottle = i >= 1 && i <= 4 ? link_bottle_info[i - 1] : 0;
    return bottle >= 1 && bottle <= 9 ? kBottles[bottle - 1] : "";
  }
  switch (item) {
  case 0: return btn_index ? "SIN\nASIGNAR" : "";
  case 1: return link_item_bow == 2 ? "ARCO Y\nFLECHAS" : link_item_bow == 4 ? "FLECHAS\nDE PLATA" : "ARCO";
  // the GBA calls both boomerangs BUMERAN
  case 2: return "BUMER\xc1N";
  case 5: return link_item_mushroom != 1 ? "POLVOS\nM\xc1GICOS" : "SETA";
  case kHudItem_Flute: return link_item_flute != 1 ? "FLAUTA" : "PALA";
  case kHudItem_Shovel: return "PALA";
  case 20: return link_item_mirror != 1 ? "ESPEJO\nM\xc1GICO" : "";
  }
  return item >= 1 && item <= 20 ? kItems[item - 1] : "";
}

const char *HudIt_ItemNameFor(int item) {
  return ItemName(item, 0);
}

void HudIt_DrawItemName(uint16 *dst, int item, int btn_index) {
  const char *name = HudEs_Active() ? ItemNameEs(item, btn_index) : ItemName(item, btn_index);
  const char *nl = strchr(name, '\n');
  char first[24];
  const char *second = name;
  first[0] = 0;
  if (nl) {
    int n = (int)(nl - name) < (int)sizeof(first) - 1 ? (int)(nl - name) : (int)sizeof(first) - 1;
    memcpy(first, name, n);
    first[n] = 0;
    second = nl + 1;
  }
  // Due righe di 8 caselle: come nel gioco, un nome corto sta sulla seconda
  // riga a sinistra; con due righe la prima e' a sinistra e la seconda a destra.
  // Se ogni riga ci sta in 8 lettere si usano le lettere larghe del gioco
  // (FIAMMA, POZIONE VITA), altrimenti il carattere stretto. Un nome con l'a
  // capo scritto lo tiene (BASTONE DI / BYRNA resta stretto come SOMARIA);
  // uno senza prova ogni a capo fra due parole, scegliendo le righe piu'
  // pari (ARCO E / FRECCE)
  // BOOMERANG ha 9 lettere, ma il gioco lo ha gia' disegnato largo in 8
  // caselle (0x170-0x177, come nel nome inglese)
  if (!strcmp(name, "BOOMERANG")) {
    for (int i = 0; i < 8; i++) {
      dst[i] = kTileAttr | 0xf5;
      dst[32 + i] = kTileAttr | (0x170 + i);
    }
    return;
  }
  char wide1[24], wide2[24];
  bool wide =WideFits(first, (int)strlen(first), 8) && WideFits(second, (int)strlen(second), 8);
  bool wide_two = nl != NULL;
  if (wide) {
    strcpy(wide1, first);
    strcpy(wide2, second);
  } else if (!nl) {
    char flat[48];
    int len = (int)strlen(name) < (int)sizeof(flat) - 1 ? (int)strlen(name) : (int)sizeof(flat) - 1;
    memcpy(flat, name, len);
    flat[len] = 0;
    for (int i = 0; i < len; i++)
      if (flat[i] == '\n')
        flat[i] = ' ';
    if (WideFits(flat, len, 8)) {
      wide1[0] = 0;
      strcpy(wide2, flat);
      wide = true, wide_two = false;
    } else {
      int best = -1, best_max = 99;
      for (int i = 1; i < len - 1; i++) {
        int m = i > len - 1 - i ? i : len - 1 - i;
        if (flat[i] == ' ' && i < (int)sizeof(wide1) && len - 1 - i < (int)sizeof(wide2) &&
            WideFits(flat, i, 8) && WideFits(flat + i + 1, len - 1 - i, 8) && m < best_max)
          best = i, best_max = m;
      }
      if (best >= 0) {
        memcpy(wide1, flat, best);
        wide1[best] = 0;
        strcpy(wide2, flat + best + 1);
        wide = true, wide_two = true;
      }
    }
  }
  uint16 row1[8], row2[8];
  g_wide_accents = 0;
  if (wide && DrawWide(row1, 8, wide1, kTileAttr, false) && DrawWide(row2, 8, wide2, kTileAttr, wide_two)) {
    if (strchr(name, '\'')) {
      ClearTiles(kTileItemName, 1);
      DrawText(kTileItemName, 1, &kWideApostrophe, 1, 2, "'", 0, 1);
    }
    memcpy(dst, row1, sizeof(row1));
    memcpy(dst + 32, row2, sizeof(row2));
    return;
  }
  int n = (int)countof(kNarrow);
  ClearTiles(kTileItemName, 16);
  DrawText(kTileItemName, 8, kNarrow, n, 6, first, 0, 1);
  int x2 = nl ? 64 - TextWidth(kNarrow, n, second) : 0;
  DrawText(kTileItemName + 8, 8, kNarrow, n, 6, second, x2 < 0 ? 0 : x2, 1);
  for (int i = 0; i < 8; i++) {
    dst[i] = kTileAttr | (kTileItemName + i);
    dst[32 + i] = kTileAttr | (kTileItemName + 8 + i);
  }
}

void HudIt_DrawAbility(uint16 *dst, int ability, int level, bool wide) {
  static const char *const kAbilities[6] = { "ALZA", "LEGGI", "PARLA", "TIRA", "CORRI", "NUOTA" };
  // Spanish: the words of the GBA (and of the modern HUD)
  static const char *const kAbilitiesEs[6] = { "LEVANTAR", "LEER", "HABLAR", "TIRAR", "CORRER", "NADAR" };
  char buf[12];
  bool es = HudEs_Active();
  const char *s = (es ? kAbilitiesEs : kAbilities)[ability];
  int lv = level < 1 ? 1 : level > 3 ? 3 : level;
  if (es && ability == 0) {
    // LEVANTAR and the digit of the game's ".N" of LIFT.N (0x127-0x129,
    // columns 2-6, rows 2-6), two pixels apart, as LEVANTAR3 on the GBA. In
    // the 6 column box with the narrow letters (5 tiles and a gap before
    // NADAR); in the 5 column one only the small letters leave room for it
    const Glyph *font = wide ? kNarrow : kSmall;
    int n = wide ? (int)countof(kNarrow) : (int)countof(kSmall), tiles = wide ? 6 : 5;
    int w = TextWidth(font, n, s), x = (tiles * 8 - (w + 7)) / 2;
    if (wide)
      x = 0;
    ClearTiles(kTileLevantar, tiles);
    DrawText(kTileLevantar, tiles, font, n, wide ? 6 : 5, s, x, wide ? 1 : 2);
    uint16 *vram = g_zenv.vram;
    const uint16 *src = &vram[(0x7000 + (0x127 + lv - 1) * 8) & 0x7fff];
    for (int r = 0; r < 8; r++)
      for (int c = 2; c < 7; c++) {
        int b = 7 - c, v = (src[r] >> b & 1) | (src[r] >> (b + 8) & 1) << 1;
        int px = x + w + c - wide;  // in the 6 columns one pixel closer: more room before NADAR
        if (v != kColorFg || px >= tiles * 8)
          continue;
        uint16 *word = &vram[(0x7000 + (kTileLevantar + px / 8) * 8 + r) & 0x7fff];
        int bit = 7 - (px & 7);
        *word = (*word & ~(0x101 << bit)) | (kColorFg & 1) << bit | (kColorFg >> 1 & 1) << (bit + 8);
      }
    for (int i = 0; i < tiles; i++)
      dst[i] = 0x2c00 | (kTileLevantar + i);
    return;
  }
  // Lettere larghe solo se le colonne sono staccate (riquadro a 6 colonne):
  // le parole di 5 lettere riempiono le 5 caselle. ALZA.N usa la casella ".N"
  // di LIFT.N (0x127-0x129)
  if (wide && DrawWide(dst, 5, s, 0x2c00, false)) {
    if (ability == 0)
      dst[4] = 0x2c00 | (0x127 + lv - 1);
    return;
  }
  // con le colonne attaccate restano strette: le parole di 5 lettere
  // riempiono le 5 caselle e si attaccano a quelle accanto
  if (ability == 0) {
    // ALZA.1, ALZA.2, ALZA.3 come LIFT.1-3: il livello dei guanti
    memcpy(buf, "ALZA.1", 7);
    buf[5] = '0' + lv;
    s = buf;
  }
  // nel mezzo delle 5 caselle: le parole di 5 lettere restano staccate
  int tile = kTileAbilities + ability * 5, n = (int)countof(kNarrow);
  int x = (40 - TextWidth(kNarrow, n, s)) / 2;
  ClearTiles(tile, 5);
  DrawText(tile, 5, kNarrow, n, 6, s, x < 0 ? 0 : x, 1);
  for (int i = 0; i < 5; i++)
    dst[i] = 0x2c00 | (tile + i);  // palette 3, come le abilita' del gioco
}

// ---------------------------------------------------------------------------
// Scritte disegnate nella grafica del gioco: "VITA" al posto di "LIFE"
// nell'HUD e "MAPPA" al posto di "MAP" nella mappa dei labirinti. Le caselle
// si cambiano solo mentre la PPU disegna (HudIt_BeforeRender) e poi si
// rimettono (HudIt_AfterRender): la VRAM del gioco non cambia.

// "LIFE" nelle caselle 0xAB-0xAC (2 bit per pixel, colore 2 lettere, 3 ombra)
static const uint16 kLifeTiles[16] = {
  0x6622, 0x6622, 0x6622, 0x6622, 0x6622, 0x7e0a, 0x7e7e, 0x0000,
  0xff11, 0xff77, 0xff11, 0xff77, 0xcc44, 0xcf41, 0xcfcf, 0x0000,
};
// "VITA" disegnata da zero come "LIFE": lettere alte 6 con un tratto di 1
// pixel, ombra a destra e sotto
static const char *const kVitaRows[6] = {
  ".#.#.#..###..#..",
  ".#.#.#...#..#.#.",
  ".#.#.#...#..#.#.",
  ".#.#.#...#..###.",
  ".#.#.#...#..#.#.",
  "..#..#...#..#.#.",
};

// "VIDA" for Spanish: the T of VITA becomes a D in the same style
static const char *const kVidaRows[6] = {
  ".#.#.#..##...#..",
  ".#.#.#..#.#.#.#.",
  ".#.#.#..#.#.#.#.",
  ".#.#.#..#.#.###.",
  ".#.#.#..#.#.#.#.",
  "..#..#..##..#.#.",
};

static bool VitaPixel(int x, int y) {
  const char *const *rows = HudEs_Active() ? kVidaRows : kVitaRows;
  return x >= 0 && x < 16 && y >= 0 && y < 6 && rows[y][x] == '#';
}

static void MakeVitaTiles(uint16 out[16]) {
  memset(out, 0, 16 * sizeof(uint16));
  for (int y = 0; y < 8; y++)
    for (int x = 0; x < 16; x++) {
      int p = VitaPixel(x, y) ? 2 :
              (VitaPixel(x - 1, y) || VitaPixel(x, y - 1) || VitaPixel(x - 1, y - 1)) ? 3 : 0;
      uint16 *w = &out[(x >> 3) * 8 + y];
      int b = 7 - (x & 7);
      *w |= (p & 1) << b | (p >> 1) << (b + 8);
    }
}

// Cartiglio "MAP" della mappa dei labirinti: 6 x 2 caselle (0x102-0x107 e
// 0x112-0x117), lettere larghe 7 con 3 colonne fra l'una e l'altra (M 10-16,
// A 20-26, P 30-36). "MAPPA" usa le colonne di quelle lettere, con fra le
// lettere 2 colonne invece di 3 (64 pixel, quanto l'interno della cornice)
static const uint8 kMappaCols[64] = {
  0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16,  // coda e M
  17, 19, 20, 21, 22, 23, 24, 25, 26,                       // A
  27, 29, 30, 31, 32, 33, 34, 35, 36,                       // P
  27, 29, 30, 31, 32, 33, 34, 35, 36,                       // P
  17, 19, 20, 21, 22, 23, 24, 25, 26,                       // A
  37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47,               // coda
};

// "MAPA" for Spanish: the letters keep their 3 columns apart, and the banner
// grows by 3 columns of its plain middle (column 18) on each side
static const uint8 kMapaCols[64] = {
  0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 18, 18, 18,  // tail
  10, 11, 12, 13, 14, 15, 16, 17, 18, 19,    // M
  20, 21, 22, 23, 24, 25, 26, 27, 28, 29,    // A
  30, 31, 32, 33, 34, 35, 36, 17, 18, 19,    // P
  20, 21, 22, 23, 24, 25, 26, 18, 18, 18,    // A
  37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47,  // tail
};

// "LIVELLO" disegnata da zero come "LEVEL" (caselle 0x132-0x14a): lettere
// piene larghe 2 pixel, alte 10, con 1 pixel di contorno tutto intorno
// (colore 2 pieno, 3 contorno) e una colonna di contorno fra le lettere
static const char *const kLivelloGlyphs[7][10] = {
  { "##..", "##..", "##..", "##..", "##..", "##..", "##..", "##..", "####", "####" },
  { "##", "##", "##", "##", "##", "##", "##", "##", "##", "##" },
  { "##..##", "##..##", "##..##", "##..##", "##..##", "##..##", ".####.", ".####.", "..##..", "..##.." },
  { "#####", "#####", "##...", "##...", "####.", "####.", "##...", "##...", "#####", "#####" },
  { "##..", "##..", "##..", "##..", "##..", "##..", "##..", "##..", "####", "####" },
  { "##..", "##..", "##..", "##..", "##..", "##..", "##..", "##..", "####", "####" },
  { ".####.", "######", "##..##", "##..##", "##..##", "##..##", "##..##", "##..##", "######", ".####." },
};
// N for "NIVEL" in the same style
static const char *const kNivelN[10] = {
  "##..##", "##..##", "###.##", "###.##", "######", "######", "##.###", "##.###", "##..##", "##..##",
};

// 2 caselle di VITA, 16 di MAPPA e 16 di LIVELLO, 3 x 2 del piano, 4 x 2
// mezze caselle delle lettere e delle etichette dei piani nella mappa
enum { kItMaxSaved = 96 };
static uint16 g_it_saved_chr[kItMaxSaved][8], g_it_saved_chr_adr[kItMaxSaved];
static uint16 g_it_saved_map[kItMaxSaved], g_it_saved_map_adr[kItMaxSaved];
static int g_it_saved_chr_n, g_it_saved_map_n;

static void SaveChr(Ppu *ppu, int adr) {
  if (g_it_saved_chr_n >= kItMaxSaved)
    return;
  g_it_saved_chr_adr[g_it_saved_chr_n] = adr;
  memcpy(g_it_saved_chr[g_it_saved_chr_n++], &ppu->vram[adr], 8 * sizeof(uint16));
}

static void SetMap(Ppu *ppu, int adr, uint16 v) {
  if (g_it_saved_map_n >= kItMaxSaved)
    return;
  g_it_saved_map_adr[g_it_saved_map_n] = adr;
  g_it_saved_map[g_it_saved_map_n++] = ppu->vram[adr];
  ppu->vram[adr] = v;
}

// Voce della mappa dello strato 3 alla casella a
static uint16 *Bg3Map(Ppu *ppu, int a) {
  return &ppu->vram[(ppu->bgLayer[2].tilemapAdr + a) & 0x7fff];
}

// Pixel (x, y) di una voce della mappa dello strato 3 (con i ribaltamenti)
static int Bg3Pixel(Ppu *ppu, uint16 entry, int x, int y) {
  if (entry & 0x4000) x = 7 - x;
  if (entry & 0x8000) y = 7 - y;
  uint16 w = ppu->vram[(ppu->bgLayer[2].tileAdr + (entry & 0x3ff) * 8 + y) & 0x7fff];
  int b = 7 - x;
  return (w >> b & 1) | (w >> (b + 8) & 1) << 1;
}

// Prima casella della mappa dello strato 3 con le caselle top[0..n-1] e
// sotto bottom[0..n-1], o -1 (map entries compared under mask)
static int FindBg3Words(Ppu *ppu, const uint16 *top, const uint16 *bottom, int n, uint16 mask) {
  for (int a = 32; a < 32 * 31; a++) {
    if (a % 32 < 1 || a % 32 + n > 31)
      continue;
    int i = 0;
    while (i < n && (*Bg3Map(ppu, a + i) & mask) == top[i] && (*Bg3Map(ppu, a + 32 + i) & mask) == bottom[i])
      i++;
    if (i == n)
      return a;
  }
  return -1;
}

// Mette le prime cols colonne di caselle dell'immagine img (16 pixel di
// altezza, valori 0-3) in cols x 2 caselle dello strato 3 a partire dalla
// casella a, con l'attributo attr, usando caselle che nessuna voce della
// mappa mostra (rimesse da HudIt_AfterRender)
static void PutBg3Tiles(Ppu *ppu, int a, uint16 attr, uint8 img[16][64], int cols) {
  int n_tiles = cols * 2;
  static uint8 used[512];
  memset(used, 0, sizeof(used));
  for (int i = 0; i < 32 * 32; i++)
    if ((*Bg3Map(ppu, i) & 0x3ff) < 512)
      used[*Bg3Map(ppu, i) & 0x3ff] = 1;
  int tileadr = ppu->bgLayer[2].tileAdr, tiles[16], n = 0;
  // solo caselle dello strato 3 (prima della fine della VRAM)
  for (int t = 1; t < 512 && n < n_tiles; t++)
    if (!used[t] && tileadr + t * 8 + 8 <= 0x8000)
      tiles[n++] = t;
  if (n < n_tiles)
    return;
  for (int k = 0; k < n_tiles; k++) {
    int r = k / cols, c = k % cols, adr = tileadr + tiles[k] * 8;
    SaveChr(ppu, adr);
    for (int y = 0; y < 8; y++) {
      uint16 w = 0;
      for (int x = 0; x < 8; x++) {
        int p = img[r * 8 + y][c * 8 + x], b = 7 - x;
        w |= (p & 1) << b | (p >> 1) << (b + 8);
      }
      ppu->vram[adr + y] = w;
    }
  }
  for (int k = 0; k < n_tiles; k++)
    SetMap(ppu, (ppu->bgLayer[2].tilemapAdr + a + (k / cols) * 32 + k % cols) & 0x7fff, attr | tiles[k]);
}

static void BannerToMappa(Ppu *ppu) {
  static const uint16 kTop[6] = { 0x102, 0x103, 0x104, 0x105, 0x106, 0x107 };
  static const uint16 kBottom[6] = { 0x112, 0x113, 0x114, 0x115, 0x116, 0x117 };
  int a = FindBg3Words(ppu, kTop, kBottom, 6, 0x3ff);
  if (a < 0)
    return;
  uint8 img[16][64];
  const uint8 *cols = HudEs_Active() ? kMapaCols : kMappaCols;
  for (int y = 0; y < 16; y++)
    for (int x = 0; x < 64; x++) {
      int sx = cols[x];
      img[y][x] = Bg3Pixel(ppu, *Bg3Map(ppu, a + (y >> 3) * 32 + (sx >> 3)), sx & 7, y & 7);
    }
  // una casella piu' a sinistra: 8 caselle dove ce n'erano 6
  PutBg3Tiles(ppu, a - 1, *Bg3Map(ppu, a) & ~0x3ff, img, 8);
}

// More letters in the style of LIVELLO, for NIVEAU and STUFE
static const char *const kLevelA[10] = {
  ".####.", "######", "##..##", "##..##", "######", "######", "##..##", "##..##", "##..##", "##..##",
};
static const char *const kLevelU[10] = {
  "##..##", "##..##", "##..##", "##..##", "##..##", "##..##", "##..##", "##..##", "######", ".####.",
};
static const char *const kLevelS[10] = {
  ".####", "#####", "##...", "##...", "####.", ".####", "...##", "...##", "#####", "####.",
};
static const char *const kLevelT[10] = {
  "######", "######", "..##..", "..##..", "..##..", "..##..", "..##..", "..##..", "..##..", "..##..",
};
static const char *const kLevelF[10] = {
  "#####", "#####", "##...", "##...", "####.", "####.", "##...", "##...", "##...", "##...",
};

static const char *const *LevelGlyph(char c) {
  switch (c) {
  case 'L': return kLivelloGlyphs[0];
  case 'I': return kLivelloGlyphs[1];
  case 'V': return kLivelloGlyphs[2];
  case 'E': return kLivelloGlyphs[3];
  case 'O': return kLivelloGlyphs[6];
  case 'N': return kNivelN;
  case 'A': return kLevelA;
  case 'U': return kLevelU;
  case 'S': return kLevelS;
  case 'T': return kLevelT;
  default: return kLevelF;
  }
}

static void LevelToLivello(Ppu *ppu) {
  static const uint16 kTop[4] = { 0x132, 0x133, 0x138, 0x13a };
  static const uint16 kBottom[4] = { 0x142, 0x143, 0x149, 0x14a };
  int a = FindBg3Words(ppu, kTop, kBottom, 4, 0x3ff);
  if (a < 0)
    return;
  // "LIVELLO" (righe 5-14 come "LEVEL"), 4 pixel e il numero (la casella
  // dopo quella vuota), centrati nelle 8 x 2 caselle da una a sinistra
  uint8 fill[16][64];
  memset(fill, 0, sizeof(fill));
  // the word of the language, with the letters of LIVELLO and the others
  // in the same style: the official French and German versions keep LEVEL
  const char *word = HudEs_Active() ? "NIVEL" : HudFr_Active() ? "NIVEAU" : HudDe_Active() ? "STUFE" : "LIVELLO";
  int x = 1;
  for (int i = 0; word[i]; i++) {
    const char *const *g = LevelGlyph(word[i]);
    int w = (int)strlen(g[0]);
    for (int r = 0; r < 10; r++)
      for (int c = 0; c < w; c++)
        if (g[r][c] == '#')
          fill[5 + r][x + c] = 1;
    x += w + 1;
  }
  int text_w = x;  // con il contorno ai due lati
  int left = (64 - (text_w + 4 + 8)) / 2;
  uint8 img[16][64];
  memset(img, 0, sizeof(img));
  for (int y = 0; y < 16; y++)
    for (int c = 0; c < text_w; c++) {
      bool near = false;
      for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
          int yy = y + dy, xx = c + dx;
          near |= yy >= 0 && yy < 16 && xx >= 0 && xx < 64 && fill[yy][xx];
        }
      img[y][left + c] = fill[y][c] ? 2 : near ? 3 : 0;
    }
  int num_x = left + text_w + 4;
  for (int y = 0; y < 16; y++)
    for (int c = 0; c < 8; c++)
      img[y][num_x + c] = Bg3Pixel(ppu, *Bg3Map(ppu, a + 5 + (y >> 3) * 32), c, y & 7);
  PutBg3Tiles(ppu, a - 1, *Bg3Map(ppu, a) & ~0x3ff, img, 8);
}

// Indicatore del piano sotto i cuori (Hud_FloorIndicator): "1F" e "B1"
// diventano come sulla GBA "PT" (piano terra), "1oP" e "PS1". Le cifre sono
// quelle del gioco; P, T, S e o sono disegnate come le lettere B e F delle
// stesse caselle (aste di 2 pixel, colore 2, contorno 3 sui quattro lati).
// Con tre caratteri l'indicatore si allarga di una casella a sinistra.
static const uint16 kFloorGfx0[10] = { 0x2508, 0x2509, 0x2509, 0x250a, 0x250b, 0x250c, 0x250d, 0x251d, 0xe51c, 0x250e };
static const uint16 kFloorGfx1[10] = { 0x2518, 0x2519, 0xa509, 0x251a, 0x251b, 0x251c, 0x2518, 0xa51d, 0xe50c, 0xa50e };

// Lettere piene alte 14 righe (righe 1-14 delle caselle), larghe fino a 8
typedef struct FloorGlyph {
  char c;
  const char *rows[14];
} FloorGlyph;

static const FloorGlyph kFloorGlyphs[] = {
  { 'P', { ".#####", ".######", ".##..##", ".##..##", ".##..##", ".##..##", ".######", ".#####",
           ".##", ".##", ".##", ".##", ".##", ".##" } },
  { 'T', { ".######", ".######", "...##", "...##", "...##", "...##", "...##", "...##",
           "...##", "...##", "...##", "...##", "...##", "...##" } },
  { 'S', { "..####", ".######", ".##..##", ".##", ".##", ".##", ".#####", "..#####",
           ".....##", ".....##", ".....##", ".##..##", ".######", "..####" } },
  // o: anello sottile in alto, largo 6 con il contorno
  { 'o', { ".##", "#..#", "#..#", ".##", "", "", "", "", "", "", "", "", "", "" } },
  // Spanish: the full stop of B., 1.o and S.1 (GBA), on the last two rows
  { '.', { "", "", "", "", "", "", "", "", "", "", "", "", ".##", ".##" } },
};

static void PutFloorGlyph(uint8 fill[16][64], char c, int x0) {
  for (size_t i = 0; i < countof(kFloorGlyphs); i++)
    if (kFloorGlyphs[i].c == c)
      for (int r = 0; r < 14; r++)
        for (int x = 0; kFloorGlyphs[i].rows[r][x]; x++)
          if (kFloorGlyphs[i].rows[r][x] == '#')
            fill[1 + r][x0 + x] = 1;
}

static void FloorIndicatorToItalian(Ppu *ppu) {
  // Niente controllo del timer: quando arriva a 0 le caselle restano ancora
  // nella VRAM (Hud_RemoveSuperBombIndicator non chiede di aggiornarle) e
  // si vedeva l'inglese. Basta riconoscere le caselle del piano attuale
  int f = (int8)dung_cur_floor, n = f >= 0 ? f : -f;
  if (n > 9)
    return;
  uint16 top[2], bottom[2];
  if (f >= 0) {
    top[0] = kFloorGfx0[f], top[1] = 0x250f, bottom[0] = kFloorGfx1[f], bottom[1] = 0x251f;
  } else {
    top[0] = 0x251e, top[1] = kFloorGfx0[n - 1], bottom[0] = 0x2520, bottom[1] = kFloorGfx1[n - 1];
  }
  int a = FindBg3Words(ppu, top, bottom, 2, 0xffff);
  if (a < 0)
    return;
  static uint8 fill[16][64], img[16][64];
  memset(fill, 0, sizeof(fill));
  memset(img, 0, sizeof(img));
  int cols, digit_x = -1, b_x = -1;
  if (HudEs_Active()) {
    // as on the GBA map: "B." (bajo), "1.o", "S.1" (sotano); the B is the
    // game's
    if (f == 0) {
      cols = 2, b_x = 0;
      PutFloorGlyph(fill, '.', 8);
    } else if (f > 0) {
      cols = 3, digit_x = 0;
      PutFloorGlyph(fill, '.', 8);
      PutFloorGlyph(fill, 'o', 13);
    } else {
      cols = 3, digit_x = 15;
      PutFloorGlyph(fill, 'S', 0);
      PutFloorGlyph(fill, '.', 7);
    }
  } else if (f == 0) {
    cols = 2;
    PutFloorGlyph(fill, 'P', 0);
    PutFloorGlyph(fill, 'T', 8);
  } else if (f > 0) {
    cols = 3, digit_x = 1;     // 1 + cifra 8 + o 6 + P 8 + 1
    PutFloorGlyph(fill, 'o', 9);
    PutFloorGlyph(fill, 'P', 14);
  } else {
    cols = 3, digit_x = 16;
    PutFloorGlyph(fill, 'P', 0);
    PutFloorGlyph(fill, 'S', 8);
  }
  int w = cols * 8;
  for (int y = 0; y < 16; y++)
    for (int x = 0; x < w; x++) {
      bool near = (y > 0 && fill[y - 1][x]) || (y < 15 && fill[y + 1][x]) ||
                  (x > 0 && fill[y][x - 1]) || (x < w - 1 && fill[y][x + 1]);
      img[y][x] = fill[y][x] ? 2 : near ? 3 : 0;
    }
  for (int k = 0; k < 2; k++) {
    int x0 = k ? b_x : digit_x;
    if (x0 < 0)
      continue;
    // the digit, or the B of "B1"
    uint16 dt = k ? 0x251e : kFloorGfx0[n - 1], db = k ? 0x2520 : kFloorGfx1[n - 1];
    for (int y = 0; y < 16; y++)
      for (int x = 0; x < 8; x++) {
        int p = Bg3Pixel(ppu, y < 8 ? dt : db, x, y & 7);
        if (p && x0 + x < w)
          img[y][x0 + x] = p;
      }
  }
  PutBg3Tiles(ppu, cols == 3 ? a - 1 : a, *Bg3Map(ppu, a) & ~0x3ff & ~0xc000, img, cols);
}

// Piani della mappa dei labirinti come sulla GBA: a sinistra gli sprite di
// DungeonMap_DrawFloorNumberObjects (due caselle 8x8 a x 0x30 e 0x38), a
// destra le voci dello sfondo di DungeonMap_DrawFloorNumbersByRoom. Le
// caselle 0x1c-0x25 della seconda tavola degli sprite (B, F e le cifre)
// sono le stesse dello sfondo 0x31c-0x325. P, T, S e o si disegnano nello
// stesso stile (colore 6, alte 7, aste di 3 o 2 pixel) in quattro caselle
// che in quel fotogramma nessuno usa; le etichette di tre caratteri si
// allargano di una casella a sinistra (lo sprite in piu' e' una voce OAM
// nascosta). A destra la casella a sinistra e' sotto la cornice: le
// etichette di tre caratteri stanno nelle stesse due caselle con lettere e
// cifre strette (kMapNarrow). OAM e caselle si rimettono dopo il disegno.
static const char *const kMapGlyphs[5][7] = {
  { ".666666.", ".666..66", ".666..66", ".666666.", ".666....", ".666....", ".666...." },  // P
  { ".6666666", "...666..", "...666..", "...666..", "...666..", "...666..", "...666.." },  // T
  { "..66666.", ".66...66", ".66.....", "..66666.", "......66", ".66...66", "..66666." },  // S
  { "...666..", "..66.66.", "..66.66.", "...666..", "", "", "" },                           // o
  { "", "", "", "", "", "66", "66" },                                                         // .
};
// Spanish ordinal: the ring of the GBA, strokes of 2 pixels
static const char *const kMapOrdEs[7] = { "..6666..", ".66..66.", ".66..66.", ".66..66.", "..6666..", "", "" };
enum { kMapP, kMapT, kMapS, kMapOrd, kMapDot, kMapGlyphCount, kMapGlyph = 0x100 };

// Strette per le etichette di destra di tre caratteri (16 pixel)
typedef struct MapNarrowGlyph {
  char c;
  const char *rows[7];
} MapNarrowGlyph;
static const MapNarrowGlyph kMapNarrow[] = {
  { 'P', { "###.", "##.#", "##.#", "###.", "##..", "##..", "##.." } },
  { 'S', { ".###", "##..", "##..", ".##.", "..##", "..##", "###." } },
  { 'o', { ".##.", "#..#", "#..#", ".##.", "", "", "" } },
  { '.', { "..", "..", "..", "..", "..", "##", "##" } },
  { '1', { ".##.", "###.", ".##.", ".##.", ".##.", ".##.", "####" } },
  { '2', { ".###.", "##.##", "...##", "..##.", ".##..", "##...", "#####" } },
  { '3', { "####.", "...##", "...##", ".###.", "...##", "...##", "####." } },
  { '4', { "...##", "..###", ".#.##", "#..##", "#####", "...##", "...##" } },
  { '5', { "#####", "##...", "####.", "...##", "...##", "##.##", ".###." } },
  { '6', { ".###.", "##...", "####.", "##.##", "##.##", "##.##", ".###." } },
  { '7', { "#####", "...##", "..##.", "..##.", ".##..", ".##..", ".##.." } },
  { '8', { ".###.", "##.##", "##.##", ".###.", "##.##", "##.##", ".###." } },
};

// Scrive una casella 8x8 a 4 bit con i pixel img[y][x0..x0+7] (colori)
static void WriteObjTile4(Ppu *ppu, int adr, uint8 img[7][16], int x0) {
  memset(&ppu->vram[adr], 0, 16 * sizeof(uint16));
  for (int y = 0; y < 7; y++)
    for (int x = 0; x < 8; x++) {
      int c = img[y][x0 + x], b = 7 - x;
      ppu->vram[adr + y] |= (c & 1) << b | (c >> 1 & 1) << (b + 8);
      ppu->vram[adr + 8 + y] |= (c >> 2 & 1) << b | (c >> 3 & 1) << (b + 8);
    }
}

// Etichetta stretta di tre caratteri in 16 x 7 pixel (colore 6), da x = 1
static void MakeNarrowLabel(const char *text, uint8 img[7][16]) {
  memset(img, 0, 7 * 16);
  int x = 1;
  for (int i = 0; text[i]; i++)
    for (size_t g = 0; g < countof(kMapNarrow); g++)
      if (kMapNarrow[g].c == text[i]) {
        int w = (int)strlen(kMapNarrow[g].rows[0]);
        for (int y = 0; y < 7; y++)
          for (int c = 0; kMapNarrow[g].rows[y][c]; c++)
            if (kMapNarrow[g].rows[y][c] == '#' && x + c < 16)
              img[y][x + c] = 6;
        x += w + 1;
        break;
      }
}

static uint16 g_map_saved_oam[0x110];
static bool g_map_oam_changed;

static int ObjTileVram(Ppu *ppu, int tile9) {
  int base = (tile9 & 0x100) ? ppu->objTileAdr2 : ppu->objTileAdr1;
  return (base + (tile9 & 0xff) * 16) & 0x7fff;
}

static int OamHigh(Ppu *ppu, int i) {
  return ppu->oam[0x100 + (i >> 3)] >> ((i & 7) * 2) & 3;
}

// Etichetta di un piano dalle due caselle (0x1c = B, 0x1d = F, 0x1e-0x25 =
// cifre 1-8): n caratteri in out (kMapGlyph | lettera, o la casella della cifra)
static int MapFloorLabel(int left, int right, int out[3]) {
  if (HudEs_Active()) {
    // as on the GBA: "S.1", "B." and "1.o" (the B and the digits are the game's)
    if (left == 0x1c && right >= 0x1e && right <= 0x25) {
      out[0] = kMapGlyph | kMapS, out[1] = kMapGlyph | kMapDot, out[2] = right;
      return 3;
    }
    if (right == 0x1d && left == 0x1e) {
      out[0] = 0x1c, out[1] = kMapGlyph | kMapDot;
      return 2;
    }
    if (right == 0x1d && left > 0x1e && left <= 0x25) {
      out[0] = left - 1, out[1] = kMapGlyph | kMapDot, out[2] = kMapGlyph | kMapOrd;
      return 3;
    }
    return 0;
  }
  if (left == 0x1c && right >= 0x1e && right <= 0x25) {
    out[0] = kMapGlyph | kMapP, out[1] = kMapGlyph | kMapS, out[2] = right;  // PS1
    return 3;
  }
  if (right == 0x1d && left == 0x1e) {
    out[0] = kMapGlyph | kMapP, out[1] = kMapGlyph | kMapT;  // PT
    return 2;
  }
  if (right == 0x1d && left > 0x1e && left <= 0x25) {
    out[0] = left - 1, out[1] = kMapGlyph | kMapOrd, out[2] = kMapGlyph | kMapP;  // 1oP
    return 3;
  }
  return 0;
}

static bool IsMapLabelSprite(uint16 q) {
  return (q & 0x1ff) >= 0x11c && (q & 0x1ff) <= 0x125;
}

static void FloorLabelsToItalian(Ppu *ppu) {
  if (ppu->objXValid || ppu->objYValid)
    return;
  int bg_tile_adr = ppu->bgLayer[0].tileAdr;
  if (ppu->bgLayer[1].tileAdr != bg_tile_adr)
    return;
  // Etichette di sinistra: coppie di sprite 8x8 della seconda tavola
  int pairs[16][2], np = 0;
  for (int i = 0; i < 128 && np < 16; i++) {
    uint16 p = ppu->oam[2 * i], q = ppu->oam[2 * i + 1];
    if ((p & 0xff) != 0x30 || OamHigh(ppu, i) || !IsMapLabelSprite(q))
      continue;
    for (int j = 0; j < 128; j++) {
      uint16 p2 = ppu->oam[2 * j], q2 = ppu->oam[2 * j + 1];
      if (j != i && (p2 & 0xff) == 0x38 && (p2 >> 8) == (p >> 8) && !OamHigh(ppu, j) &&
          (q2 & ~0x1ff) == (q & ~0x1ff) && IsMapLabelSprite(q2)) {
        int out[3];
        if (MapFloorLabel(q & 0xff, q2 & 0xff, out))
          pairs[np][0] = i, pairs[np++][1] = j;
        break;
      }
    }
  }
  // Etichette di destra: due voci vicine dello sfondo (B + cifra o cifra + F)
  int bg_pos[8][2], nb = 0;
  for (int l = 0; l < 2; l++) {
    BgLayer *bg = &ppu->bgLayer[l];
    int words = 1024 << (bg->tilemapWider + bg->tilemapHigher);
    for (int a = 1; a + 1 < words && nb < 8; a++) {
      int t0 = ppu->vram[(bg->tilemapAdr + a) & 0x7fff] & 0x3ff;
      int t1 = ppu->vram[(bg->tilemapAdr + a + 1) & 0x7fff] & 0x3ff;
      int out[3];
      if (t0 >= 0x31c && t0 <= 0x325 && t1 >= 0x31c && t1 <= 0x325 && (a & 31) != 0 &&
          MapFloorLabel(t0 - 0x300, t1 - 0x300, out))
        bg_pos[nb][0] = l, bg_pos[nb++][1] = a;
    }
  }
  if (np == 0 && nb == 0)
    return;
  // Quattro caselle della seconda tavola degli sprite che nessuno usa,
  // raggiungibili anche dallo sfondo (caselle degli strati 1 e 2 sotto 1024)
  static uint8 used[0x8000 / 16];
  memset(used, 0, sizeof(used));
  static const uint8 kSizes[8][2] = { {8, 16}, {8, 32}, {8, 64}, {16, 32}, {16, 64}, {32, 64}, {16, 32}, {16, 32} };
  for (int i = 0; i < 128; i++) {
    uint16 p = ppu->oam[2 * i], q = ppu->oam[2 * i + 1];
    if ((p >> 8) == 0xf0)
      continue;
    int n = kSizes[ppu->objSize & 7][OamHigh(ppu, i) >> 1] / 8;
    for (int r = 0; r < n; r++)
      for (int c = 0; c < n; c++) {
        int t = (q & 0x100) | ((q + r * 16) & 0xf0) | ((q + c) & 0xf);
        used[ObjTileVram(ppu, t) >> 4] = 1;
      }
  }
  for (int l = 0; l < 3; l++) {
    BgLayer *bg = &ppu->bgLayer[l];
    int words = 1024 << (bg->tilemapWider + bg->tilemapHigher);
    int size = l == 2 ? 8 : 16;  // modo 1: strato 3 a 2 bit
    for (int a = 0; a < words; a++) {
      int t = ppu->vram[(bg->tilemapAdr + a) & 0x7fff] & 0x3ff;
      int adr = (bg->tileAdr + t * size) & 0x7fff;
      used[adr >> 4] = 1;
      used[((adr + size - 1) & 0x7fff) >> 4] = 1;
    }
  }
  // 4 lettere e 2 caselle per ogni etichetta stretta di destra
  int glyph_obj[kMapGlyphCount + 2 * 8], ng = 0, need = kMapGlyphCount + 2 * nb;
  for (int k = 0x26; k < 0x100 && ng < need; k++) {
    int adr = ObjTileVram(ppu, 0x100 | k);
    int bt = ((adr - bg_tile_adr) & 0x7fff) >> 4;
    if (!used[adr >> 4] && bt < 1024 && !((adr - bg_tile_adr) & 15))
      glyph_obj[ng++] = k;
  }
  if (ng < need)
    return;
  for (int g = 0; g < need; g++) {
    int adr = ObjTileVram(ppu, 0x100 | glyph_obj[g]);
    SaveChr(ppu, adr);
    SaveChr(ppu, adr + 8);
  }
  for (int g = 0; g < kMapGlyphCount; g++) {
    uint8 img[7][16];
    memset(img, 0, sizeof(img));
    const char *const *rows = g == kMapOrd && HudEs_Active() ? kMapOrdEs : kMapGlyphs[g];
    for (int y = 0; y < 7; y++)
      for (int x = 0; rows[y][x]; x++)
        if (rows[y][x] != '.')
          img[y][x] = rows[y][x] - '0';
    WriteObjTile4(ppu, ObjTileVram(ppu, 0x100 | glyph_obj[g]), img, 0);
  }
  // sfondo: PT con le lettere larghe, le altre strette nelle stesse due voci
  for (int i = 0; i < nb; i++) {
    BgLayer *bg = &ppu->bgLayer[bg_pos[i][0]];
    int a = bg_pos[i][1];
    uint16 e0 = ppu->vram[(bg->tilemapAdr + a) & 0x7fff];
    uint16 e1 = ppu->vram[(bg->tilemapAdr + a + 1) & 0x7fff];
    int out[3], n = MapFloorLabel((e0 & 0x3ff) - 0x300, (e1 & 0x3ff) - 0x300, out);
    int tiles[2];
    if (n == 2) {
      for (int c = 0; c < 2; c++)
        tiles[c] = out[c] & kMapGlyph ? glyph_obj[out[c] & 0xff] : -1;
    } else {
      char text[4];
      for (int c = 0; c < 3; c++)
        text[c] = out[c] & kMapGlyph ? "PTSo."[out[c] & 0xff] : '1' + out[c] - 0x1e;
      text[3] = 0;
      uint8 img[7][16];
      MakeNarrowLabel(text, img);
      for (int c = 0; c < 2; c++) {
        tiles[c] = glyph_obj[kMapGlyphCount + 2 * i + c];
        WriteObjTile4(ppu, ObjTileVram(ppu, 0x100 | tiles[c]), img, c * 8);
      }
    }
    for (int c = 0; c < 2; c++) {
      // the game's own letter (the B of "B.") stays as it is
      int t = tiles[c] < 0 ? 0x300 + out[c] : ((ObjTileVram(ppu, 0x100 | tiles[c]) - bg_tile_adr) & 0x7fff) >> 4;
      SetMap(ppu, (bg->tilemapAdr + a + c) & 0x7fff, (e0 & 0xfc00) | t);
    }
  }
  // sprite: la terza casella e' una voce OAM nascosta, la prima libera: il
  // riquadro del piano evidenziato e' fatto di sprite che vengono dopo
  if (np == 0)
    return;
  memcpy(g_map_saved_oam, ppu->oam, sizeof(g_map_saved_oam));
  g_map_oam_changed = true;
  int spare = 0;
  for (int k = 0; k < np; k++) {
    int i = pairs[k][0], j = pairs[k][1];
    uint16 q = ppu->oam[2 * i + 1];
    int out[3], n = MapFloorLabel(q & 0xff, ppu->oam[2 * j + 1] & 0xff, out);
    int idx[3] = { i, j, -1 };
    if (n == 3) {
      while (spare < 128 && ((ppu->oam[2 * spare] >> 8) != 0xf0 || ppu->objScale[spare] ||
                            ppu->objIce[spare] || ppu->objRecolor[spare] || ppu->objGrey[spare] || ppu->objShake[spare] ||ppu->objUnderWater[spare] ||
                            ppu->objAsBg[spare] || ppu->objCastShadow[spare]))
        spare++;
      if (spare >= 128)
        continue;
      idx[2] = spare++;
    }
    int y = ppu->oam[2 * i] >> 8, x0 = n == 3 ? 0x2c : 0x30;
    for (int c = 0; c < n; c++) {
      int t = out[c] & kMapGlyph ? glyph_obj[out[c] & 0xff] : out[c];
      int s = idx[c];
      ppu->oam[2 * s] = (x0 + c * 8) | y << 8;
      ppu->oam[2 * s + 1] = (q & ~0xff) | t;
      ppu->oam[0x100 + (s >> 3)] &= ~(3 << ((s & 7) * 2));
    }
  }
}

// ---------------------------------------------------------------------------
// Weathervane of Kakariko: the letters N, E, S and W on the ground, written
// with the initials of the dialogue language (west is "Ovest" in Italian, east
// is "Osten" in German...). A new letter is drawn in the style of the game's
// (letter colour on the badge colour, strokes 2 pixels wide, rows 3-12) on the
// badge of the letter it replaces. The letters share their 8x8 tiles (the N is
// the W turned), so only the four map entries of a letter point to four other
// tiles, while the PPU draws the frame (HudIt_BeforeRender) or while an area
// image is drawn (HudIt_AreaChr). Polish keeps N E S W, as its compasses do
// (north and south both begin with P). Where the E stays, it gets serifs.

enum { kCompassE, kCompassS, kCompassW, kCompassLetters };

// Map entries (priority aside) of each letter, top left to bottom right, and
// a checksum of its two 8x8 tiles in that order
typedef struct CompassLetter {
  uint16 entry[4];
  uint16 tile[2];
  uint32 sum;
} CompassLetter;
static const CompassLetter kCompassLetter[kCompassLetters] = {
  { { 0x096f, 0x093f, 0x896f, 0x893f }, { 0x16f, 0x13f }, 0xebb566b1 },  // E
  { { 0x093c, 0x093d, 0xc93d, 0xc93c }, { 0x13c, 0x13d }, 0xe9121131 },  // S
  { { 0x093a, 0x493a, 0x093b, 0x493b }, { 0x13a, 0x13b }, 0x4cea61e1 },  // W
};

// New letters, 16 x 16 ('#' letter, the rest stays the badge), in the style
// of the GBA version: 8 pixels wide (columns 4-11) like the game's S, strokes
// 2 pixels wide, round letters with cut corners
enum { kGlyphO, kGlyphOUml, kGlyphV, kGlyphL, kGlyphZ, kGlyphE, kGlyphs };
static const char *const kCompassGlyph[kGlyphs][10] = {  // rows 3-12
  { ".....######.....", "....########....", "....##....##....", "....##....##....",
    "....##....##....", "....##....##....", "....##....##....", "....##....##....",
    "....########....", ".....######....." },  // O
  { ".....##..##.....", "................", ".....######.....", "....########....",
    "....##....##....", "....##....##....", "....##....##....", "....##....##....",
    "....########....", ".....######....." },  // O with umlaut
  { "....##....##....", "....##....##....", "....##....##....", "....##....##....",
    "....###..###....", ".....##..##.....", ".....######.....", "......####......",
    "......####......", ".......##......." },  // V
  { "....####........", "....####........", ".....##.........", ".....##.........",
    ".....##.........", ".....##.........", ".....##.........", ".....##...##....",
    "....########....", "....#######....." },  // L
  { "....########....", "....########....", ".........###....", "........###.....",
    ".......###......", "......###.......", ".....###........", "....###.........",
    "....########....", "....########...." },  // Z
  { "....#######.....", "....########....", ".....##...##....", ".....##.........",
    ".....######.....", ".....######.....", ".....##.........", ".....##...##....",
    "....########....", "....#######....." },  // E with serifs
};

// The letter that takes the place of E, S and W in each language (-1: kept)
typedef struct CompassLang {
  const char *lang;
  int8 glyph[kCompassLetters];
} CompassLang;
static const CompassLang kCompassLang[] = {
  { "it", { kGlyphE, -1, kGlyphO } },
  { "fr", { kGlyphE, -1, kGlyphO } },
  { "fr-c", { kGlyphE, -1, kGlyphO } },
  { "es", { kGlyphE, -1, kGlyphO } },
  { "pt", { kGlyphL, -1, kGlyphO } },
  { "de", { kGlyphO, -1, -1 } },
  { "nl", { kGlyphO, kGlyphZ, -1 } },
  { "sv", { kGlyphOUml, -1, kGlyphV } },
};
// Any other language (English, Polish...) keeps N E S W, with the E above
static const CompassLang kCompassLangOther = { NULL, { kGlyphE, -1, -1 } };

static const CompassLang *CompassLanguage(void) {
  const char *l = g_config.language;
  for (int i = 0; l && i < (int)countof(kCompassLang); i++)
    if (StringEqualsNoCase(l, kCompassLang[i].lang))
      return &kCompassLang[i];
  return &kCompassLangOther;
}

static int Pixel4bpp(const uint16 *t, int x, int y) {
  int b = 7 - x;
  return (t[y] >> b & 1) | (t[y] >> (b + 8) & 1) << 1 |
         (t[y + 8] >> b & 1) << 2 | (t[y + 8] >> (b + 8) & 1) << 3;
}

static bool IsCompassEntry(uint16 e, int letter, int q) {
  return (e & ~0x2000) == kCompassLetter[letter].entry[q];
}

// The four 8x8 tiles (top left to bottom right, not flipped) of glyph g drawn
// on the badge of letter `letter`, from the tiles at chr_base: false if they
// are not the game's
static bool MakeCompassTiles(const Ppu *ppu, int chr_base, int letter, int g, uint16 out[4][16]) {
  const CompassLetter *cl = &kCompassLetter[letter];
  uint16 t[2][16];
  uint32 sum = 0;
  for (int i = 0; i < 32; i++)
    sum = sum * 31 + (t[i >> 4][i & 15] = ppu->vram[(chr_base + cl->tile[i >> 4] * 16 + (i & 15)) & 0x7fff]);
  if (sum != cl->sum)
    return false;
  // the letter as the game draws it, and its two colours (the badge's is
  // the most used one)
  uint8 pix[16][16];
  int count[16] = { 0 };
  for (int q = 0; q < 4; q++) {
    uint16 e = cl->entry[q];
    const uint16 *tile = t[(e & 0x3ff) == cl->tile[0] ? 0 : 1];
    for (int y = 0; y < 8; y++)
      for (int x = 0; x < 8; x++) {
        int p = Pixel4bpp(tile, e & 0x4000 ? 7 - x : x, e & 0x8000 ? 7 - y : y);
        pix[(q >> 1) * 8 + y][(q & 1) * 8 + x] = p;
        count[p]++;
      }
  }
  int badge = 1, letter_col = 1;
  for (int c = 1; c < 16; c++)
    if (count[c] > count[badge])
      badge = c;
  for (int c = 1; c < 16; c++)
    if (c != badge && (letter_col == badge || count[c] > count[letter_col]))
      letter_col = c;
  memset(out, 0, 4 * 16 * sizeof(uint16));
  for (int y = 0; y < 16; y++)
    for (int x = 0; x < 16; x++) {
      if (!pix[y][x])
        continue;  // outside the badge
      bool on = y >= 3 && y < 13 && kCompassGlyph[g][y - 3][x] == '#';
      int p = on ? letter_col : badge, b = 7 - (x & 7);
      uint16 *o = out[(y >> 3) * 2 + (x >> 3)];
      o[y & 7] |= (p & 1) << b | (p >> 1 & 1) << (b + 8);
      o[(y & 7) + 8] |= (p >> 2 & 1) << b | (p >> 3 & 1) << (b + 8);
    }
  return true;
}

const uint16 *HudIt_AreaChr(const Ppu *ppu, int chr_base, const uint16 *entries, int q) {
  static uint16 o[4][16];
  const CompassLang *cl = CompassLanguage();
  if (!cl)
    return NULL;
  for (int letter = 0; letter < kCompassLetters; letter++) {
    if (cl->glyph[letter] < 0)
      continue;
    int i = 0;
    while (i < 4 && IsCompassEntry(entries[i], letter, i))
      i++;
    if (i == 4)
      return MakeCompassTiles(ppu, chr_base, letter, cl->glyph[letter], o) ? o[q] : NULL;
  }
  return NULL;
}

static uint16 *BgEntry(Ppu *ppu, int layer, int x, int y) {
  const BgLayer *l = &ppu->bgLayer[layer];
  int adr = l->tilemapAdr + (y & 31) * 32 + (x & 31);
  if ((x & 32) && l->tilemapWider)
    adr += 0x400;
  if ((y & 32) && l->tilemapHigher)
    adr += l->tilemapWider ? 0x800 : 0x400;
  return &ppu->vram[adr & 0x7fff];
}

static void CompassToLanguage(Ppu *ppu) {
  const CompassLang *cl = CompassLanguage();
  if (!cl || ppu->mode != 1 || player_is_indoors || ppu->bgLayer[0].tileAdr != ppu->bgLayer[1].tileAdr)
    return;
  int chr = ppu->bgLayer[1].tileAdr;
  struct { uint8 layer, x, y, letter; } found[4];
  int n = 0;
  for (int layer = 0; layer < 2; layer++)
    for (int y = 0; y < 64; y++)
      for (int x = 0; x < 64; x++)
        for (int letter = 0; letter < kCompassLetters && n < 4; letter++)
          if (cl->glyph[letter] >= 0 && IsCompassEntry(*BgEntry(ppu, layer, x, y), letter, 0) &&
              IsCompassEntry(*BgEntry(ppu, layer, x + 1, y), letter, 1) &&
              IsCompassEntry(*BgEntry(ppu, layer, x, y + 1), letter, 2) &&
              IsCompassEntry(*BgEntry(ppu, layer, x + 1, y + 1), letter, 3))
            found[n].layer = layer, found[n].x = x, found[n].y = y, found[n++].letter = letter;
  if (!n)
    return;
  // four tiles for each letter, among those that no entry of BG1 and BG2
  // shows, below the animated tiles (0x1c0) and the sprite graphics
  uint8 used[0x400 / 8] = { 0 };
  for (int layer = 0; layer < 2; layer++)
    for (int i = 0; i < 64 * 64; i++) {
      int t = *BgEntry(ppu, layer, i & 63, i >> 6) & 0x3ff;
      used[t >> 3] |= 1 << (t & 7);
    }
  int limit = 0x1c0, spare[4 * 4], k = 0;
  if (ppu->objTileAdr1 > chr && (ppu->objTileAdr1 - chr) / 16 < limit)
    limit = (ppu->objTileAdr1 - chr) / 16;
  for (int t = 1; t < limit && k < 4 * n; t++)
    if (!(used[t >> 3] >> (t & 7) & 1))
      spare[k++] = t;
  for (int j = 0; j < n && 4 * j + 4 <= k; j++) {
    uint16 o[4][16];
    if (!MakeCompassTiles(ppu, chr, found[j].letter, cl->glyph[found[j].letter], o))
      continue;
    for (int q = 0; q < 4; q++) {
      int adr = (chr + spare[4 * j + q] * 16) & 0x7fff;
      SaveChr(ppu, adr);
      SaveChr(ppu, (adr + 8) & 0x7fff);
      for (int i = 0; i < 16; i++)
        ppu->vram[(adr + i) & 0x7fff] = o[q][i];
      uint16 *e = BgEntry(ppu, found[j].layer, found[j].x + (q & 1), found[j].y + (q >> 1));
      SetMap(ppu, (int)(e - ppu->vram), (*e & 0x3c00) | spare[4 * j + q]);
    }
  }
}

// ---------------------------------------------------------------------------
// French and German: the words of the HUD and of the Start menu as the
// official versions draw them. The assets of those languages carry the HUD
// sheets of their version and of the US one (elements 2 and 3 of the dialogue
// font block, extracted from the translated ROM with the dialogue): while the
// PPU draws, every BG3 tile that is a US one of those sheets shows the
// translated one instead, and the map entries go to the layout of that
// version where its words take other tiles.

// Element 2: the sheets, the German extra tiles, the tables (kHudLang_*)
enum {
  kLangSheetTiles = 0x180, kLangExtraTiles = 96,
  kLangTablesOffs = (kLangSheetTiles + kLangExtraTiles) * 16, kLangTableWords = 868,
  kLangSpritesOffs = kLangTablesOffs + kLangTableWords * 2, kLangSpriteSheets = 4,
  kLangSize = kLangSpritesOffs + kLangSpriteSheets * 0x600,
};
// The 3bpp sprite sheets after the tables
static const uint8 kLangSpriteSheet[kLangSpriteSheets] = { 0, 8, 45, 97 };
static const uint16 kLangTableSize[kHudLang_Tables] = { 560, 80, 20, 90, 90, 16, 12 };
static uint16 g_lang_saved_chr[kLangSheetTiles][8];
static uint16 g_lang_saved_idx[kLangSheetTiles];
static int g_lang_saved_n, g_lang_saved_adr;

// The 2bpp tiles of the version of the dialogue language (lang, with the
// extra tiles and the tables after them) and of the US one (us), or false
static bool LangSheets(const uint8 **lang, const uint8 **us) {
  if (!HudFr_Active() && !HudDe_Active())
    return false;
  MemBlk l = FindIndexInMemblk(g_zenv.dialogue_font_blk, 2);
  MemBlk u = FindIndexInMemblk(g_zenv.dialogue_font_blk, 3);
  if (l.size != kLangSize || u.size != kLangSheetTiles * 16)
    return false;
  *lang = l.ptr, *us = u.ptr;
  return true;
}

const uint8 *HudLang_SpriteSheet(int sheet) {
  const uint8 *l, *u;
  for (int i = 0; i < kLangSpriteSheets; i++)
    if (kLangSpriteSheet[i] == sheet)
      return LangSheets(&l, &u) ? l + kLangSpritesOffs + i * 0x600 : NULL;
  return NULL;
}

bool HudLang_FrenchFloors(void) {
  return HudFr_Active() && HudLang_Official();
}

bool HudLang_Official(void) {
  const uint8 *l, *u;
  return LangSheets(&l, &u);
}

const uint16 *HudLang_Table(int table) {
  static uint16 words[kLangTableWords];
  static const uint8 *loaded;
  const uint8 *l, *u;
  if (table < 0 || table >= kHudLang_Tables || !LangSheets(&l, &u))
    return NULL;
  if (loaded != l) {
    for (int i = 0; i < kLangTableWords; i++)
      words[i] = l[kLangTablesOffs + i * 2] | l[kLangTablesOffs + i * 2 + 1] << 8;
    loaded = l;
  }
  int offs = 0;
  for (int i = 0; i < table; i++)
    offs += kLangTableSize[i];
  return words + offs;
}

// The letters A-Z of the game (0x150-0x169) keep the US tiles while the
// PPU draws: the French version has no X (its Y is in the place of the X)
static bool IsLetterTile(int t) {
  return t >= 0x150 && t < 0x16a;
}

void HudLang_Put(uint16 *dst, const uint16 *src, int n, int tile) {
  const uint8 *l, *u;
  bool ok = LangSheets(&l, &u);
  for (int i = 0; i < n; i++) {
    uint16 e = src[i];
    int t = e & 0x3ff;
    const uint8 *p = NULL;
    if (ok && t >= 0x200 && t < 0x200 + kLangExtraTiles)
      p = l + (kLangSheetTiles + t - 0x200) * 16;
    else if (ok && IsLetterTile(t) && memcmp(l + t * 16, u + t * 16, 16))
      p = l + t * 16;  // a letter of the official version in another place
    if (p) {
      uint16 *v = &g_zenv.vram[(0x7000 + (tile + i) * 8) & 0x7fff];
      for (int y = 0; y < 8; y++)
        v[y] = p[y * 2] | p[y * 2 + 1] << 8;
      e = (e & ~0x3ff) | (tile + i);
    }
    dst[i] = e;
  }
}

bool HudLang_DrawModItemName(uint16 *dst, int item, int btn_index) {
  int bottle = 0;
  if (item >= kHudItem_Bottle1 && item <= kHudItem_Bottle4)
    bottle = link_bottle_info[item - kHudItem_Bottle1];
  else if (item == kHudItem_BottleOld && !Hud_ExtendedInventory() &&
           link_item_bottle_index >= 1 && link_item_bottle_index <= 4)
    bottle = link_bottle_info[link_item_bottle_index - 1];
  // the gold potion takes the layout of the potions of the official version
  // (POTION / ROUGE, LEBENS- / ELIXIER): its first or second line changes
  const char *top, *bottom;
  if (bottle == 9)
    top = HudDe_Active() ? "GOLD" : NULL, bottom = HudDe_Active() ? NULL : "   DOREE";
  else if (item == 0 && btn_index)
    top = HudDe_Active() ? "NICHT" : "NON", bottom = HudDe_Active() ? "  BELEGT" : " ASSIGNE";
  else
    return false;
  uint16 row[16];
  const uint16 *potion = HudLang_Table(kHudLang_Items);
  if (!potion)
    return false;
  memcpy(row, potion + 320 + 2 * 16, sizeof(row));  // the red potion
  if (bottle != 9)
    for (int i = 0; i < 16; i++)
      row[i] = kTileAttr | 0xf5;
  if (top) {
    int n = (int)strlen(top);
    // German: the hyphen of LEBENS- after GOLD
    uint16 hyphen = row[6];
    for (int i = 0; i < 8; i++)
      row[i] = kTileAttr | 0xf5;
    for (int i = 0; i < n; i++)
      row[i] = kTileAttr | (0x150 + top[i] - 'A');
    if (bottle == 9)
      row[n] = hyphen;
  }
  if (bottom)
    for (int i = 0; i < 8; i++)
      row[8 + i] = kTileAttr | (bottom[i] == ' ' || !bottom[i] ? 0xf5 : 0x150 + bottom[i] - 'A');
  HudLang_Put(dst, row, 8, kTileItemName);
  HudLang_Put(dst + 32, row + 8, 8, kTileItemName + 8);
  return true;
}

static void LangSheetsSwap(Ppu *ppu) {
  g_lang_saved_n = 0;
  const uint8 *lang, *us;
  if (!LangSheets(&lang, &us))
    return;
  int base = ppu->bgLayer[2].tileAdr;
  if (base + kLangSheetTiles * 8 > 0x8000)
    return;
  g_lang_saved_adr = base;
  for (int t = 0; t < kLangSheetTiles; t++) {
    const uint8 *u = us + t * 16, *l = lang + t * 16;
    if (!memcmp(u, l, 16) || IsLetterTile(t))
      continue;
    uint16 *v = &ppu->vram[base + t * 8];
    int y = 0;
    while (y < 8 && v[y] == (u[y * 2] | u[y * 2 + 1] << 8))
      y++;
    if (y < 8)
      continue;
    memcpy(g_lang_saved_chr[g_lang_saved_n], v, 16);
    g_lang_saved_idx[g_lang_saved_n++] = t;
    for (y = 0; y < 8; y++)
      v[y] = l[y * 2] | l[y * 2 + 1] << 8;
  }
}

static void LangSheetsRestore(Ppu *ppu) {
  while (g_lang_saved_n > 0) {
    g_lang_saved_n--;
    memcpy(&ppu->vram[g_lang_saved_adr + g_lang_saved_idx[g_lang_saved_n] * 8], g_lang_saved_chr[g_lang_saved_n], 16);
  }
}

// The life label of the official version (VIES, ENERGIE) where the HUD in
// VRAM has the US one (map entries put back by HudLang_AfterRender)
static uint16 g_lang_map[12], g_lang_map_adr[12];
static int g_lang_map_n;
static void LifeLabelToLanguage(Ppu *ppu) {
  static const uint16 kUsLife[6] = { 0x288b, 0x288f, 0x24ab, 0x24ac, 0x688f, 0x688b };
  const uint16 *row = HudLang_Table(kHudLang_LifeRow);
  if (!row || ppu->mode != 1)
    return;
  for (int a = 0; a + 12 <= 32 * 4; a++) {
    int i = 0;
    while (i < 6 && *Bg3Map(ppu, a + i) == kUsLife[i])
      i++;
    if (i == 6) {
      // the US row has the label from its third tile
      for (int k = 0; k < 12; k++)
        if (a - 2 + k >= 0 && g_lang_map_n < 12) {
          int adr = (ppu->bgLayer[2].tilemapAdr + a - 2 + k) & 0x7fff;
          g_lang_map_adr[g_lang_map_n] = adr;
          g_lang_map[g_lang_map_n++] = ppu->vram[adr];
          ppu->vram[adr] = row[k];
        }
      return;
    }
  }
}

static void LevelToLanguage(Ppu *ppu);

void HudIt_BeforeRender(Ppu *ppu) {
  g_it_saved_chr_n = g_it_saved_map_n = 0;
  g_map_oam_changed = false;
  ScreensIt_BeforeRender(ppu);
  CompassToLanguage(ppu);  // every language
  LevelToLanguage(ppu);
  // after the modern HUD has hidden the classic one (it hides the US tiles)
  LifeLabelToLanguage(ppu);
  if (!HudIt_MenuActive() || ppu->mode != 1)
    return;
  int tileadr = ppu->bgLayer[2].tileAdr;
  int life = (tileadr + 0xab * 8) & 0x7fff;
  if (life + 16 <= 0x8000 && !memcmp(&ppu->vram[life], kLifeTiles, sizeof(kLifeTiles))) {
    SaveChr(ppu, life);
    SaveChr(ppu, life + 8);
    MakeVitaTiles(&ppu->vram[life]);
  }
  if (main_module_index == 14 && submodule_index == 3) {
    BannerToMappa(ppu);
    LevelToLivello(ppu);
    FloorLabelsToItalian(ppu);
  }
  FloorIndicatorToItalian(ppu);
}

// French and German: LEVEL of the dungeon map in their words (their
// official versions keep the English word)
static void LevelToLanguage(Ppu *ppu) {
  if ((HudFr_Active() || HudDe_Active()) && ppu->mode == 1 && main_module_index == 14 && submodule_index == 3)
    LevelToLivello(ppu);
}

void HudIt_AfterRender(Ppu *ppu) {
  if (g_map_oam_changed) {
    memcpy(ppu->oam, g_map_saved_oam, sizeof(g_map_saved_oam));
    g_map_oam_changed = false;
  }
  ScreensIt_AfterRender(ppu);
  while (g_it_saved_map_n > 0) {
    g_it_saved_map_n--;
    ppu->vram[g_it_saved_map_adr[g_it_saved_map_n]] = g_it_saved_map[g_it_saved_map_n];
  }
  while (g_it_saved_chr_n > 0) {
    g_it_saved_chr_n--;
    memcpy(&ppu->vram[g_it_saved_chr_adr[g_it_saved_chr_n]], g_it_saved_chr[g_it_saved_chr_n], 8 * sizeof(uint16));
  }
}

void HudLang_BeforeRender(Ppu *ppu) {
  g_lang_map_n = 0;
  LangSheetsSwap(ppu);
}

void HudLang_AfterRender(Ppu *ppu) {
  while (g_lang_map_n > 0) {
    g_lang_map_n--;
    ppu->vram[g_lang_map_adr[g_lang_map_n]] = g_lang_map[g_lang_map_n];
  }
  LangSheetsRestore(ppu);
}
