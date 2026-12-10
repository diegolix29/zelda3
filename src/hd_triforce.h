// Sharp Triforce (SharpTriforce): the Triforce (intro, Triforce room,
// credits) and the crystal of the maidens are drawn again as real geometry at
// the resolution of the window, over the shader, instead of the 64x64 picture
// the game's polyhedron engine draws (poly.c). Without SharpTriforce the
// game's picture stays, kept out of the shader
#pragma once
#include "types.h"

struct Ppu;

// Set by a renderer that draws the overlay (opengl.c): without it the game's
// picture stays
extern bool g_hdtri_output;

// Around the PPU drawing of the frame (zelda_rtl.c ZeldaDrawPpuFrame): the
// game's polyhedron sprites are marked, left out of the frame and measured
// (where they show, what covers them, their colours)
void HdTri_BeforeRender(struct Ppu *ppu, int frame_w, int frame_h);
void HdTri_AfterRender(struct Ppu *ppu);

// The overlay for a frame of fw x fh pixels, scale pixels per frame pixel:
// premultiplied BGRA pixels of (rw * scale) x (rh * scale) for the frame
// rectangle rx, ry, rw, rh, or NULL when there is nothing to draw
const uint32 *HdTri_Overlay(int fw, int fh, int scale, int *rx, int *ry, int *rw, int *rh);

// Around HdMenu_Draw (main.c), which draws texts, HUD and menus over the
// frame: the Triforce stays under what it draws
void HdTri_BeforeMenu(const uint8 *pixels, int pitch);
void HdTri_AfterMenu(const uint8 *pixels, int pitch);

// Inside HdMenu_Draw, around the darkening and blur of the game under the
// options menu and the dimmed pause: what was drawn before it covers the
// Triforce as usual, the Triforce is darkened (keep: colour kept) and blurred
// (blur: 0-1) with the game, and what is drawn after it covers it blurred
void HdTri_MenuDimBegin(const uint8 *pixels, int pitch);
void HdTri_MenuDimEnd(const uint8 *pixels, int pitch, float keep, float blur);
// The options menu drew an opaque n x n square at x, y of the frame (after
// HdTri_MenuDimEnd): the Triforce is under it
void HdTri_MenuCover(int x, int y, int n);
