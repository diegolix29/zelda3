#ifndef ZELDA3_HD_3D_H_
#define ZELDA3_HD_3D_H_
// 3D view: tilted (and optionally curved) world. See hd_3d.c.
#include "types.h"

typedef struct Ppu Ppu;

enum {
  kHd3d_NumLevels = 6,   // tilt: 0 = off, then 20, 35, 50, 65, 75 degrees
  kHd3d_NumCurves = 4,   // world curve: off, light, medium, strong
  kHd3d_NumDists = 3,    // sprite draw distance: screen, 2x, 3x
  kHd3d_NumCams = 2,     // camera: classic (fixed, looking north), third person
};
enum { kHd3d_CamClassic, kHd3d_CamThird };

extern int g_view3d, g_view3d_curve, g_view3d_dist, g_view3d_walls, g_view3d_cam, g_view3d_debug;

// Debug trace (View3DDebug): while the 3D view is drawn, a line a second with
// Link, the tilesets and the live sprites, and a sprite + room/area dump
// (keys 6 and 8) after each scene change and when a new sprite type shows
// up. Everything also goes to zelda3_3d_dumps.log
void Hd3d_SetDebug(int on, const char *why);

// Camera mode. Third person: behind Link, the right stick turns it around him
// (X) and raises/lowers it (Y); the d-pad and left stick then walk relative
// to the camera (Hd3d_RotateInput), and Hd3d_Recenter puts it back behind him
void Hd3d_SetCamera(int cam, const char *why);
void Hd3d_ToggleCamera(void);
const char *Hd3d_CameraName(int cam);
bool Hd3d_Active(void);        // the 3D view was drawn last frame
bool Hd3d_ThirdPerson(void);   // third person and the 3D view was drawn last frame
// The ground point each pixel of the last 3D picture shows, in 2D frame pixels
// (u, v float pairs, width x height; u or v below -1e5 = sky). NULL when the
// last picture was not drawn in 3D. The shader lays its cloud shadows on it
const float *Hd3d_ShaderGroundUv(int *width, int *height);
void Hd3d_RightStick(int axis_y, int value);
void Hd3d_Recenter(void);
// Joypad bits (up 0x10, down 0x20, left 0x40, right 0x80) turned by the camera
int Hd3d_RotateInput(int inputs);
// Left stick position (SDL axis values), for walking at any angle
void Hd3d_LeftStick(int x, int y);
// Third person free walk: lays `speed` (1/16 pixel a frame) along the exact
// direction of the stick under the camera and writes link_actual_vel_x/y.
// False (nothing changed) when the game is steering Link its own way
bool Hd3d_FreeMoveVel(int speed);
// Link's facing (0 up, 2 down, 4 left, 6 right) as the camera sees it, for
// drawing him: in third person walking away from the camera shows his back
int Hd3d_ViewFacing(int facing);
// The same for enemies' directions (0 right, 1 left, 2 down, 3 up), for the
// sprites whose drawing uses it (guards: Guard_HandleAllAnimation)
int Hd3d_ViewDir(int dir);
// The same for the townsfolk that count 0 up, 1 down, 2 left, 3 right
int Hd3d_ViewDirNpc(int dir);
// Link's items and the follower (ancilla_dir, tagalong: 0 up, 1 down,
// 2 left, 3 right): same order as the townsfolk
static inline int Hd3d_ViewDirUdlr(int dir) { return Hd3d_ViewDirNpc(dir); }
// Eight directions, 0 up and clockwise (Gibdo): as the camera sees them
int Hd3d_ViewDir8(int dir);
// Sprites drawn only facing right or left (0 right, 1 left): the side the
// camera sees them face
int Hd3d_ViewSide(int dir);

// Indoor walls raised in 3D (0 = flat, 1 = on)
void Hd3d_SetWalls(int on, const char *why);
void Hd3d_ToggleWalls(void);

void Hd3d_SetDrawDistance(int dist, const char *why);
void Hd3d_CycleDrawDistance(void);
const char *Hd3d_DrawDistanceName(int dist);
// Sprite draw distance: true when enemies beyond the view should still be
// drawn, with the extra margins (pixels) left/right, above and below the view
bool Hd3d_FarSprites(int *margin_x, int *margin_top, int *margin_bottom);
// Pieces of far enemies, kept out of the real OAM (sprite.c, Sprite_Main):
// position relative to the game camera, OAM word 1 (tile + flags), big size
void Hd3d_FarPiecesClear(void);
void Hd3d_FarPiece(int slot, int x, int y, uint16 char_flags, int big);

void Hd3d_Init(void);
void Hd3d_SetLevel(int level, const char *why);
void Hd3d_CycleLevel(void);
const char *Hd3d_LevelName(int level);
void Hd3d_SetCurve(int curve, const char *why);
void Hd3d_CycleCurve(void);
const char *Hd3d_CurveName(int curve);

// Called from ZeldaDrawPpuFrame. BeginFrame returns true when this frame is
// drawn in 3D; then CaptureLine runs after every ppu_runLine, AfterLines once
// after the scanline loop, and EndFrame at the very end (after the HD effects).
bool Hd3d_BeginFrame(Ppu *ppu, int width, int height);
void Hd3d_CaptureLine(Ppu *ppu, int line);
void Hd3d_AfterLines(Ppu *ppu);
void Hd3d_EndFrame(uint8 *pixels, int pitch, int width, int height);

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 1, 2)))   // the compiler checks the arguments
#endif
void Hd3d_Log(const char *fmt, ...);
// Writes every sprite piece and group of the next 3D frame to the log (key 6)
void Hd3d_RequestDump(void);
// Writes the current room's objects and wall classes to the log (key 8)
void Hd3d_RequestRoomDump(void);

// Room building (dungeon.c, Dungeon_LoadRoom): which room object drew each
// tile, so walls, furniture, pots... each get their own height
enum {
  kHd3d_ObjSubtype1 = 0x000,   // + object id 0x00-0xf7
  kHd3d_ObjSubtype3 = 0x100,   // + id 0x00-0x7f
  kHd3d_ObjSubtype2 = 0x200,   // + id 0x00-0x3f
  kHd3d_ObjDoor = 0x300,       // + door type
  kHd3d_ObjPushBlock = 0x400,
  kHd3d_ObjTorch = 0x401,
};
void Hd3d_RoomBuildBegin(int room);
void Hd3d_RoomPass(int pass);
// the follower's OAM entries, world position and level (tagalong.c)
void Hd3d_Follower(int oam_first, int n, int x, int y, bool lower);
void Hd3d_SpritesFrame(void);   // sprite.c, each game frame
void Hd3d_ObjBegin(void);
void Hd3d_ObjEnd(int code, int x, int y);
void Hd3d_RoomBuildEnd(void);

#endif  // ZELDA3_HD_3D_H_
