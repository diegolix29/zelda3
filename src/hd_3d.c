// 3D view: the world tilted in perspective, optionally curved like a small
// planet, with characters standing up as flat cutouts.
//
// How a 3D frame is made (all in software, so it works with every output
// method and shader):
// - the PPU draws the frame WITHOUT sprites and BG3 (skipLayers). That is the
//   ground, and every HD effect (water, light, shadows, continuous world)
//   still runs on it as usual;
// - after each scanline the same line is drawn again with everything into a
//   side buffer (ppu_redrawLine), remembering which OAM entry owns each sprite
//   pixel (ppu->objOwnerLine);
// - at the end of the frame every screen pixel casts a ray from the camera.
//   It hits a flat ground, or a big sphere when the world curve is on (rays
//   that miss the sphere are sky: a round horizon). Where it lands inside the
//   SNES screen it takes the PPU ground; beyond it, outdoors it reads the area
//   pictures of the continuous world (hd_world.c), indoors the room tiles in
//   video memory;
// - sprites are grouped by owner (Link, each enemy, each item) and stood up at
//   their feet, scaled with distance; BG3 (HUD, dialogue boxes) is put back
//   flat on the screen.
//
// Nothing has height yet: walls, cliffs and trees are still painted on the
// ground.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>
#include <SDL.h>
#include "hd_3d.h"
#include "hd_world.h"
#include "hd_fx.h"
#include "hd_light.h"
#include "zelda_rtl.h"
#include "snes/ppu.h"
#include "variables.h"
#include "config.h"
#include "dungeon.h"
#include "features.h"
#include "overworld.h"

// same as in snes/ppu.c: the smooth camera offset applies to BG1 and BG2
#define BG_BIAS_X(ppu, layer) ((layer) < 2 ? (ppu)->bgBiasX : 0)
#define BG_BIAS_Y(ppu, layer) ((layer) < 2 ? (ppu)->bgBiasY : 0)

extern uint8 g_link_oam_mask[128];      // player_oam.c
extern uint8 g_sprite_oam_owner[128];   // sprite.c
extern uint8 g_ancilla_oam_type[128];   // ancilla.c: type of the ancilla that drew each entry, 0 = none

int g_view3d;
int g_view3d_curve;
int g_view3d_dist;
int g_view3d_walls;
int g_view3d_cam;
int g_view3d_debug;

static const char *const kDistNames[kHd3d_NumDists] = { "Screen", "2x", "3x" };
static const char *const kCamNames[kHd3d_NumCams] = { "Classic", "Third person" };

static const float kLevelDegrees[kHd3d_NumLevels] = { 0.0f, 20.0f, 35.0f, 50.0f, 65.0f, 75.0f };
static const char *const kLevelNames[kHd3d_NumLevels] = { "Off", "20", "35", "50", "65", "75" };
// sphere radius in SNES pixels per curve level (0 = flat)
static const float kCurveRadius[kHd3d_NumCurves] = { 0.0f, 3000.0f, 1600.0f, 900.0f };
static const char *const kCurveNames[kHd3d_NumCurves] = { "Off", "Light", "Medium", "Strong" };

// Distance of the camera from the ground, in SNES pixels. Also the focal
// length, so with no tilt the picture is exactly the 2D one.
static const float kCamDist = 320.0f;
// Distance fog: starts at kFogStart, all sky at kFogEnd (camera distance).
// They follow the draw distance (SetFogRange, each frame): with 2x/3x the far
// sprites and the bigger 3D window stood past a fixed 1100 and were cut off
static float kFogStart = 450.0f, kFogEnd = 1100.0f;
static uint32 g_fog_px;   // the fog's color this frame (sprites fade to it too)
static void SetFogRange(int dist) {
  static const float kStart[] = { 450.0f, 700.0f, 900.0f }, kEnd[] = { 1100.0f, 1700.0f, 2200.0f };
  int d = dist < 0 ? 0 : dist > 2 ? 2 : dist;
  kFogStart = kStart[d], kFogEnd = kEnd[d];
}

// Third person camera: distance from its aim point, how far ahead of Link
// and how high it aims (pixels), pitch range (degrees from straight down)
// and how fast the right stick turns it
static const float kThirdDist = 150.0f, kThirdAhead = 20.0f, kThirdAimZ = 14.0f;
static const float kThirdPitchMin = 35.0f, kThirdPitchMax = 80.0f, kThirdPitchDefault = 62.0f;
static const float kThirdYawSpeed = 2.6f;      // radians a second at full stick
static const float kThirdPitchSpeed = 55.0f;   // degrees a second at full stick
static const int kStickDeadzone = 8000;
static float g_yaw;              // third person: look direction, 0 = north, + = clockwise
static float g_yaw_target;
static bool g_recenter;          // easing g_yaw toward g_yaw_target (behind Link)
static float g_pitch3 = 62.0f;
static int g_stick_x, g_stick_y; // right stick
static uint32 g_cam_ticks;

// Third person free walk (as in FreeMove.lua): the left stick or d-pad,
// turned by the camera's yaw, is a direction at any angle. The game still
// gets the nearest d-pad bits (so its collision, ledges and pushing all
// work), and Hd3d_FreeMoveVel then lays Link's speed along the exact angle.
// Within kFreeSnap of a straight line the walk stays straight, which keeps
// doorways and corridors easy to line up with.
static const float kFreeSnap = 0.14f;   // sin(8 degrees)
static const int kLeftDeadzone = 10000; // as the stick-to-d-pad code in main.c
static int g_lstick_x, g_lstick_y;      // left stick
static bool g_free_on;                  // a free walk direction this frame
static float g_free_dx, g_free_dy;      // its world direction (x east, y south)
static float g_carry_x, g_carry_y;      // rounding left over, in 1/16 pixel
static bool g_heading_ok;               // g_heading is what Link's sprite shows
static float g_heading;                 // last travel direction (yaw: 0 north, + clockwise)
static uint8 g_heading_facing;          // the facing Hd3d_FreeMoveVel gave Link with it

// 9 = overworld, 11 = special overworld (Master Sword grove, Zora's
// waterfall, areas 0x80 and up)
static bool IsOverworldModule(int mod) {
  return mod == 9 || mod == 11;
}

// walking around (no menu, no transition): indoors or out
static bool IsWalkingModule(int mod) {
  return mod == 7 || IsOverworldModule(mod);
}

static FILE *g_log;
// dumps (keys 6 and 8) also go to zelda3_3d_dumps.log, which is only appended
// to: zelda3_3d.log keeps two runs, and dumps taken before a restart were lost
static FILE *g_dump_log;
static bool g_log_keep;
static float g_angle;            // current tilt in degrees (eases toward the target)
static float g_radius_inv;       // current 1 / sphere radius (eases too)
static bool g_active_last;
static bool g_weather;           // this frame: weather layer kept out of the ground, added flat at the end
static bool g_weather_last;
static int g_last_reason = -1;
static int g_last_source = -1;

// frame buffers (size of the frame being drawn)
static int g_w, g_h;
static uint32 *g_side;           // full frame, sprites and BG3 included
static uint8 *g_owner;           // OAM index per pixel of g_side, 0xff = no sprite
static uint32 *g_floor;          // copy of the ground before re-projection
static uint8 *g_group_map;       // sprite group + 1 per pixel, 0 = none
static float *g_depth;           // camera depth per screen pixel (indoor walls)
static uint32 *g_uv;             // 2D frame pixel shown at each screen pixel (weather layer), kUvNone = sky
#define kUvNone 0x80008000u
// what each screen pixel shows, for the HD effects that ran on the 2D frame
// (light, forest fog): those only reached the ground inside the SNES screen
enum { kKind_Sky, kKind_Frame, kKind_Outside, kKind_Sprite };
static uint8 *g_kind;
// The ground point each screen pixel shows, in 2D frame pixels (u, v pairs,
// not rounded), for the shader: its cloud shadows are laid on the world, and
// in 3D a screen pixel is not a world pixel. kWuvNone = sky
static float *g_wuv;
static bool g_wuv_ready;
#define kWuvNone -1.0e6f
#define PackUv(u, v) ((uint32)(uint16)(int16)(u) | (uint32)(uint16)(int16)(v) << 16)

// stats for the log
static uint64 g_stat_ticks;
static int g_stat_frames, g_stat_groups, g_stat_max_groups;
static int g_stat_outside, g_stat_missing;

static SDL_SpinLock g_log_lock;   // the window build logs from its own thread

void Hd3d_Log(const char *fmt, ...) {
  if (!g_log)
    return;
  SDL_AtomicLock(&g_log_lock);
  fprintf(g_log, "[%8.3f] ", SDL_GetTicks() / 1000.0);
  va_list va;
  va_start(va, fmt);
  vfprintf(g_log, fmt, va);
  va_end(va);
  fputc('\n', g_log);
  fflush(g_log);
  if (g_log_keep) {
    if (!g_dump_log)
      g_dump_log = fopen("zelda3_3d_dumps.log", "a");
    if (g_dump_log) {
      va_start(va, fmt);
      vfprintf(g_dump_log, fmt, va);
      va_end(va);
      fputc('\n', g_dump_log);
      fflush(g_dump_log);
    }
  }
  SDL_AtomicUnlock(&g_log_lock);
}

static float RadiusInv(int curve) {
  float r = kCurveRadius[(unsigned)curve % kHd3d_NumCurves];
  return r > 0 ? 1.0f / r : 0.0f;
}

void Hd3d_Init(void) {
  if (!g_log) {
    // keep the previous run's log: a dump taken before restarting the game
    // is not lost
    remove("zelda3_3d.prev.log");
    rename("zelda3_3d.log", "zelda3_3d.prev.log");
    g_log = fopen("zelda3_3d.log", "w");
  }
  g_view3d = g_config.view3d % kHd3d_NumLevels;
  g_view3d_curve = g_config.view3d_curve % kHd3d_NumCurves;
  g_view3d_dist = g_config.view3d_dist % kHd3d_NumDists;
  g_view3d_walls = g_config.view3d_walls & 1;
  g_view3d_cam = g_config.view3d_cam % kHd3d_NumCams;
  g_view3d_debug = g_config.view3d_debug & 1;
  g_angle = kLevelDegrees[g_view3d];
  g_radius_inv = RadiusInv(g_view3d_curve);
  g_pitch3 = kThirdPitchDefault;
  Hd3d_Log("3D view init: View3D=%d (%s deg), View3DCurve=%d (%s), View3DDrawDistance=%d (%s), View3DWalls=%d, "
           "View3DCamera=%d (%s), NewRenderer=%d, OutputMethod=%d, ExtendedAspectRatio=%d, ContinuousWorld=%d, shader='%s'",
           g_view3d, kLevelNames[g_view3d], g_view3d_curve, kCurveNames[g_view3d_curve],
           g_view3d_dist, kDistNames[g_view3d_dist], g_view3d_walls, g_view3d_cam, kCamNames[g_view3d_cam],
           g_config.new_renderer, g_config.output_method, g_config.extended_aspect_ratio,
           (g_config.features0 & kFeatures0_ContinuousWorld) != 0, g_config.shader ? g_config.shader : "");
  if (g_view3d_debug)
    Hd3d_Log("debug trace on (View3DDebug = 1)");
  if (!g_config.new_renderer)
    Hd3d_Log("WARNING: NewRenderer is off, the 3D view needs it (zelda3.ini [Graphics] NewRenderer = 1)");
  if (!(g_config.features0 & kFeatures0_ContinuousWorld))
    Hd3d_Log("NOTE: ContinuousWorld is off: outdoors the ground past the screen comes from video memory and may show stale tiles");
}

const char *Hd3d_LevelName(int level) {
  return kLevelNames[(unsigned)level % kHd3d_NumLevels];
}

const char *Hd3d_CurveName(int curve) {
  return kCurveNames[(unsigned)curve % kHd3d_NumCurves];
}

void Hd3d_SetLevel(int level, const char *why) {
  level = (unsigned)level % kHd3d_NumLevels;
  if (level != g_view3d)
    Hd3d_Log("tilt -> %s deg (%s)", kLevelNames[level], why);
  g_view3d = level;
  g_config.view3d = (uint8)level;
}

void Hd3d_CycleLevel(void) {
  Hd3d_SetLevel(g_view3d + 1, "hotkey");
}

void Hd3d_SetCurve(int curve, const char *why) {
  curve = (unsigned)curve % kHd3d_NumCurves;
  if (curve != g_view3d_curve)
    Hd3d_Log("curve -> %s (%s)", kCurveNames[curve], why);
  g_view3d_curve = curve;
  g_config.view3d_curve = (uint8)curve;
}

void Hd3d_CycleCurve(void) {
  Hd3d_SetCurve(g_view3d_curve + 1, "hotkey");
}

const char *Hd3d_DrawDistanceName(int dist) {
  return kDistNames[(unsigned)dist % kHd3d_NumDists];
}

void Hd3d_SetDrawDistance(int dist, const char *why) {
  dist = (unsigned)dist % kHd3d_NumDists;
  if (dist != g_view3d_dist)
    Hd3d_Log("sprite draw distance -> %s (%s)", kDistNames[dist], why);
  g_view3d_dist = dist;
  g_config.view3d_dist = (uint8)dist;
}

void Hd3d_CycleDrawDistance(void) {
  Hd3d_SetDrawDistance(g_view3d_dist + 1, "hotkey");
}

void Hd3d_SetWalls(int on, const char *why) {
  on &= 1;
  if (on != g_view3d_walls)
    Hd3d_Log("3D world -> %s (%s)", on ? "on" : "off", why);
  g_view3d_walls = on;
  g_config.view3d_walls = (uint8)on;
}

static bool g_dbg_restart;   // the trace was just turned on: log the scene again

void Hd3d_SetDebug(int on, const char *why) {
  on &= 1;
  if (on != g_view3d_debug)
    Hd3d_Log("debug trace -> %s (%s)", on ? "on" : "off", why);
  if (on && !g_view3d_debug)
    g_dbg_restart = true;
  g_view3d_debug = on;
  g_config.view3d_debug = (uint8)on;
}

void Hd3d_ToggleWalls(void) {
  Hd3d_SetWalls(!g_view3d_walls, "hotkey");
}

const char *Hd3d_CameraName(int cam) {
  return kCamNames[(unsigned)cam % kHd3d_NumCams];
}

// Link's facing (0 up, 2 down, 4 left, 6 right) -> yaw that looks the same way
static float FacingYaw(void) {
  static const float kYaw[4] = { 0.0f, 3.14159265f, -1.5707963f, 1.5707963f };
  return kYaw[(link_direction_facing >> 1) & 3];
}

void Hd3d_SetCamera(int cam, const char *why) {
  cam = (unsigned)cam % kHd3d_NumCams;
  if (cam != g_view3d_cam)
    Hd3d_Log("camera -> %s (%s)", kCamNames[cam], why);
  if (cam == kHd3d_CamThird && g_view3d_cam != kHd3d_CamThird) {
    // start behind Link, at the default pitch
    g_yaw = g_yaw_target = FacingYaw();
    g_recenter = false;
    g_pitch3 = kThirdPitchDefault;
    if (g_view3d == 0)
      Hd3d_SetLevel(3, "third person camera needs the 3D view");
  }
  g_view3d_cam = cam;
  g_config.view3d_cam = (uint8)cam;
}

void Hd3d_ToggleCamera(void) {
  Hd3d_SetCamera(g_view3d_cam + 1, "hotkey");
}

bool Hd3d_Active(void) {
  return g_active_last;
}

const float *Hd3d_ShaderGroundUv(int *width, int *height) {
  if (!g_active_last || !g_wuv_ready)
    return NULL;
  *width = g_w, *height = g_h;
  return g_wuv;
}

bool Hd3d_ThirdPerson(void) {
  return g_active_last && g_view3d_cam == kHd3d_CamThird;
}

void Hd3d_RightStick(int axis_y, int value) {
  *(axis_y ? &g_stick_y : &g_stick_x) = value;
}

void Hd3d_Recenter(void) {
  if (g_view3d_cam != kHd3d_CamThird)
    return;
  g_yaw_target = FacingYaw();
  g_recenter = true;
}

static float WrapAngle(float a) {
  while (a > 3.14159265f) a -= 6.2831853f;
  while (a < -3.14159265f) a += 6.2831853f;
  return a;
}

// one stick axis past the deadzone -> -1..1
static float StickAmount(int v) {
  if (v > -kStickDeadzone && v < kStickDeadzone)
    return 0.0f;
  float f = (v > 0 ? v - kStickDeadzone : v + kStickDeadzone) / (32767.0f - kStickDeadzone);
  return f > 1.0f ? 1.0f : f < -1.0f ? -1.0f : f;
}

// right stick: X turns the camera around Link, Y raises and lowers it
static void UpdateThirdCamera(void) {
  uint32 now = SDL_GetTicks();
  float dt = g_cam_ticks ? (now - g_cam_ticks) * 0.001f : 0.0f;
  g_cam_ticks = now;
  if (dt > 0.1f) dt = 0.1f;
  float sx = StickAmount(g_stick_x), sy = StickAmount(g_stick_y);
  if (sx != 0.0f) {
    g_yaw = WrapAngle(g_yaw + sx * kThirdYawSpeed * dt);
    g_recenter = false;
  } else if (g_recenter) {
    float d = WrapAngle(g_yaw_target - g_yaw);
    g_yaw = WrapAngle(g_yaw + d * 0.2f);
    if (fabsf(d) < 0.01f)
      g_yaw = g_yaw_target, g_recenter = false;
  }
  // stick up = the camera goes down toward the horizon (looks further ahead)
  g_pitch3 -= sy * kThirdPitchSpeed * dt;
  if (g_pitch3 < kThirdPitchMin) g_pitch3 = kThirdPitchMin;
  if (g_pitch3 > kThirdPitchMax) g_pitch3 = kThirdPitchMax;
}

// A world direction (yaw: 0 north, + clockwise) as the camera sees it, as a
// facing (0 up, 2 down, 4 left, 6 right): 0 = walking away from the camera
// (his back), 2 = toward it (his front), 4 / 6 = across it (his side)
static int ViewFacingOfYaw(float dir) {
  // world direction minus the camera's, in quarter turns: 0 away from the
  // camera, 1 to its right, 2 toward it, 3 to its left
  float rel = WrapAngle(dir - g_yaw);
  static const uint8 kQuarterToFacing[4] = { 0, 6, 2, 4 };
  return kQuarterToFacing[(int)floorf(rel * (2.0f / 3.14159265f) + 0.5f) & 3];
}

static const float kFacingYaw[4] = { 0.0f, 3.14159265f, -1.5707963f, 1.5707963f };

int Hd3d_ViewFacing(int facing) {
  if (!Hd3d_ThirdPerson() || !IsWalkingModule(main_module_index))
    return facing;
  // Link only: the free walk's own direction while the facing is still the
  // one it set (a sword swing or a push turns Link the game's way again)
  float dir = kFacingYaw[(facing >> 1) & 3];
  if (g_heading_ok && facing == g_heading_facing)
    dir = g_heading;
  return ViewFacingOfYaw(dir);
}

int Hd3d_ViewDir(int dir) {
  // a sprite keeps its own direction (the way it walks or looks); the camera
  // only decides which side of it shows. Directions 0 right, 1 left, 2 down,
  // 3 up; anything else is not a plain direction and stays as it is
  if (dir < 0 || dir > 3 || !Hd3d_ThirdPerson() || !IsWalkingModule(main_module_index))
    return dir;
  static const uint8 kDirToFacing[4] = { 6, 4, 2, 0 };
  int f = ViewFacingOfYaw(kFacingYaw[kDirToFacing[dir] >> 1]);
  static const uint8 kFacingToDir[4] = { 3, 2, 1, 0 };   // up, down, left, right
  return kFacingToDir[(f >> 1) & 3];
}

int Hd3d_ViewSide(int dir) {
  // sprites drawn only facing right or left (0 east, 1 west): which side of
  // the screen their way points to. Walking almost straight to or from the
  // camera keeps the game's own side
  if (dir < 0 || dir > 1 || !Hd3d_ThirdPerson() || !IsWalkingModule(main_module_index))
    return dir;
  float sx = sinf(WrapAngle((dir ? -1.5707963f : 1.5707963f) - g_yaw));
  if (fabsf(sx) < 0.2f)
    return dir;
  return sx > 0 ? 0 : 1;
}

int Hd3d_ViewDir8(int dir) {
  if (dir < 0 || dir > 7 || !Hd3d_ThirdPerson() || !IsWalkingModule(main_module_index))
    return dir;
  float rel = WrapAngle(dir * 0.78539816f - g_yaw);
  return (int)floorf(rel * (4.0f / 3.14159265f) + 0.5f) & 7;
}

int Hd3d_ViewDirNpc(int dir) {
  // the townsfolk's order (0 up, 1 down, 2 left, 3 right) is the other one
  // turned around: dir ^ 3 on the way in and out
  if (dir < 0 || dir > 3)
    return dir;
  return Hd3d_ViewDir(dir ^ 3) ^ 3;
}

void Hd3d_LeftStick(int x, int y) {
  g_lstick_x = x, g_lstick_y = y;
}

int Hd3d_RotateInput(int inputs) {
  g_free_on = false;
  // only while walking around: menus and the map keep the plain d-pad
  if (!Hd3d_ThirdPerson() || !IsWalkingModule(main_module_index)) {
    g_heading_ok = false;
    return inputs;
  }
  int dirs = inputs & 0xf0;
  if (!dirs) {
    g_carry_x = g_carry_y = 0.0f;
    return inputs;
  }
  // the direction as seen on the screen: the left stick's own angle when it
  // is pushed, else the d-pad / keyboard
  float side, fwd;
  int sx = g_lstick_x, sy = g_lstick_y;
  if (sx * sx + sy * sy >= kLeftDeadzone * kLeftDeadzone) {
    side = (float)sx, fwd = (float)-sy;
  } else {
    side = (float)(((dirs >> 7) & 1) - ((dirs >> 6) & 1));   // right - left
    fwd = (float)(((dirs >> 4) & 1) - ((dirs >> 5) & 1));    // up - down
  }
  float len = sqrtf(side * side + fwd * fwd);
  if (len < 1e-3f)
    return inputs;
  side /= len, fwd /= len;
  // turned by the camera's yaw into the world
  float cs = cosf(g_yaw), sn = sinf(g_yaw);
  float wx = cs * side + sn * fwd;     // east
  float wn = -sn * side + cs * fwd;    // north
  // close to a straight line: straight (the game, and the walk, go straight)
  if (fabsf(wx) < kFreeSnap) wx = 0.0f;
  if (fabsf(wn) < kFreeSnap) wn = 0.0f;
  len = sqrtf(wx * wx + wn * wn);
  wx /= len, wn /= len;
  g_free_on = true, g_free_dx = wx, g_free_dy = -wn;
  int buttons = (wn > 0 ? 1 << 4 : 0) | (wn < 0 ? 1 << 5 : 0) | (wx < 0 ? 1 << 6 : 0) | (wx > 0 ? 1 << 7 : 0);
  return (inputs & ~0xf0) | buttons;
}

bool Hd3d_FreeMoveVel(int speed) {
  if (!g_free_on || !Hd3d_ThirdPerson() || !IsWalkingModule(main_module_index))
    return false;
  // only when the game walks the way it was asked: its direction (8 up, 4
  // down, 2 left, 1 right) must match the free one on both axes, else
  // something of its own (a push, a hop, a bounce) is steering Link
  int want = (g_free_dy < 0 ? 8 : 0) | (g_free_dy > 0 ? 4 : 0) | (g_free_dx < 0 ? 2 : 0) | (g_free_dx > 0 ? 1 : 0);
  if ((link_direction & 0xf) != want)
    return false;
  float fx = g_free_dx * speed + g_carry_x, fy = g_free_dy * speed + g_carry_y;
  float vx = roundf(fx), vy = roundf(fy);
  g_carry_x = fx - vx, g_carry_y = fy - vy;
  link_actual_vel_x = (uint8)(int8)vx;
  link_actual_vel_y = (uint8)(int8)vy;
  // the facing (sword, A, pushing) follows the larger part of the walk;
  // the sprite follows the walk itself (Hd3d_ViewFacing)
  uint8 facing = fabsf(g_free_dx) > fabsf(g_free_dy) ? (g_free_dx < 0 ? 4 : 6) : (g_free_dy < 0 ? 0 : 2);
  link_direction_facing = facing;
  g_heading = atan2f(g_free_dx, -g_free_dy);
  g_heading_ok = true, g_heading_facing = facing;
  return true;
}

bool Hd3d_FarSprites(int *margin_x, int *margin_top, int *margin_bottom) {
  // the 3D view was drawn last frame; outdoors only with the continuous world
  // (it keeps every enemy of the area alive), indoors in any room
  if (!g_active_last || g_view3d_dist == 0 || !(HdWorld_Active() || player_is_indoors))
    return false;
  *margin_x = 256 * g_view3d_dist;
  *margin_top = 256 * g_view3d_dist;   // far away = up the screen
  // the third person camera turns: enemies behind Link are seen too
  *margin_bottom = g_view3d_cam == kHd3d_CamThird ? 256 * g_view3d_dist : 16;
  return true;
}

// ---------------------------------------------------------------------------

enum {
  kReason_On,
  kReason_Off,
  kReason_NotGameplay,
  kReason_Mode7,
  kReason_ForcedBlank,
  kReason_OldRenderer,
};
static const char *const kReasonNames[] = {
  "3D on", "tilt off", "not gameplay", "mode 7 (map/special)", "forced blank", "old renderer",
};

static bool IsGameplayModule(void) {
  int mod = main_module_index;
  // 7 dungeon/indoors, 9/11 overworld, 15/16 iris transitions, 17 falling into a hole
  if (IsWalkingModule(mod) || mod == 15 || mod == 16 || mod == 17)
    return true;
  // 14 = menus and dialogue over the game
  if (mod == 14)
    return IsWalkingModule(saved_module_for_menu);
  return false;
}

static bool EnsureBuffers(int w, int h) {
  if (w == g_w && h == g_h && g_side)
    return true;
  free(g_side), free(g_owner), free(g_floor), free(g_group_map), free(g_depth), free(g_uv), free(g_kind), free(g_wuv);
  g_side = (uint32 *)malloc(sizeof(uint32) * w * h);
  g_owner = (uint8 *)malloc(w * h);
  g_floor = (uint32 *)malloc(sizeof(uint32) * w * h);
  g_group_map = (uint8 *)malloc(w * h);
  g_depth = (float *)malloc(sizeof(float) * w * h);
  g_uv = (uint32 *)malloc(sizeof(uint32) * w * h);
  g_kind = (uint8 *)malloc(w * h);
  g_wuv = (float *)malloc(sizeof(float) * 2 * w * h);
  if (!g_side || !g_owner || !g_floor || !g_group_map || !g_depth || !g_uv || !g_kind || !g_wuv) {
    Hd3d_Log("ERROR: out of memory for %dx%d buffers", w, h);
    g_w = g_h = 0;
    return false;
  }
  g_w = w, g_h = h;
  Hd3d_Log("buffers %dx%d", w, h);
  return true;
}

bool Hd3d_BeginFrame(Ppu *ppu, int width, int height) {
  float target = kLevelDegrees[g_view3d];
  g_angle += (target - g_angle) * 0.15f;
  if (fabsf(target - g_angle) < 0.05f)
    g_angle = target;
  float rtarget = RadiusInv(g_view3d_curve);
  g_radius_inv += (rtarget - g_radius_inv) * 0.15f;
  if (fabsf(rtarget - g_radius_inv) < 1e-6f)
    g_radius_inv = rtarget;
  if (g_view3d_cam == kHd3d_CamThird)
    UpdateThirdCamera();
  else
    g_cam_ticks = 0;

  int reason;
  if (g_angle < 0.05f)
    reason = kReason_Off;
  else if (!(ppu->renderFlags & kPpuRenderFlags_NewRenderer))
    reason = kReason_OldRenderer;
  else if (ppu->mode == 7)
    reason = kReason_Mode7;
  else if (ppu->forcedBlank)
    reason = kReason_ForcedBlank;
  else if (!IsGameplayModule())
    reason = kReason_NotGameplay;
  else
    reason = kReason_On;

  if (reason != g_last_reason && reason != kReason_ForcedBlank) {
    Hd3d_Log("%s (module=%d sub=%d saved=%d mode=%d tilt=%.1f)", kReasonNames[reason],
             main_module_index, submodule_index, saved_module_for_menu, ppu->mode, g_angle);
    g_last_reason = reason;
  }
  g_fx_flat_weather = reason == kReason_On;
  if (reason != kReason_On || !EnsureBuffers(width, height)) {
    g_active_last = false;
    g_fx_flat_weather = false;
    g_weather = false;
    HdWorld_SuppressOverlay(false);
    return false;
  }
  memset(g_owner, 0xff, width * height);
  // Outdoors the weather (rain sheet, storm darkness, Lost Woods fog) is BG1
  // added on the subscreen: keep it out of the ground and the sprites, and
  // add it flat over the whole view at the end
  g_weather = HdWorld_OverlayPresent();
  if (g_weather != g_weather_last) {
    Hd3d_Log("weather layer %s (area=0x%02x)", g_weather ? "kept flat over the view" : "none",
             BYTE(overworld_screen_index));
    g_weather_last = g_weather;
  }
  HdWorld_SuppressOverlay(g_weather);
  ppu->skipLayers = 4 | 16 | (g_weather ? 1 : 0);   // ground only: no BG3, no sprites, no weather
  g_active_last = true;
  return true;
}

void Hd3d_CaptureLine(Ppu *ppu, int line) {
  if (line < 1 || line > g_h)
    return;
  // ppu_redrawLine writes row (line - 1) of the buffer itself: pass the start
  uint32 *row = g_side + (line - 1) * g_w;
  // every sprite pixel on top of BG1/BG2 in this copy: the 2D game hides
  // Link under a bridge or behind a wall top with the BG priority, and then
  // he was missing from the cutout; in 3D the depth buffer hides him
  // (objBuffer holds the priority in its top 4 bits, see snes/ppu.c)
  static PpuZbufType saved[kPpuXPixels];
  memcpy(saved, ppu->objBuffer.data, sizeof(saved));
  for (int i = 0; i < kPpuXPixels; i++)
    if (ppu->objBuffer.data[i] & 0xff)
      ppu->objBuffer.data[i] = (PpuZbufType)((ppu->objBuffer.data[i] & 0x0fff) | (3 * 4 + 2) << 12);
  ppu_redrawLine(ppu, line, (uint8 *)g_side, g_w * 4, g_weather ? 1 : 0);
  memcpy(ppu->objBuffer.data, saved, sizeof(saved));
  // pixel column c <-> PPU line buffer index (see PpuDrawWholeLine)
  uint8 *own = g_owner + (line - 1) * g_w;
  int base = kPpuExtraLeftRight - ppu->extraLeftRight;
  for (int c = 0; c < g_w; c++) {
    // sprite pixels are layer 4 (palettes 4-7) or 6 (palettes 0-3: boomerang,
    // levers, lamp flame...), see SPRITE_PRIO_TO_PRIO in snes/ppu.c
    uint32 l = row[c] >> 24 & 0xf;
    if (l == 4 || l == 6) {
      int i = c + base;
      own[c] = (i >= 0 && i < kPpuXPixels) ? ppu->objOwnerLine[i] : 0xff;
    }
  }
}

void Hd3d_AfterLines(Ppu *ppu) {
  ppu->skipLayers = 0;
}

// ---------------------------------------------------------------------------
// Ground beyond the SNES screen

enum {
  kSource_None,    // sky / black
  kSource_World,   // continuous world area pictures (outdoors)
  kSource_Vram,    // tiles in video memory (indoors, or outdoors without continuous world)
};
static const char *const kSourceNames[] = { "none", "world pictures", "video memory" };

typedef struct Ground {
  int source;
  int org_x, org_y;   // kSource_World: world pixel of frame pixel (0, 0)
  Ppu *ppu;
  bool clip;          // indoors: nothing exists outside x0..x1, y0..y1 (ground pixels, end exclusive)
  int x0, y0, x1, y1;
} Ground;

static bool Ground_InRoom(const Ground *g, int wx, int wy) {
  return !g->clip || (wx >= g->x0 && wx < g->x1 && wy >= g->y0 && wy < g->y1);
}

// One BG layer pixel from video memory: returns the cgram index (0 = transparent)
static int VramLayerPixel(Ppu *ppu, int layer, int x, int y, int *prio) {
  BgLayer *bg = &ppu->bgLayer[layer];
  x += bg->hScroll + BG_BIAS_X(ppu, layer);
  y += bg->vScroll + BG_BIAS_Y(ppu, layer);
  int sc = bg->tilemapAdr + (((y >> 3) & 0x1f) << 5);
  if ((y & 0x100) && bg->tilemapHigher)
    sc += bg->tilemapWider ? 0x800 : 0x400;
  if ((x & 0x100) && bg->tilemapWider)
    sc += 0x400;
  uint16 e = ppu->vram[(sc + ((x >> 3) & 0x1f)) & 0x7fff];
  int row = y & 7, col = x & 7;
  if (e & 0x8000) row = 7 - row;
  if (e & 0x4000) col = 7 - col;
  const uint16 *t = &ppu->vram[(bg->tileAdr + (e & 0x3ff) * 16 + row) & 0x7fff];
  int bit = 7 - col;
  int v = (t[0] >> bit & 1) | (t[0] >> (8 + bit) & 1) << 1 | (t[8] >> bit & 1) << 2 | (t[8] >> (8 + bit) & 1) << 3;
  *prio = e >> 13 & 1;
  return v ? ((e >> 10 & 7) * 16 + v) : 0;
}

// pixel (col, row) of the tile `e` (tilemap word) of a BG layer: the cgram
// index, 0 = transparent
static int TileWordPixel(Ppu *ppu, int layer, uint16 e, int col, int row) {
  if (e & 0x8000) row = 7 - row;
  if (e & 0x4000) col = 7 - col;
  const uint16 *t = &ppu->vram[(ppu->bgLayer[layer].tileAdr + (e & 0x3ff) * 16 + row) & 0x7fff];
  int bit = 7 - col;
  int v = (t[0] >> bit & 1) | (t[0] >> (8 + bit) & 1) << 1 | (t[8] >> bit & 1) << 2 | (t[8] >> (8 + bit) & 1) << 3;
  return v ? ((e >> 10 & 7) * 16 + v) : 0;
}

static uint32 CgramToPixel(Ppu *ppu, int index, uint32 layer) {
  uint16 c = ppu->cgram[index];
  return layer << 24 | ppu->brightnessMult[c & 0x1f] << 16 |
         ppu->brightnessMult[(c >> 5) & 0x1f] << 8 | ppu->brightnessMult[(c >> 10) & 0x1f];
}

// Front pixel of BG1/BG2 on one screen (bit mask of enabled layers), by
// priority: BG1 high, BG2 high, BG1 low, BG2 low. Returns the layer (0, 1,
// 5 = backdrop) and the cgram index
static int TopLayer(Ppu *ppu, int enabled, int x, int y, int *index) {
  int idx[2] = { 0, 0 }, pr[2] = { 0, 0 };
  for (int l = 0; l < 2; l++)
    if (enabled & (1 << l))
      idx[l] = VramLayerPixel(ppu, l, x, y, &pr[l]);
  static const int kOrder[4][2] = { { 0, 1 }, { 1, 1 }, { 0, 0 }, { 1, 0 } };
  for (int k = 0; k < 4; k++) {
    int l = kOrder[k][0];
    if (idx[l] && pr[l] == kOrder[k][1]) {
      *index = idx[l];
      return l;
    }
  }
  *index = 0;
  return 5;
}

// BG1 and BG2 as the PPU shows them (BG3 and sprites excluded), with the
// color math: rooms that lay a translucent or dark BG1 over the floor (added
// or subtracted on the subscreen) showed that layer's black tiles instead
static uint32 SampleVram(Ppu *ppu, int fx, int fy) {
  int x = fx - ppu->extraLeftRight, y = fy + 1;   // frame row 0 = PPU line 1
  bool hd_dark = HdLight_DarkOverride();   // as rendered: no game darkness
  int mi, ml = TopLayer(ppu, ppu->screenEnabled[0], x, y, &mi);
  uint32 main = CgramToPixel(ppu, mi, (uint32)ml);
  if (!(ppu->mathEnabled & (1 << ml)))
    return main;
  uint32 sub;
  bool half = ppu->halfColor;
  if (ppu->addSubscreen) {
    int sub_enabled = ppu->screenEnabled[1] & (hd_dark ? ~1 : ~0);
    int si, sl = TopLayer(ppu, sub_enabled, x, y, &si);
    if (sl == 5) {
      // empty subscreen: the fixed color, never halved
      half = false;
      sub = hd_dark ? 0 : ppu->brightnessMult[ppu->fixedColorR & 0x1f] << 16 |
                          ppu->brightnessMult[ppu->fixedColorG & 0x1f] << 8 | ppu->brightnessMult[ppu->fixedColorB & 0x1f];
    } else {
      sub = CgramToPixel(ppu, si, 0) & 0xffffff;
    }
  } else {
    half = false;
    sub = hd_dark ? 0 : ppu->brightnessMult[ppu->fixedColorR & 0x1f] << 16 |
                        ppu->brightnessMult[ppu->fixedColorG & 0x1f] << 8 | ppu->brightnessMult[ppu->fixedColorB & 0x1f];
  }
  uint32 out = 0;
  for (int sh = 0; sh <= 16; sh += 8) {
    int a = main >> sh & 0xff, b = sub >> sh & 0xff;
    int c = ppu->subtractColor ? a - b : a + b;
    if (half) c >>= 1;
    c = c < 0 ? 0 : c > 255 ? 255 : c;
    out |= (uint32)c << sh;
  }
  return (main & 0xff000000) | out;
}

// The tilemaps and the room's cells wrap every 512 px, so past the room's edges
// a ray would find the same room again, in all 8 directions. Clip to the room.
// A room is at (index & 0xf, index >> 4) * 512 in the game's coordinates, and on
// a multiple of 512 in ground pixels (the scroll may have wrapped at 1024).
static void Ground_SetupClip(Ground *g, Ppu *ppu) {
  static int last_room = -1;   // the room being left in a door scroll
  int room = dungeon_room_index, rx = room & 0xf, ry = room >> 4;
  int x0 = rx, y0 = ry, x1 = rx, y1 = ry;
  if (main_module_index == 7 && submodule_index == 2 && last_room >= 0) {
    // scrolling between two rooms: both are on screen
    int ox = last_room & 0xf, oy = last_room >> 4;
    if (abs(ox - rx) + abs(oy - ry) == 1) {
      x0 = ox < rx ? ox : rx, x1 = ox > rx ? ox : rx;
      y0 = oy < ry ? oy : ry, y1 = oy > ry ? oy : ry;
    }
  } else {
    last_room = room;
  }
  int ax = g->org_x + (int16)((x0 << 9) - BG2HOFS_copy2) - ppu->objBiasX + ppu->extraLeftRight;
  int ay = g->org_y + (int16)((y0 << 9) - BG2VOFS_copy2) - ppu->objBiasY;
  g->x0 = (ax + 256) & ~511, g->x1 = g->x0 + (x1 - x0 + 1) * 512;
  g->y0 = (ay + 256) & ~511, g->y1 = g->y0 + (y1 - y0 + 1) * 512;
  // Link outside it: other transitions move the camera and the room index at
  // different times; better a frame of copies than a black screen
  int lx = g->org_x + (int16)(link_x_coord + 8 - BG2HOFS_copy2) - ppu->objBiasX + ppu->extraLeftRight;
  int ly = g->org_y + (int16)(link_y_coord + 16 - BG2VOFS_copy2) - ppu->objBiasY;
  g->clip = true;
  g->clip = Ground_InRoom(g, lx, ly);
}

static void Ground_Setup(Ground *g, Ppu *ppu, int width) {
  g->ppu = ppu;
  g->clip = false;
  HdWorld_ViewOrigin(width, &g->org_x, &g->org_y);
  if (player_is_indoors) {
    // indoors: the scroll this frame was really drawn with (the game's camera
    // copy can be a frame ahead, and the walls slid against their art)
    BgLayer *bg = &ppu->bgLayer[1];
    g->org_x = bg->hScroll + ppu->bgBiasX - ppu->extraLeftRight;
    g->org_y = bg->vScroll + ppu->bgBiasY + 1;
    Ground_SetupClip(g, ppu);
  }
  if (HdWorld_Active()) {
    g->source = kSource_World;
  } else {
    g->source = kSource_Vram;
  }
  if (g->source != g_last_source) {
    Hd3d_Log("ground past the screen: %s (module=%d area=0x%02x indoors=%d)", kSourceNames[g->source],
             main_module_index, BYTE(overworld_screen_index), player_is_indoors);
    g_last_source = g->source;
  }
}

// ground pixel at frame coordinates outside the SNES screen; false = nothing there
static bool Ground_Sample(const Ground *g, int fx, int fy, uint32 *out) {
  switch (g->source) {
  case kSource_World:
    return HdWorld_SampleGround(g->org_x + fx, g->org_y + fy, out);
  case kSource_Vram:
    *out = SampleVram(g->ppu, fx, fy);
    return true;
  }
  return false;
}

// ---------------------------------------------------------------------------
// Camera
//
// Ground coordinates (u, v) are pixels of the 2D frame, z points up. The
// camera looks at the ground point (cx, p) from distance D, tilted by th
// toward the bottom of the screen, with focal length D (so with no tilt the
// picture is exactly the 2D one). p is chosen so the bottom edge of the
// ground sits on the bottom of the screen.
//
// With the curve on, the ground is a sphere of radius R touching the plane at
// (cx, p). A ray's hit point is mapped back to (u, v) by arc length, so the
// map is wrapped onto the sphere without stretching.

//
// The camera has a position O and three directions: forward f (where it
// looks), right r (flat on the ground) and up (the screen's up). Classic: it
// looks north (-v). Third person: it orbits Link, turned by the yaw (0 =
// looking north, + = clockwise seen from above) and tilted by its own pitch;
// the sphere then touches the ground under Link.

typedef struct Cam {
  float F, cx, cy;              // focal length, screen center
  float tx, ty;                 // touch point of the sphere (center of the world curve)
  float R;                      // 0 = flat
  float ox, oy, oz;             // camera position
  float fx, fy, fz;             // forward
  float rx, ry;                 // right (z = 0)
  float ux, uy, uz;             // screen up
} Cam;

// tilt from straight down (radians) and horizontal look direction (hx, hy)
static void Cam_Orient(Cam *cm, float th, float hx, float hy) {
  float s = sinf(th), c = cosf(th);
  cm->fx = hx * s, cm->fy = hy * s, cm->fz = -c;
  cm->rx = -hy, cm->ry = hx;
  cm->ux = hx * c, cm->uy = hy * c, cm->uz = s;
}

static void Cam_Setup(Cam *cm, int w, int h) {
  float th = g_angle * (3.14159265f / 180.0f);
  float s = sinf(th), c = cosf(th);
  cm->F = kCamDist;
  cm->cx = w * 0.5f, cm->cy = h * 0.5f;
  Cam_Orient(cm, th, 0.0f, -1.0f);
  // p: the ground row the camera looks at, so the bottom edge of the ground
  // sits on the bottom of the screen
  float dy = (h - 0.5f) - cm->cy;
  float t = cm->F * c / (cm->F * c + dy * s);
  float p = h - (cm->F * s + t * (dy * c - cm->F * s));
  cm->R = g_radius_inv > 1e-6f ? 1.0f / g_radius_inv : 0.0f;
  cm->tx = cm->cx, cm->ty = p;
  cm->ox = cm->cx, cm->oy = p + cm->F * s, cm->oz = cm->F * c;
}

// Third person: behind Link at (lx, ly) on the ground (frame coordinates)
static void Cam_SetupThird(Cam *cm, int w, int h, float lx, float ly, float lz) {
  float th = g_pitch3 * (3.14159265f / 180.0f);
  float hx = sinf(g_yaw), hy = -cosf(g_yaw);
  cm->F = kCamDist;
  cm->cx = w * 0.5f, cm->cy = h * 0.5f;
  Cam_Orient(cm, th, hx, hy);
  cm->R = g_radius_inv > 1e-6f ? 1.0f / g_radius_inv : 0.0f;
  cm->tx = lx, cm->ty = ly;
  // aim a little ahead of Link and at his chest, so he stands in the lower
  // half of the screen with the way ahead open
  float ax = lx + hx * kThirdAhead, ay = ly + hy * kThirdAhead, az = kThirdAimZ + lz;
  cm->ox = ax - cm->fx * kThirdDist, cm->oy = ay - cm->fy * kThirdDist, cm->oz = az - cm->fz * kThirdDist;
}

// direction of the ray through screen pixel (sx, sy)
static inline void Cam_Dir(const Cam *cm, float sx, float sy, float *rx, float *ry, float *rz) {
  float dx = sx - cm->cx, dy = sy - cm->cy;
  *rx = cm->F * cm->fx + dx * cm->rx - dy * cm->ux;
  *ry = cm->F * cm->fy + dx * cm->ry - dy * cm->uy;
  *rz = cm->F * cm->fz - dy * cm->uz;
}

// screen pixel center -> ground (u, v) and camera depth; false = sky
static bool Cam_Ray(const Cam *cm, float sx, float sy, float *u, float *v, float *depth) {
  float rx, ry, rz;
  Cam_Dir(cm, sx, sy, &rx, &ry, &rz);
  float lam;
  if (cm->R == 0.0f) {
    if (rz >= -1e-4f)
      return false;
    lam = -cm->oz / rz;
    *u = cm->ox + lam * rx;
    *v = cm->oy + lam * ry;
  } else {
    // O - sphere center (the center is R below the touch point)
    float qx = cm->ox - cm->tx, qy = cm->oy - cm->ty, qz = cm->oz + cm->R;
    float a = rx * rx + ry * ry + rz * rz;
    float b = qx * rx + qy * ry + qz * rz;
    float cc = qx * qx + qy * qy + qz * qz - cm->R * cm->R;
    float disc = b * b - a * cc;
    if (disc < 0)
      return false;
    lam = (-b - sqrtf(disc)) / a;
    if (lam <= 0)
      return false;
    float hx = qx + lam * rx, hy = qy + lam * ry;   // relative to the touch point
    float r = sqrtf(hx * hx + hy * hy);
    float k = 1.0f;
    if (r > 1e-3f) {
      float q = r / cm->R;
      k = cm->R * asinf(q > 1.0f ? 1.0f : q) / r;
    }
    *u = cm->tx + hx * k;
    *v = cm->ty + hy * k;
  }
  *depth = lam * cm->F;
  return true;
}

// ground (u, v) -> screen point and scale (screen pixels per ground pixel)
// ground (u, v) lifted by `height` pixels (along the sphere's normal when
// curved) -> screen point and scale
static bool Cam_ToScreenH(const Cam *cm, float u, float v, float height, float *sx, float *sy, float *scale) {
  float x = u, y = v, z = height;
  if (cm->R != 0.0f) {
    float hx = u - cm->tx, hy = v - cm->ty;
    float r = sqrtf(hx * hx + hy * hy);
    if (r > 1e-3f) {
      float phi = r / cm->R;
      if (phi > 1.5f)
        return false;
      float k = (cm->R + height) * sinf(phi) / r;
      x = cm->tx + hx * k, y = cm->ty + hy * k;
      z = (cm->R + height) * cosf(phi) - cm->R;
    }
  }
  float rx = x - cm->ox, ry = y - cm->oy, rz = z - cm->oz;
  float zc = cm->fx * rx + cm->fy * ry + cm->fz * rz;   // along the view direction
  if (zc < 1.0f)
    return false;
  float right = cm->rx * rx + cm->ry * ry;
  float up = cm->ux * rx + cm->uy * ry + cm->uz * rz;
  *sx = cm->cx + cm->F * right / zc;
  *sy = cm->cy - cm->F * up / zc;
  *scale = cm->F / zc;
  return true;
}

static bool Cam_ToScreen(const Cam *cm, float u, float v, float *sx, float *sy, float *scale) {
  return Cam_ToScreenH(cm, u, v, 0.0f, sx, sy, scale);
}

// ---------------------------------------------------------------------------
// Drawing

static inline uint32 Lerp(uint32 a, uint32 b, int f /* 0-256 */) {
  uint32 rb = ((a & 0xff00ff) * (256 - f) + (b & 0xff00ff) * f) >> 8 & 0xff00ff;
  uint32 g = ((a & 0x00ff00) * (256 - f) + (b & 0x00ff00) * f) >> 8 & 0x00ff00;
  return rb | g;
}

// ---------------------------------------------------------------------------
// Sky
//
// A gradient from the horizon to the zenith, and above it a layer of pixel-art
// clouds on a high flat ceiling seen in perspective (so they shrink toward the
// horizon). The ceiling is anchored to the world: walking moves you under the
// clouds, and they drift slowly with time. Grey in storms, dusk colors in the
// Dark World. Tagged as layer 3 (backdrop the shader leaves alone).

typedef struct Sky {
  bool outdoors;
  uint32 zenith, horizon, cloud_lit, cloud_shade;
  float off_x, off_y;   // world anchor + drift of the cloud ceiling
  float cover;          // how cloudy: 0-1
} Sky;

static const float kCloudHeight = 700.0f;   // cloud ceiling above the ground, pixels
static const float kCloudScale = 1.0f / 180.0f;

static inline uint32 HashXY(int x, int y) {
  uint32 h = (uint32)x * 0x8da6b343u ^ (uint32)y * 0xd8163841u;
  h ^= h >> 13, h *= 0x85ebca6bu, h ^= h >> 16;
  return h;
}

static float ValueNoise(float x, float y) {
  int xi = (int)floorf(x), yi = (int)floorf(y);
  float fx = x - xi, fy = y - yi;
  fx = fx * fx * (3 - 2 * fx), fy = fy * fy * (3 - 2 * fy);
  float a = (HashXY(xi, yi) & 0xffff) * (1.0f / 65535), b = (HashXY(xi + 1, yi) & 0xffff) * (1.0f / 65535);
  float c = (HashXY(xi, yi + 1) & 0xffff) * (1.0f / 65535), d = (HashXY(xi + 1, yi + 1) & 0xffff) * (1.0f / 65535);
  return (a + (b - a) * fx) + ((c + (d - c) * fx) - (a + (b - a) * fx)) * fy;
}

static void Sky_Setup(Sky *sk, bool outdoors, int width) {
  sk->outdoors = outdoors;
  bool dark = (overworld_screen_index & 0x40) != 0;
  bool storm = HdFx_IsRainingOutdoors();
  if (storm) {
    sk->zenith = 0x4c5866, sk->horizon = 0x8a96a2, sk->cloud_lit = 0x9aa4ae, sk->cloud_shade = 0x6c7682;
    sk->cover = 0.85f;
  } else if (dark) {
    sk->zenith = 0x3a2a5c, sk->horizon = 0xc0889a, sk->cloud_lit = 0xd8a0b0, sk->cloud_shade = 0x8a6488;
    sk->cover = 0.45f;
  } else {
    sk->zenith = 0x3c78d8, sk->horizon = 0xbcdcf4, sk->cloud_lit = 0xf8f8f8, sk->cloud_shade = 0xc4d4ec;
    sk->cover = 0.42f;
  }
  int ox = 0, oy = 0;
  if (outdoors)
    HdWorld_ViewOrigin(width, &ox, &oy);
  float t = SDL_GetTicks() * 0.004f;   // slow drift, 4 pixels a second
  sk->off_x = ox + t, sk->off_y = oy + t * 0.35f;
}

// sky color for the ray through screen pixel (sx, sy)
static uint32 Sky_Color(const Sky *sk, const Cam *cm, float sx, float sy, int px, int py) {
  if (!sk->outdoors)
    return 5u << 24;
  float rx, ry, rz;
  Cam_Dir(cm, sx, sy, &rx, &ry, &rz);
  float len = sqrtf(rx * rx + ry * ry + rz * rz);
  float e = rz / len;                       // sin(elevation): 0 horizon, 1 straight up
  if (e <= 0)
    return 3u << 24 | sk->horizon;
  float f = e * 1.6f;
  uint32 c = Lerp(sk->horizon, sk->zenith, f >= 1 ? 256 : (int)(f * 256));
  if (e > 0.015f) {
    float lam = (kCloudHeight - cm->oz) / rz;
    float u = (cm->ox + lam * rx + sk->off_x) * kCloudScale;
    float v = (cm->oy + lam * ry + sk->off_y) * kCloudScale;
    float n = ValueNoise(u, v) * 0.65f + ValueNoise(u * 2.3f + 17.1f, v * 2.3f + 5.3f) * 0.35f;
    // pixel-art: two cloud shades, dithered edge (2x2 ordered)
    static const float kBayer[4] = { 0.0f, 0.5f, 0.75f, 0.25f };
    float dither = (kBayer[(py & 1) * 2 + (px & 1)] - 0.5f) * 0.06f;
    float edge = 1.0f - sk->cover;
    float fade = e < 0.12f ? e / 0.12f : 1.0f;     // clouds thin out at the horizon
    if (n + dither > edge) {
      uint32 cloud = (n + dither > edge + 0.12f) ? sk->cloud_lit : sk->cloud_shade;
      c = Lerp(c, cloud, (int)(fade * 230));
    }
  }
  return 3u << 24 | c;
}

static void DrawGround(uint32 *out, int pitch_px, const Cam *cm, const Ground *gr, const Sky *sk) {
  int w = g_w, h = g_h;
  // far ground fades into the horizon color (black indoors)
  uint32 fog = sk->outdoors ? 3u << 24 | sk->horizon : 5u << 24;
  for (int y = 0; y < h; y++) {
    uint32 *dst = out + y * pitch_px;
    uint32 *uv = g_uv + y * w;
    uint8 *kind = g_kind + y * w;
    for (int x = 0; x < w; x++) {
      float u, v, depth;
      if (!Cam_Ray(cm, x + 0.5f, y + 0.5f, &u, &v, &depth) || depth >= kFogEnd) {
        dst[x] = Sky_Color(sk, cm, x + 0.5f, y + 0.5f, x, y);
        uv[x] = kUvNone, kind[x] = kKind_Sky;
        continue;
      }
      int ui = (int)floorf(u), vi = (int)floorf(v);
      uv[x] = PackUv(ui, vi);
      g_wuv[(y * w + x) * 2] = u, g_wuv[(y * w + x) * 2 + 1] = v;
      uint32 px;
      if (!Ground_InRoom(gr, gr->org_x + ui, gr->org_y + vi)) {
        dst[x] = fog;
        kind[x] = kKind_Sky;
        continue;
      }
      if (ui >= 0 && ui < w && vi >= 0 && vi < h) {
        px = g_floor[vi * w + ui];
        kind[x] = kKind_Frame;
      } else {
        g_stat_outside++;
        if (!Ground_Sample(gr, ui, vi, &px)) {
          g_stat_missing++;
          dst[x] = fog;
          kind[x] = kKind_Sky;
          continue;
        }
        kind[x] = kKind_Outside;
      }
      if (depth > kFogStart) {
        int f = (int)((depth - kFogStart) * (256.0f / (kFogEnd - kFogStart)));
        px = (px & 0xff000000) | Lerp(px, fog, f > 256 ? 256 : f);
      }
      dst[x] = px;
    }
  }
}

// ---------------------------------------------------------------------------
// Indoor walls
//
// Every 8x8 tile of a room has a collision type in the game (the attribute
// tables, one per floor layer); types 0x01-0x03 are walls. Walls are raised:
// each north-south run of wall tiles gets the height of the run (capped), so
// a room's north wall stands up as tall as it is painted.
//
// The SNES draws walls in 3/4 view: a wall's face is painted on the ground
// just north of its base. So a wall surface point at height z shows the art
// z pixels further north ("fold-up"): the painted face stands upright and the
// floor behind it stays where it is.
//
// Drawing casts one ray per screen pixel through the room's cells (see
// CastWalls), so tops, faces and sides are each found and painted by their
// own rule. A depth buffer keeps characters behind walls hidden.

enum { kWallMax = 48 };          // tallest wall, pixels
// The cells: a room is 64x64 and wraps at 512 pixels; the forest (an outdoor
// window of g_fw pixels) g_fwc x g_fwc, and only exists inside its rectangle
enum { kGridMax = 256, kFwMax = 2048 };
// the outdoor window: g_fw pixels (1024, or 2048 with a far draw distance),
// g_fwc = g_fw / 8 cells; the arrays are sized for the largest
static int g_fw = 1024, g_fwc = 128, g_fwshift = 10;
static int g_gmask = 63, g_gshift = 6;
static bool g_grid_out;          // outdoors: cells outside g_gx0, g_gy0 and g_fwc cells on are flat
static int g_gx0, g_gy0;
// The forest's shapes, per pixel of its g_fw pixel window (see BuildForestShapes):
// surface height, height of the open underside, rows down to the column's
// front, rows of art on a face (0 = a crown, shaded as leaves)
// g_fcov: ground covered by the floor this many 16 pixel steps to the side (a
// statue's drawing stood up: its flat copy on the ground is hidden), 0 = none.
// The ground under them (see BuildOwTerrain): g_fgnd its height, g_fgband the
// rows of cliff art in a cliff's column, g_fgdown rows down to its front.
// Two sets: the window drawn (g_ftop...) and the one being built on the build
// thread (g_bk_ftop...); a finished build swaps them (OwSwapIn).
static uint8 g_fpix[2][8][kFwMax * kFwMax];
static uint8 *g_ftop = g_fpix[0][0], *g_fbot = g_fpix[0][1], *g_fdown = g_fpix[0][2], *g_fband = g_fpix[0][3];
static int8 *g_fcov = (int8 *)g_fpix[0][4];
static uint8 *g_fgnd = g_fpix[0][5], *g_fgband = g_fpix[0][6], *g_fgdown = g_fpix[0][7];
static uint8 *g_bk_ftop = g_fpix[1][0], *g_bk_fbot = g_fpix[1][1], *g_bk_fdown = g_fpix[1][2], *g_bk_fband = g_fpix[1][3];
static int8 *g_bk_fcov = (int8 *)g_fpix[1][4];
static uint8 *g_bk_fgnd = g_fpix[1][5], *g_bk_fgband = g_fpix[1][6], *g_bk_fgdown = g_fpix[1][7];
static bool g_terrain;
// the window being built: its own size, place, tallest surface
static int g_bk_fw = 1024, g_bk_fwc = 128, g_bk_fwshift = 10, g_bk_gmask = 127, g_bk_gshift = 7;
static int g_bk_gx0, g_bk_gy0, g_bk_hmax;
static bool g_bk_terrain;
static inline int GridCell(int cx, int cy) {
  return ((cy & g_gmask) << g_gshift) + (cx & g_gmask);
}
static inline int BkGridCell(int cx, int cy) {
  return ((cy & g_bk_gmask) << g_bk_gshift) + (cx & g_bk_gmask);
}
static uint8 g_hmap[kGridMax * kGridMax];    // height per 8x8 tile of the room
static uint8 g_hfold[kGridMax * kGridMax];   // 1 = the surface shows the art z pixels north (fold-up), 2 = south (a deep south wall)
static uint8 g_hbase[kGridMax * kGridMax];   // fold-up: tile row just south of the run (where its face stands)
static uint8 g_hfoldx[kGridMax * kGridMax];  // east/west walls: 1 = the face looks east (art to its west), 2 = west
static uint8 g_hbasex[kGridMax * kGridMax];  // and the tile column where that face stands
static uint8 g_hartw[kGridMax * kGridMax];   // sideways and south folds: pixels of art squeezed onto the face
static uint8 g_hlayer[64 * 64];  // layer that gave the cell its class (0 = BG2, 1 = BG1)
static uint8 g_partial[kGridMax * kGridMax]; // 1 = an object cell: only the pixels in g_praise stand up
static uint8 g_praise[512 * 512];// object cells: height of this pixel, 0 = floor drawn in the tile
static uint8 g_pdown[512 * 512]; // object cells: rows from this pixel down to its column's front (face base)
static uint8 g_pcol[512 * 512];  // object cells: cgram index shown (scratch for BuildPixelMasks)
// object boxes (objects with solid collision): per pixel of the footprint,
// the box it belongs to (index + 1, 0 = not a box pixel)
typedef struct ObjBox {
  int16 x0, w;           // room pixel column of the west edge, width
  int16 depth;           // pixels from the front to the back
  uint8 seat_h, seat_d;  // chairs: seat height and depth (0 = a plain box)
  float k, kt;           // drawing rows per pixel of surface, weight of a top (see ShadeWall)
} ObjBox;
enum { kMaxBoxes = 64 * 32 };
static ObjBox g_boxes[kMaxBoxes];
static uint16 g_pbox[512 * 512];
// floor drawn over the rest of a box object's drawing: the floor this many
// 16 pixel steps to the side (0 = none)
static int8 g_pcover[512 * 512];
static uint32 g_mask_hash;       // tiles the masks were built for
// Two floor levels (see BuildHeightMap): the floor height of each cell, the
// room's upper level height and the tallest surface (where rays start)
static uint8 g_hfloor[kGridMax * kGridMax];
static uint8 g_lower[64 * 64];   // 1 = BG2 has a hole there: the cell shows BG1
static uint8 g_upper[64 * 64];   // 1 = on the upper floor
static uint8 g_hbot[kGridMax * kGridMax];    // bridges: height of the deck's underside (open below), 0 = solid to the floor
static bool g_two_levels;
static bool g_holes_room;        // two layers: the upper floor on BG2, the lower seen through its holes
static bool g_raised;            // some floor is above 0 (two levels or a chest platform)
enum { kPlatformH = 8 };         // chest platforms (the throne room's dais) above their floor
static int g_level_h, g_hmax = kWallMax;
static int g_org_x, g_org_y;     // ground origin of the last 3D frame (room pixel of frame pixel 0, 0)
static float g_aim_floor;        // third person: floor height under Link, eased
static bool g_depth_valid;
static int g_stat_wall_cells;

static bool IsWallAttr(uint8 a) {
  return a >= 0x01 && a <= 0x03;
}

// --- which room object drew each tile (recorded while the room is built) ---

enum {
  kCls_Floor,
  kCls_Wall,       // walls of the room (raised only where solid)
  kCls_Ceiling,    // the dark void above walls
  kCls_Door,       // door frames (raised only where solid)
  kCls_Rail,       // rails, low walls
  kCls_Furniture,  // beds, tables, chairs, pews, forge
  kCls_Small,      // pots, chests, chest pedestals
  kCls_Block,      // blocks, pegs, big chests
  kCls_Tall,       // statues, columns
  kCls_Torch,
  kCls_Pot,        // big pots (4x4)
  kCls_Chair,      // chairs and thrones: a low seat in front, a tall back behind
  kCls_Count,
};
static const char kClsLetter[kCls_Count] = { '.', 'W', 'C', 'D', 'r', 'f', 'o', 'b', 'T', 't', 'P', 'h' };
static const char *const kClsName[kCls_Count] = {
  "floor", "wall", "ceiling", "door", "rail", "furniture", "small", "block", "tall", "torch", "bigpot", "chair",
};
static const uint8 kClsHeight[kCls_Count] = { 0, kWallMax, kWallMax, kWallMax, 8, 12, 10, 16, 28, 14, 20, 28 };

// Object ids and names from the comments in dungeon.c (LoadType1ObjectSubtype1/2/3)
static int ObjectClass(int code) {
  int id = code & 0xff;
  switch (code & 0xf00) {
  case kHd3d_ObjSubtype1:
    if (id == 0x00 || id == 0x60 || (id >= 0xa0 && id <= 0xac && id != 0xa4) || id == 0xc0 || id == 0xc2)
      return kCls_Ceiling;
    if ((id >= 0x01 && id <= 0x20) || id == 0x53 || id == 0xb6 || id == 0xb7 || id == 0x36 || id == 0x37 ||
        id == 0x3a || id == 0x3b || id == 0x3e || id == 0x4b || id == 0x51 || id == 0x52 || id == 0x55 ||
        id == 0x5b || id == 0x5c ||   // cannon holes, drawn as 0x51 / 0x52
        id == 0x56 || id == 0x61 || id == 0x62 || id == 0x90 || id == 0x91 || (id >= 0x63 && id <= 0x68) ||
        id == 0x73 || id == 0x74 || id == 0x76 || id == 0x77 || id == 0x78 || id == 0x7b ||
        (id >= 0x7f && id <= 0x86) || id == 0xcd || id == 0xce)
      return kCls_Wall;
    if (id == 0x22 || id == 0x2f || id == 0x30 || id == 0x5f || id == 0x69 || id == 0x6c || id == 0x6d)
      return kCls_Rail;
    if (id == 0x88 || id == 0x8a || id == 0x5d)
      return kCls_Block;   // large / long vertical rails, large horizontal rail: long low barriers
    if (id == 0x5e)
      return kCls_Block;   // "Block [L-R]": it was unclassified, so its solid tiles lay flat
    if (id == 0x3c)
      return kCls_Chair;   // double chair
    if (id == 0xdd)
      return kCls_Furniture;
    if (id == 0x38 || id == 0x39 || id == 0x3d || id == 0x75 || id == 0x87)
      return kCls_Tall;
    if (id == 0x89 || id == 0xb8 || id == 0xb9 || id == 0x92 || id == 0x93 || id == 0x96 || id == 0xbd || id == 0xde)
      return kCls_Block;
    if (id == 0x95 || id == 0xbc || id == 0xc1 || id == 0xdc)
      return kCls_Small;
    return kCls_Floor;
  case kHd3d_ObjSubtype2:
    if (id <= 0x1b || id == 0x2a || id == 0x3c)
      return kCls_Wall;   // 0x00-0x03 (outer corners, high) were left out
    if (id == 0x1d || id == 0x21 || id == 0x26)
      return kCls_Tall;
    if (id == 0x22 || id == 0x28 || id == 0x23 || id == 0x3e)
      return kCls_Furniture;
    if (id == 0x20)
      return kCls_Torch;
    if (id == 0x24 || id == 0x25)
      return kCls_Chair;   // thrones (Hyrule Castle), drawn like the 4x4 wall corners
    if (id == 0x1c)
      return kCls_Pot;   // drawn like the 4x4 wall corners, collision 0x27
    return kCls_Floor;
  case kHd3d_ObjSubtype3:
    if (id <= 0x02 || id == 0x0d || id == 0x17 || id == 0x18 || id == 0x69 || id == 0x6a || id == 0x6e || id == 0x6f)
      return kCls_Wall;
    if (id == 0x19 || id == 0x2f || id == 0x5a || id == 0x12)
      return kCls_Small;   // 0x12: rupee floor
    if (id == 0x2c || id == 0x31 || id == 0x32 || id == 0x16)
      return kCls_Block;
    if (id == 0x4d || id == 0x5d || id == 0x2d)
      return kCls_Furniture;
    return kCls_Floor;
  case kHd3d_ObjDoor:
    return kCls_Door;
  }
  if (code == kHd3d_ObjPushBlock) return kCls_Block;
  if (code == kHd3d_ObjTorch) return kCls_Torch;
  return kCls_Floor;
}

typedef struct RoomObj {
  uint16 code;
  int8 x, y;
  uint8 pass, cls;
  uint16 tiles;      // tiles it drew (both layers)
} RoomObj;
enum { kMaxRoomObjs = 256 };
static RoomObj g_room_objs[kMaxRoomObjs];
static int g_n_room_objs;
static uint16 g_tile_obj[2][64 * 64];   // per layer (0 = BG2, 1 = BG1): room object index + 1, 0 = none
static uint16 g_snap[2][64 * 64];
static int g_room_id = -1, g_room_pass;
static bool g_room_building, g_room_dump_request;
static bool g_og_loaded;         // hd3d_ow_tiles.txt read (the outdoor grid)

// --- class of each tile number ---
//
// The game gives every 8x8 tile number (0-0x3ff) its collision type through
// one table (attributes_for_tile), and every object draws its tiles from one
// fixed table: a tile number means the same thing in every dungeon, only the
// art changes. So the class (wall, ceiling, furniture...) is kept per tile
// number too, not per object: a wall object also draws the ceiling above it
// and the trim at its base, and those got the wall's class.
//
// The classes are seeded once per launch: every room is built (on a copy of
// the game RAM, put back after) and each tile votes for the class of the
// object that drew it. The result goes to hd3d_tiles_seed.txt; lines copied
// to hd3d_tiles.txt ("1a3 wall") override single tiles; "1a3 tall full"
// also stands the whole tile up (see BuildPixelMasks). Key 8 (room dump)
// reloads that file.
enum { kNumTileNums = 0x400, kNumRooms = 0x128 };
static uint8 g_tile_cls[kNumTileNums];        // class + 1, 0 = never seen
static uint8 g_tile_override[kNumTileNums];   // class + 1, 0 = none
static uint8 g_tile_full[kNumTileNums];       // 1 = stands up whole, never cut by the floor mask
static uint32 (*g_votes)[kCls_Count];         // filled while seeding, kept for the room dump
static bool g_seeding, g_tiles_ready;
// seeding: per object id, how often it is used and how many of the tiles it
// drew are solid for the game (hd3d_objects_seed.txt: finds the ids whose
// class is wrong)
enum { kNumObjCodes = 0x402 };
typedef struct ObjStat { uint32 uses, tiles, solid; } ObjStat;
static ObjStat *g_obj_stats;

void Hd3d_RoomBuildBegin(int room) {
  g_room_building = true;
  g_room_id = room;
  g_n_room_objs = 0;
  g_room_pass = 0;
  memset(g_tile_obj, 0, sizeof(g_tile_obj));
}

void Hd3d_RoomPass(int pass) {
  g_room_pass = pass;
}

void Hd3d_ObjBegin(void) {
  if (!g_room_building)
    return;
  memcpy(g_snap[0], dung_bg2, sizeof(g_snap[0]));
  memcpy(g_snap[1], dung_bg1, sizeof(g_snap[1]));
}

void Hd3d_ObjEnd(int code, int x, int y) {
  if (!g_room_building || g_n_room_objs == kMaxRoomObjs)
    return;
  int idx = g_n_room_objs++;
  RoomObj *o = &g_room_objs[idx];
  o->code = (uint16)code, o->x = (int8)x, o->y = (int8)y, o->pass = (uint8)g_room_pass;
  o->cls = (uint8)ObjectClass(code);
  int tiles = 0;
  for (int i = 0; i < 64 * 64; i++) {
    if (dung_bg2[i] != g_snap[0][i])
      g_tile_obj[0][i] = (uint16)(idx + 1), tiles++;
    if (dung_bg1[i] != g_snap[1][i])
      g_tile_obj[1][i] = (uint16)(idx + 1), tiles++;
  }
  o->tiles = (uint16)tiles;
  if (g_seeding && g_obj_stats && (unsigned)code < kNumObjCodes) {
    ObjStat *st = &g_obj_stats[(code & 0xf00) == kHd3d_ObjDoor ? kHd3d_ObjDoor : code];
    st->uses++;
    for (int i = 0; i < 64 * 64; i++) {
      for (int l = 0; l < 2; l++) {
        uint16 t = (l ? dung_bg1 : dung_bg2)[i];
        if (t == g_snap[l][i])
          continue;
        uint8 a = attributes_for_tile[t & 0x3ff];
        st->tiles++;
        // solid as the 3D view counts it (IsFootAttr), less holes and stairs:
        // 0x27 (pots, columns, rails) is solid
        st->solid += a != 0x00 && a != 0x08 && a != 0x09 && !(a >= 0x1c && a <= 0x20) && a != 0x22 &&
                     !(a >= 0x28 && a <= 0x2b) && a < 0x60;
      }
    }
  }
}

static void WriteObjectSeed(void) {
  FILE *f = fopen("hd3d_objects_seed.txt", "w");
  if (!f)
    return;
  fprintf(f, "# Every room object id used by the game: its class in the 3D view (ObjectClass in\n"
             "# hd_3d.c), uses, tiles drawn, and how many of those are solid for the game.\n"
             "# CHECK = flat class but mostly solid tiles (it probably should stand), or a\n"
             "# standing class with no solid tile at all (it probably should be flat).\n");
  for (int code = 0; code < kNumObjCodes; code++) {
    const ObjStat *st = &g_obj_stats[code];
    if (!st->uses)
      continue;
    int cls = ObjectClass(code), pct = st->tiles ? (int)(st->solid * 100 / st->tiles) : 0;
    const char *kind = (code & 0xf00) == kHd3d_ObjSubtype1 ? "T1" : (code & 0xf00) == kHd3d_ObjSubtype2 ? "T2" :
                       (code & 0xf00) == kHd3d_ObjSubtype3 ? "T3" : (code & 0xf00) == kHd3d_ObjDoor ? "door" :
                       code == kHd3d_ObjPushBlock ? "pushblock" : "torch";
    bool check = (cls == kCls_Floor && pct >= 50) || (cls != kCls_Floor && cls != kCls_Ceiling && pct == 0);
    fprintf(f, "%-9s 0x%02x %-9s uses %4u tiles %6u solid %3d%%%s\n", kind, code & 0xff, kClsName[cls], st->uses, st->tiles,
            pct, check ? "  CHECK" : "");
  }
  fclose(f);
}

static void VoteRoomTiles(void) {
  for (int l = 0; l < 2; l++) {
    const uint16 *bg = l ? dung_bg1 : dung_bg2;
    for (int i = 0; i < 64 * 64; i++) {
      int o = g_tile_obj[l][i];
      g_votes[bg[i] & 0x3ff][o ? g_room_objs[o - 1].cls : kCls_Floor]++;
    }
  }
}

void Hd3d_RoomBuildEnd(void) {
  g_room_building = false;
  if (g_seeding) {
    VoteRoomTiles();
    return;
  }
  int counts[kCls_Count] = { 0 };
  for (int i = 0; i < g_n_room_objs; i++)
    counts[g_room_objs[i].cls]++;
  Hd3d_Log("room %d built: %d objects (walls %d, ceiling %d, doors %d, rails %d, furniture %d, small %d, blocks %d, "
           "tall %d, torches %d)", g_room_id, g_n_room_objs, counts[kCls_Wall], counts[kCls_Ceiling],
           counts[kCls_Door], counts[kCls_Rail], counts[kCls_Furniture], counts[kCls_Small], counts[kCls_Block],
           counts[kCls_Tall], counts[kCls_Torch]);
}

static int ClassByName(const char *name) {
  for (int c = 0; c < kCls_Count; c++)
    if (!strcmp(name, kClsName[c]))
      return c;
  return -1;
}

// hd3d_tiles.txt: "<tile number in hex> <class> [full]" per line, # starts a
// comment
static void LoadTileOverrides(void) {
  memset(g_tile_override, 0, sizeof(g_tile_override));
  memset(g_tile_full, 0, sizeof(g_tile_full));
  g_mask_hash = 0;
  FILE *f = fopen("hd3d_tiles.txt", "r");
  if (!f)
    return;
  char line[256], name[32], opt[32];
  int n = 0, bad = 0;
  unsigned tile;
  while (fgets(line, sizeof(line), f)) {
    char *hash = strchr(line, '#');
    if (hash) *hash = 0;
    int got = sscanf(line, "%x %31s %31s", &tile, name, opt);
    if (got < 2)
      continue;
    int c = ClassByName(name);
    if (tile >= kNumTileNums || c < 0) {
      bad++;
      continue;
    }
    g_tile_override[tile] = (uint8)(c + 1), n++;
    g_tile_full[tile] = got == 3 && !strcmp(opt, "full");
  }
  fclose(f);
  Hd3d_Log("hd3d_tiles.txt: %d tile classes%s", n, bad ? " (some lines not understood)" : "");
}

static void WriteTileSeed(void) {
  FILE *f = fopen("hd3d_tiles_seed.txt", "w");
  if (!f)
    return;
  fprintf(f, "# Class of each dungeon tile number, voted by the room objects that draw it\n"
             "# (every room built once). Not read back: copy lines to hd3d_tiles.txt and\n"
             "# change the class there. Classes:");
  for (int c = 0; c < kCls_Count; c++)
    fprintf(f, " %s", kClsName[c]);
  fprintf(f, "\n# ? = less than 80%% of the votes agree\n");
  for (int t = 0; t < kNumTileNums; t++) {
    if (!g_tile_cls[t])
      continue;
    uint32 total = 0;
    for (int c = 0; c < kCls_Count; c++)
      total += g_votes[t][c];
    int best = g_tile_cls[t] - 1;
    int pct = (int)(g_votes[t][best] * 100 / total);
    fprintf(f, "%03x %-9s # %s attr %02x, %d%%:", t, kClsName[best], pct < 80 ? "?" : " ", attributes_for_tile[t], pct);
    for (int c = 0; c < kCls_Count; c++)
      if (g_votes[t][c])
        fprintf(f, " %s %u", kClsName[c], g_votes[t][c]);
    fprintf(f, "\n");
  }
  fclose(f);
}

// Builds every room on a copy of the game RAM and puts it all back
static void SeedTileClasses(void) {
  g_tiles_ready = true;
  uint8 *ram = malloc(sizeof(g_ram));
  RoomObj *objs = malloc(sizeof(g_room_objs));
  uint16 *tile_obj = malloc(sizeof(g_tile_obj));
  g_votes = calloc(kNumTileNums, sizeof(*g_votes));
  g_obj_stats = calloc(kNumObjCodes, sizeof(*g_obj_stats));
  if (!ram || !objs || !tile_obj || !g_votes) {
    free(ram), free(objs), free(tile_obj), free(g_votes), g_votes = NULL;
    return;
  }
  uint64 t0 = SDL_GetPerformanceCounter();
  memcpy(ram, g_ram, sizeof(g_ram));
  memcpy(objs, g_room_objs, sizeof(g_room_objs));
  memcpy(tile_obj, g_tile_obj, sizeof(g_tile_obj));
  int n_objs = g_n_room_objs, room_id = g_room_id;

  g_seeding = true;
  for (int room = 0; room < kNumRooms; room++) {
    dungeon_room_index = (uint16)room;
    Dungeon_LoadRoom();
  }
  g_seeding = false;

  memcpy(g_ram, ram, sizeof(g_ram));
  memcpy(g_room_objs, objs, sizeof(g_room_objs));
  memcpy(g_tile_obj, tile_obj, sizeof(g_tile_obj));
  g_n_room_objs = n_objs, g_room_id = room_id;

  int seen = 0, unsure = 0;
  for (int t = 0; t < kNumTileNums; t++) {
    uint32 total = 0, top = 0;
    int best = 0;
    for (int c = 0; c < kCls_Count; c++) {
      total += g_votes[t][c];
      if (g_votes[t][c] > top)
        top = g_votes[t][c], best = c;
    }
    if (!total)
      continue;
    g_tile_cls[t] = (uint8)(best + 1);
    seen++;
    unsure += top * 5 < total * 4;
  }
  WriteTileSeed();
  if (g_obj_stats)
    WriteObjectSeed(), free(g_obj_stats), g_obj_stats = NULL;
  free(ram), free(objs), free(tile_obj);   // the votes stay, for the room dump
  double ms = (SDL_GetPerformanceCounter() - t0) * 1000.0 / SDL_GetPerformanceFrequency();
  Hd3d_Log("tile classes seeded from %d rooms in %.0f ms: %d tile numbers, %d unsure (hd3d_tiles_seed.txt)",
           kNumRooms, ms, seen, unsure);
  LoadTileOverrides();
}

// The room on screen was not built since launch (a saved game started in
// it): build it again on a copy of the game RAM, only to learn its objects
static void CaptureRoomObjects(void) {
  static int tried = -1;
  if (tried == dungeon_room_index)
    return;
  tried = dungeon_room_index;
  uint8 *ram = malloc(sizeof(g_ram));
  if (!ram)
    return;
  memcpy(ram, g_ram, sizeof(g_ram));
  Dungeon_LoadRoom();
  memcpy(g_ram, ram, sizeof(g_ram));
  free(ram);
  Hd3d_Log("room %d: objects read again (it was not built since launch)", g_room_id);
}

void Hd3d_RequestRoomDump(void) {
  g_room_dump_request = true;
  Hd3d_Log("room dump requested (key 8)");
  if (g_tiles_ready)
    LoadTileOverrides();
  g_og_loaded = false;   // and hd3d_ow_tiles.txt
}

// Tallest class of the cell's two layers (or of layer `only`: 0 = BG2,
// 1 = BG1, -1 = both): by tile number (hd3d_tiles.txt, then the seed), else
// by the object that drew it (objects = that info is for this room)
static int CellClass(int cell, bool objects, uint8 *layer, int only) {
  int best = kCls_Floor;
  *layer = only > 0 ? 1 : 0;
  for (int l = 0; l < 2; l++) {
    if (only >= 0 && l != only)
      continue;
    int t = (l ? dung_bg1 : dung_bg2)[cell] & 0x3ff;
    int k = g_tile_override[t] ? g_tile_override[t] : g_tile_cls[t];
    int o = g_tile_obj[l][cell];
    int c = k ? k - 1 : objects && o ? g_room_objs[o - 1].cls : kCls_Floor;
    if (kClsHeight[c] > kClsHeight[best])
      best = c, *layer = (uint8)l;
  }
  return best;
}

static bool IsWallClass(int c) {
  return c == kCls_Wall || c == kCls_Ceiling || c == kCls_Door;
}

// class letter of a tile number as the 3D view uses it, and the share of the
// seed votes that agree (-1 = from hd3d_tiles.txt, 0 = never seen)
static char TileClassLetter(int t, int *pct) {
  if (g_tile_override[t]) {
    *pct = -1;
    return kClsLetter[g_tile_override[t] - 1];
  }
  *pct = 0;
  if (!g_tile_cls[t])
    return '?';
  if (g_votes) {
    uint32 total = 0;
    for (int c = 0; c < kCls_Count; c++)
      total += g_votes[t][c];
    *pct = total ? (int)(g_votes[t][g_tile_cls[t] - 1] * 100 / total) : 0;
  }
  return kClsLetter[g_tile_cls[t] - 1];
}

// Close-up of the cells around Link, to find a tile that stands up wrong:
// both layers' tile numbers, the class, the height, both collision tables
// (the game keeps one per layer: bridges, stairs and the floor under them
// differ there) and what the object mask did
static bool Bg2Only(Ppu *ppu);

static void RoomDumpAroundLink(const uint8 *cls) {
  int lx = ((link_x_coord + 8) >> 3) & 63, ly = ((link_y_coord + 20) >> 3) & 63;
  Ppu *ppu = g_zenv.ppu;
  Hd3d_Log("  --- around Link: cell (%d,%d), link (%d,%d) z %d, on %s level, room header bg2 properties %d, "
           "main screen %02x sub screen %02x color math %02x %s", lx, ly, link_x_coord, link_y_coord, link_z_coord,
           link_is_on_lower_level ? "lower" : "upper", dung_hdr_bg2_properties, ppu->screenEnabled[0],
           ppu->screenEnabled[1], ppu->mathEnabled, ppu->subtractColor ? "subtract" : "add");
  int holes = 0, upper = 0;
  for (int i = 0; i < 64 * 64; i++)
    holes += g_lower[i], upper += g_upper[i];
  int bridge = 0;
  for (int i = 0; i < 64 * 64; i++)
    bridge += g_hbot[i] != 0;
  Hd3d_Log("  bridge cells (open below): %d%s", bridge, g_hbot[ly * 64 + lx] ? ", Link's cell is one" : "");
  Hd3d_Log("  two floor levels: %s (%s; %d upper cells, upper floor at %d px; Link's floor %d px), %s",
           g_two_levels ? "yes" : "no", holes ? "BG1 under BG2's holes" : "one layer, ledges", upper, g_level_h,
           g_hfloor[ly * 64 + lx], Bg2Only(ppu) ? "BG1 only through BG2's holes" : "BG1 on the main screen");
  Hd3d_Log("  each cell: BG2 tile/BG1 tile, class letter (capital = from BG1), height in px, collision BG2/BG1, "
           "mask (- whole cell, m object with raised pixels, F object flattened by the floor flood); [ ] = Link");
  for (int y = ly - 7; y <= ly + 7; y++) {
    char row[13 * 30 + 8];
    int n = 0;
    for (int x = lx - 6; x <= lx + 6; x++) {
      int c = (y & 63) * 64 + (x & 63);
      int t2 = dung_bg2[c] & 0x3ff, t1 = dung_bg1[c] & 0x3ff;
      char k = kClsLetter[cls[c]];
      if (g_hlayer[c] && k >= 'a' && k <= 'z') k = (char)(k - 32);
      char m = '-';
      if (g_partial[c]) {
        int raised = 0;
        for (int p = 0; p < 64; p++)
          raised += g_praise[((c >> 6) * 8 + (p >> 3)) * 512 + (c & 63) * 8 + (p & 7)] != 0;
        m = raised ? 'm' : 'F';
      }
      bool me = x == lx && y == ly;
      n += snprintf(row + n, sizeof(row) - n, "%c%03x/%03x %c%2d %02x/%02x %c%c", me ? '[' : ' ', t2, t1, k, g_hmap[c],
                    dung_bg2_attr_table[c], dung_bg1_attr_table[c], m, me ? ']' : ' ');
    }
    Hd3d_Log("  %2d %s", y & 63, row);
  }
}

// Objects that stand flat although they should not: their tiles' classes
// (an unknown object id is "floor", and so are the tiles only it draws)
static void RoomDumpObjects(void) {
  for (int i = 0; i < g_n_room_objs; i++) {
    const RoomObj *o = &g_room_objs[i];
    const char *kind = (o->code & 0xf00) == kHd3d_ObjSubtype1 ? "T1" : (o->code & 0xf00) == kHd3d_ObjSubtype2 ? "T2" :
                       (o->code & 0xf00) == kHd3d_ObjSubtype3 ? "T3" : (o->code & 0xf00) == kHd3d_ObjDoor ? "door" :
                       o->code == kHd3d_ObjPushBlock ? "pushblock" : "torch";
    // the tile numbers it drew that are still on screen, with their classes
    uint16 seen[12];
    int ns = 0, flat = 0, owned = 0;
    char tiles[12 * 12 + 1];
    int n = 0;
    tiles[0] = 0;
    for (int l = 0; l < 2; l++) {
      const uint16 *bg = l ? dung_bg1 : dung_bg2;
      for (int c = 0; c < 64 * 64; c++) {
        if (g_tile_obj[l][c] != i + 1)
          continue;
        owned++;
        int t = bg[c] & 0x3ff, pct;
        char k = TileClassLetter(t, &pct);
        flat += k == '.';
        bool dup = false;
        for (int j = 0; j < ns; j++)
          dup |= seen[j] == t;
        if (dup || ns == 12)
          continue;
        seen[ns++] = (uint16)t;
        if (pct < 0)
          n += snprintf(tiles + n, sizeof(tiles) - n, " %03x%c!", t, k);
        else
          n += snprintf(tiles + n, sizeof(tiles) - n, " %03x%c%d", t, k, pct);
      }
    }
    Hd3d_Log("  obj %3d pass %d %s 0x%02x at (%d,%d) -> %s, %d tiles (%d flat):%s%s", i, o->pass, kind,
             o->code & 0xff, o->x, o->y, kClsName[o->cls], owned, flat, tiles,
             o->cls == kCls_Floor && owned ? "   <- object id not classified" : "");
  }
}

static void RoomDump(const uint8 *attr, const uint8 *cls) {
  Hd3d_Log("=== room dump: room %d (built for %d), layer %s, %d objects", dungeon_room_index, g_room_id,
           link_is_on_lower_level ? "lower" : "upper", g_n_room_objs);
  RoomDumpAroundLink(cls);
  Hd3d_Log("  objects (tiles: number, class letter, %% of seed votes agreeing; ! = from hd3d_tiles.txt):");
  RoomDumpObjects();
  // object tiles that the floor flood flattened completely
  int flat_cells = 0;
  for (int c = 0; c < 64 * 64; c++) {
    if (!g_partial[c])
      continue;
    int raised = 0, covered = 0;
    for (int p = 0; p < 64; p++) {
      int i = ((c >> 6) * 8 + (p >> 3)) * 512 + (c & 63) * 8 + (p & 7);
      raised += g_praise[i] != 0, covered += g_pcover[i] != 0;
    }
    if (!raised && !covered) {   // (covered: the drawing above a box, on purpose)
      if (flat_cells++ < 40)
        Hd3d_Log("  flattened by the floor flood: cell (%d,%d) tile %03x (%s) -> add \"%03x %s full\" to hd3d_tiles.txt "
                 "if it should stand", c & 63, c >> 6, (g_hlayer[c] ? dung_bg1 : dung_bg2)[c] & 0x3ff, kClsName[cls[c]],
                 (g_hlayer[c] ? dung_bg1 : dung_bg2)[c] & 0x3ff, kClsName[cls[c]]);
    }
  }
  Hd3d_Log("  %d object cells flattened by the floor flood", flat_cells);
  Hd3d_Log("  class map, then heights (64x64 tiles of 8 px; . floor W wall C ceiling D door r rail f furniture "
           "o small b block T tall t torch P big pot h chair; w = wall tile that is walkable for the game; heights in 8 px):");
  char line[3 * 64 + 8];
  for (int y = 0; y < 64; y++) {
    int n = 0;
    for (int x = 0; x < 64; x++) {
      int c = y * 64 + x;
      char ch = kClsLetter[cls[c]];
      if (IsWallClass(cls[c]) && !IsWallAttr(attr[c]))
        ch = 'w';
      line[n++] = ch;
    }
    line[n++] = ' ', line[n++] = '|', line[n++] = ' ';
    for (int x = 0; x < 64; x++) {
      int hgt = g_hmap[y * 64 + x];
      line[n++] = hgt ? (char)('0' + (hgt / 8 > 9 ? 9 : hgt / 8)) : '.';
    }
    line[n] = 0;
    Hd3d_Log("  %2d %s", y, line);
  }
  Hd3d_Log("  collision types (hex per tile):");
  for (int y = 0; y < 64; y++) {
    char hex[64 * 2 + 1];
    for (int x = 0; x < 64; x++)
      snprintf(hex + x * 2, 3, "%02x", attr[y * 64 + x]);
    Hd3d_Log("  %2d %s", y, hex);
  }
  // to fix a tile: copy its number to hd3d_tiles.txt with the right class
  for (int l = 0; l < 2; l++) {
    const uint16 *bg = l ? dung_bg1 : dung_bg2;
    Hd3d_Log("  %s tile numbers, each followed by its class letter (from hd3d_tiles.txt or the seed, ? = never seen):",
             l ? "BG1" : "BG2");
    for (int y = 0; y < 64; y++) {
      char row[64 * 4 + 1];
      for (int x = 0; x < 64; x++) {
        int t = bg[y * 64 + x] & 0x3ff;
        int k = g_tile_override[t] ? g_tile_override[t] : g_tile_cls[t];
        snprintf(row + x * 4, 5, "%03x%c", t, k ? kClsLetter[k - 1] : '?');
      }
      Hd3d_Log("  %2d %s", y, row);
    }
  }
}

// cgram index of room pixel (wx, wy) as shown: BG1 over BG2, or in rooms
// with BG1 on the sub screen only, BG1 through BG2's see-through pixels
static int RoomPixel(Ppu *ppu, int wx, int wy) {
  int c = ((wy >> 3) & 63) * 64 + ((wx >> 3) & 63);
  int col = wx & 7, row = wy & 7;
  if (!(ppu->screenEnabled[0] & 1)) {
    int p = TileWordPixel(ppu, 1, dung_bg2[c], col, row);
    return p || !(ppu->screenEnabled[1] & 1) ? p : TileWordPixel(ppu, 0, dung_bg1[c], col, row);
  }
  int p = TileWordPixel(ppu, 0, dung_bg1[c], col, row);
  return p ? p : TileWordPixel(ppu, 1, dung_bg2[c], col, row);
}

static bool IsMaskedClass(int c) {
  return c >= kCls_Rail;   // rails, furniture, pots, blocks, statues, torches
}

// Object tiles are drawn with a bit of floor around the object (behind a
// pillar, the corners of a pot), and the whole 8x8 tile stood up with it.
// As when reading a sprite's silhouette, the floor's colors are flooded from
// the real floor into the object tiles: what the flood reaches stays flat,
// the object (its outline, and everything the outline encloses) stands up.
//
// Then each pixel column of the object is split the 3/4 way: its bottom
// `h` rows are the face, painted standing up, and the rows above them are
// the top seen from above. Only the footprint (the column minus the face
// rows) is raised, so the top shows the object's top and not the floor
// north of it; a column too short for both keeps a 4 pixel deep footprint
// and a lower face.
// collision of a solid object (pots, columns, statues): anything but the
// floor, water, holes, stairs, ledges and floor rupees (0x60, walked through)
static bool IsFootAttr(uint8 a) {
  return a != 0x00 && a != 0x08 && a != 0x09 && !(a >= 0x1c && a <= 0x1f) && !(a >= 0x28 && a <= 0x2b) && a != 0x60;
}

static void BuildPixelMasks(Ppu *ppu, const uint8 *cls, const uint8 *attr) {
  uint32 hash = 2166136261u;
  for (int i = 0; i < 64 * 64; i++)
    hash = (hash ^ dung_bg2[i] ^ (uint32)dung_bg1[i] << 16 ^ (uint32)g_hmap[i] << 8 ^ (uint32)g_hfloor[i] << 24) * 16777619u;
  hash ^= ppu->screenEnabled[0] & 1;
  // built when the room's tiles change, and again half a second later: the
  // room's graphics may still be loading on the first frames (video memory
  // itself is not hashed, animated tiles change it all the time)
  static int again;
  if (hash != g_mask_hash)
    g_mask_hash = hash, again = 30;
  else if (!again || --again)
    return;

  memset(g_partial, 0, sizeof(g_partial));
  memset(g_pcover, 0, sizeof(g_pcover));
  int partial = 0;
  for (int c = 0; c < 64 * 64; c++) {
    int t = (g_hlayer[c] ? dung_bg1 : dung_bg2)[c] & 0x3ff;
    if (g_hmap[c] > g_hfloor[c] && IsMaskedClass(cls[c]) && !g_tile_full[t])
      g_partial[c] = 1, partial++;
  }
  if (!partial)
    return;
  // floor colors: at least 0.5% of the floor's pixels. Only the floor
  // patterns count (tiles repeated over at least 12 flat cells), not the
  // flat things that are drawn once or twice (unknown objects, stairs,
  // doors): their colors made the flood eat the columns
  static uint16 uses[0x400];
  memset(uses, 0, sizeof(uses));
  for (int c = 0; c < 64 * 64; c++)
    if (g_hmap[c] == g_hfloor[c])
      uses[(g_hlayer[c] ? dung_bg1 : dung_bg2)[c] & 0x3ff]++;
  static uint32 count[128];
  memset(count, 0, sizeof(count));
  uint32 total = 0;
  for (int c = 0; c < 64 * 64; c++) {
    if (g_hmap[c] != g_hfloor[c] || uses[(g_hlayer[c] ? dung_bg1 : dung_bg2)[c] & 0x3ff] < 12)
      continue;
    int wx = (c & 63) * 8, wy = (c >> 6) * 8;
    for (int k = 0; k < 64; k++)
      count[RoomPixel(ppu, wx + (k & 7), wy + (k >> 3)) & 127]++, total++;
  }
  bool floor_color[128];
  for (int i = 0; i < 128; i++)
    floor_color[i] = total && count[i] * 200 >= total;
  floor_color[0] = true;   // see-through: the backdrop

  static uint32 queue[512 * 512];
  int qn = 0;
  for (int c = 0; c < 64 * 64; c++) {
    if (!g_partial[c])
      continue;
    int wx = (c & 63) * 8, wy = (c >> 6) * 8;
    for (int k = 0; k < 64; k++) {
      int x = wx + (k & 7), y = wy + (k >> 3), i = y * 512 + x;
      g_praise[i] = (uint8)(g_hmap[c] - g_hfloor[c]);   // above its floor
      g_pbox[i] = 0;
      g_pcol[i] = (uint8)RoomPixel(ppu, x, y);
    }
  }
  // seeds: floor-colored object pixels next to the flat floor
  static const int kDx[4] = { 1, -1, 0, 0 }, kDy[4] = { 0, 0, 1, -1 };
  for (int c = 0; c < 64 * 64; c++) {
    if (!g_partial[c])
      continue;
    int wx = (c & 63) * 8, wy = (c >> 6) * 8;
    for (int k = 0; k < 64; k++) {
      int x = wx + (k & 7), y = wy + (k >> 3), i = y * 512 + x;
      if (!floor_color[g_pcol[i] & 127])
        continue;
      for (int d = 0; d < 4; d++) {
        int nx = (x + kDx[d]) & 511, ny = (y + kDy[d]) & 511;
        int nc = (ny >> 3) * 64 + (nx >> 3);
        if (!g_partial[nc] && g_hmap[nc] == g_hfloor[nc]) {
          g_praise[i] = 0, queue[qn++] = (uint32)i;
          break;
        }
      }
    }
  }
  for (int q = 0; q < qn; q++) {
    int x = queue[q] & 511, y = queue[q] >> 9;
    for (int d = 0; d < 4; d++) {
      int nx = (x + kDx[d]) & 511, ny = (y + kDy[d]) & 511, ni = ny * 512 + nx;
      if (g_partial[(ny >> 3) * 64 + (nx >> 3)] && g_praise[ni] && floor_color[g_pcol[ni] & 127])
        g_praise[ni] = 0, queue[qn++] = (uint32)ni;
    }
  }
  // Objects with solid collision stand up as a box at the front of their
  // collision tiles, as deep as the object is wide (a pot 32x32, a column
  // 16x16): the collision runs further north than the object is deep. The
  // drawing above the box's front is its art: the lower part stands up as
  // the face, the rest lies on the top (see ShadeWall). The rest of the
  // drawing (above the box, a shadow below it) would lie flat on the floor
  // as a copy: it is covered with the floor beside the object (g_pcover).
  typedef struct BoxRun { uint8 cx, y0, y1, f0, f1, k; } BoxRun;   // cells y0..y1-1, collision f0..f1
  static BoxRun runs[kMaxBoxes];
  int nruns = 0;
  for (int cx = 0; cx < 64; cx++) {
    int cy = 0;
    while (cy < 64) {
      int c = cy * 64 + cx;
      if (!g_partial[c]) {
        cy++;
        continue;
      }
      int y0 = cy, k = cls[c];
      while (cy < 64 && g_partial[cy * 64 + cx] && cls[cy * 64 + cx] == k)
        cy++;
      int f0 = -1, f1 = -1;
      for (int y = y0; y < cy; y++)
        if (IsFootAttr(attr[y * 64 + cx])) {
          if (f0 < 0) f0 = y;
          f1 = y;
        }
      if (f1 >= 0 && nruns < kMaxBoxes)
        runs[nruns++] = (BoxRun){ (uint8)cx, (uint8)y0, (uint8)cy, (uint8)f0, (uint8)f1, (uint8)k };
    }
  }
  for (int n = 0; n < nruns; n++) {
    const BoxRun *b = &runs[n];
    // width: the neighbouring box columns with the same front and class
    int cx0 = b->cx, cx1 = b->cx;
    for (int dir = -1; dir <= 1; dir += 2) {
      for (int cx = b->cx + dir; cx >= 0 && cx < 64; cx += dir) {
        bool found = false;
        for (int m = 0; m < nruns && !found; m++)
          found = runs[m].cx == cx && runs[m].f1 == b->f1 && runs[m].k == b->k;
        if (!found) break;
        if (dir < 0) cx0 = cx; else cx1 = cx;
      }
    }
    int w = cx1 - cx0 + 1;
    // depth: what the drawing leaves after the face (a long barrier is long),
    // at least the width (a column is as deep as it is wide), at most the
    // collision (a pot's drawing is taller than it is deep)
    int front = (b->f1 + 1) * 8;
    int hmax = g_hmap[b->f1 * 64 + b->cx] - g_hfloor[b->f1 * 64 + b->cx];
    int depth = front - b->y0 * 8 - hmax;
    if (depth < w * 8) depth = w * 8;
    if (depth > front - b->f0 * 8) depth = front - b->f0 * 8;
    int foot_top = front - depth;
    if (foot_top < b->y0 * 8) foot_top = b->y0 * 8, depth = front - foot_top;
    // The drawing is every row of the run's cells. Not from its first object
    // pixel: the flood eats the top of a column that shares the floor's
    // colors, and the few rows left were stretched over the whole height.
    // A chair: the front 55% of its depth is the seat, at 45% of the height;
    // the back behind it stands full height. Its tops weigh less: a throne's
    // drawing is mostly the seat front and the back's face (see ShadeWall)
    ObjBox *bx = &g_boxes[n];
    bool chair = b->k == kCls_Chair;
    bx->x0 = (int16)(cx0 * 8), bx->w = (int16)(w * 8), bx->depth = (int16)depth;
    bx->seat_d = chair ? (uint8)(depth * 55 / 100) : 0;
    bx->seat_h = chair ? (uint8)(hmax * 45 / 100) : 0;
    bx->kt = chair ? 0.35f : 1.0f;
    bx->k = hmax > 0 ? (front - b->y0 * 8) / (hmax + bx->kt * depth) : 1.0f;
    for (int px = b->cx * 8; px < b->cx * 8 + 8; px++) {
      for (int r = b->y0 * 8; r < b->y1 * 8; r++) {
        int i = r * 512 + px;
        bool in = r >= foot_top && r < front;
        int hgt = front - 1 - r < bx->seat_d ? bx->seat_h : hmax;
        g_praise[i] = in ? (uint8)hgt : 0;
        g_pdown[i] = in ? (uint8)(front - 1 - r) : 0;
        g_pbox[i] = in ? (uint16)(n + 1) : 0;
        if (in)
          continue;
        // cover: the floor 16, 32... pixels to the side (floor patterns
        // repeat every 16), on whichever side reaches plain floor first
        for (int k = 1; k <= 6 && !g_pcover[i]; k++) {
          for (int dir = -1; dir <= 1 && !g_pcover[i]; dir += 2) {
            int sx = (px + dir * 16 * k) & 511, sc = (r >> 3) * 64 + (sx >> 3);
            if (!g_partial[sc] && g_hmap[sc] == g_hfloor[sc])
              g_pcover[i] = (int8)(dir * k);
          }
        }
      }
    }
  }
  int boxes = nruns;
  // the others: 3/4 split of each column of object pixels
  int raised = 0;
  for (int x = 0; x < 512; x++) {
    int y = 0;
    while (y < 512) {
      int i = y * 512 + x;
      if (!g_partial[(y >> 3) * 64 + (x >> 3)] || !g_praise[i] || g_pbox[i]) {
        y++;
        continue;
      }
      int y0 = y, h = 0;
      while (y < 512 && g_partial[(y >> 3) * 64 + (x >> 3)] && g_praise[y * 512 + x] && !g_pbox[y * 512 + x]) {
        if (g_praise[y * 512 + x] > h) h = g_praise[y * 512 + x];
        y++;
      }
      int len = y - y0, depth = len - h;
      if (depth < 4) {
        depth = len < 4 ? len : 4;
        h = len - depth;
      }
      for (int r = y0; r < y; r++) {
        int ri = r * 512 + x;
        g_praise[ri] = r >= y - depth && h > 0 ? (uint8)h : 0;
        g_pdown[ri] = (uint8)(y - 1 - r);
        raised += g_praise[ri] != 0;
      }
    }
  }
  int colors = 0;
  for (int i = 1; i < 128; i++)
    colors += floor_color[i];
  Hd3d_Log("object masks (room %d): %d cells, %d box columns, %d raised pixels (split), %d floor colors",
           dungeon_room_index, partial, boxes, raised, colors);
}

// Two floor levels, drawn two ways:
// - on two layers: the upper floor on BG2, the only layer on the main
//   screen, the lower one on BG1, seen through BG2's see-through tiles
//   (those cells have collision 0x1c in the BG2 table, their own collision
//   is in BG1's). A cell is lower where BG2 has a hole;
// - on one layer (the castle lobby): the upper floor ends in a ledge
//   (collision 0x28, the lip you jump down from) above a cliff drawn as a
//   north wall. The upper floor is what is reached from the cells north of
//   the ledges without crossing a wall, a ledge or stairs.
// Either way the cliffs (lower walls just south of the upper floor) set the
// height: the upper floor is raised by the commonest cliff height and the
// cliffs are made exactly that tall. Stairs between the two are a ramp.
//
// When BG1 is not on the main screen it only shows through BG2's holes, so
// elsewhere only BG2 counts (BG1 there is hidden: walls under the floor).
static bool Bg2Only(Ppu *ppu) {
  return !(ppu->screenEnabled[0] & 1);
}

static void FindHoles(Ppu *ppu) {
  memset(g_lower, 0, sizeof(g_lower));
  if (!Bg2Only(ppu) || !(ppu->screenEnabled[1] & 1))
    return;
  for (int i = 0; i < 64 * 64; i++)
    g_lower[i] = dung_bg2_attr_table[i] == 0x1c;
}

static bool IsStairsAttr(uint8 a) {
  return a >= 0x1d && a <= 0x1f;
}

static bool IsLedgeAttr(uint8 a) {
  return a >= 0x28 && a <= 0x2b;
}

static void FindUpper(const uint8 *attr, const uint8 *cls) {
  memset(g_upper, 0, sizeof(g_upper));
  int holes = 0;
  for (int i = 0; i < 64 * 64; i++)
    holes += g_lower[i];
  if (holes) {
    for (int i = 0; i < 64 * 64; i++)
      g_upper[i] = !g_lower[i];
    g_two_levels = true;
    return;
  }
  // one layer: flood from the cells north of the ledges
  static uint16 queue[64 * 64];
  int qn = 0, walkable = 0;
  #define BARRIER(i) (IsWallClass(cls[i]) || IsWallAttr(attr[i]) || IsLedgeAttr(attr[i]) || IsStairsAttr(attr[i]))
  for (int i = 0; i < 64 * 64; i++) {
    walkable += !BARRIER(i);
    if (attr[i] == 0x28 && i >= 64 && !BARRIER(i - 64) && !g_upper[i - 64])
      g_upper[i - 64] = 1, queue[qn++] = (uint16)(i - 64);
  }
  for (int q = 0; q < qn; q++) {
    int x = queue[q] & 63, y = queue[q] >> 6;
    static const int kDx[4] = { 1, -1, 0, 0 }, kDy[4] = { 0, 0, 1, -1 };
    for (int d = 0; d < 4; d++) {
      int nx = x + kDx[d], ny = y + kDy[d];
      if (nx < 0 || nx > 63 || ny < 0 || ny > 63)
        continue;
      int n = ny * 64 + nx;
      if (!g_upper[n] && !BARRIER(n))
        g_upper[n] = 1, queue[qn++] = (uint16)n;
    }
  }
  #undef BARRIER
  // the flood leaked around the ledges (the "upper" floor is most of the
  // room) or found nothing worth raising: one level
  if (qn < 8 || qn * 10 > walkable * 7) {
    memset(g_upper, 0, sizeof(g_upper));
    qn = 0;
  }
  g_two_levels = qn > 0;
}

static int LevelHeight(const uint8 *cls) {
  int hist[9] = { 0 };
  for (int cx = 0; cx < 64; cx++) {
    for (int cy = 1; cy < 64; cy++) {
      int c = cy * 64 + cx;
      if (g_upper[c] || !g_upper[c - 64] || !IsWallClass(cls[c]) || cls[c] == kCls_Ceiling)
        continue;
      int len = 0;
      while (cy < 64 && !g_upper[cy * 64 + cx] && IsWallClass(cls[cy * 64 + cx]))
        len++, cy++;
      hist[len > 8 ? 8 : len]++;
    }
  }
  int best = 3;
  for (int k = 2; k <= 6; k++)
    if (hist[k] > hist[best]) best = k;
  return best * 8;
}

// an east/west wall's cell: floor beside it, through at most 6 wall cells
// (flat walkable wall tiles included), to the east or the west; a north
// wall reaches its door's opening only further along, and a door's opening
// (collision 0x80-0x9f) does not count: the wall around a door is no side wall
static bool FloorBeside(const uint8 *wall, const uint8 *solid, const uint8 *attr, int x, int y) {
  for (int dir = -1; dir <= 1; dir += 2) {
    int k = x + dir, steps = 0;
    while (k >= 0 && k < 64 && wall[y * 64 + k] && steps < 7)
      k += dir, steps++;
    if (k >= 0 && k < 64 && steps < 7 && !solid[y * 64 + k] && !(attr[y * 64 + k] >= 0x80 && attr[y * 64 + k] <= 0x9f))
      return true;
  }
  return false;
}

static void BuildHeightMap(void) {
  g_gmask = 63, g_gshift = 6, g_grid_out = false;
  // the table of the layer Link is on, as the game's tile detection reads it
  const uint8 *link_attr = dung_bg2_attr_table + (link_is_on_lower_level ? 0x1000 : 0);
  if (!g_tiles_ready)
    SeedTileClasses();
  if (g_room_id != dungeon_room_index && main_module_index == 7 && submodule_index == 0)
    CaptureRoomObjects();
  bool objects = g_room_id == dungeon_room_index && g_n_room_objs > 0;
  Ppu *ppu = g_zenv.ppu;
  FindHoles(ppu);
  bool bg2_only = Bg2Only(ppu);
  // each cell's collision and class: of the layer it shows when BG1 is
  // only seen through BG2's holes, else of Link's layer and both layers
  uint8 attr[64 * 64];
  for (int i = 0; i < 64 * 64; i++)
    attr[i] = !bg2_only ? link_attr[i] : g_lower[i] ? dung_bg1_attr_table[i] : dung_bg2_attr_table[i];
  uint8 cls[64 * 64];
  int cells = 0;
  for (int i = 0; i < 64 * 64; i++) {
    cls[i] = (uint8)CellClass(i, objects, &g_hlayer[i], !bg2_only ? -1 : g_lower[i] ? 1 : 0);
    // a solid tile the seed calls floor, drawn here by furniture: its own
    // class (the thrones' tiles are floor in most other rooms, and the wall
    // rule below made them 32 pixel walls)
    if (cls[i] == kCls_Floor && objects && IsFootAttr(attr[i])) {
      for (int l = 0; l < 2; l++) {
        int o = g_tile_obj[l][i], t = (l ? dung_bg1 : dung_bg2)[i] & 0x3ff;
        if ((bg2_only && l != (g_lower[i] ? 1 : 0)) || !o || g_tile_override[t] ||
            !IsMaskedClass(g_room_objs[o - 1].cls))
          continue;
        cls[i] = g_room_objs[o - 1].cls, g_hlayer[i] = (uint8)l;
        break;
      }
    }
    // decorations drawn on a wall (shelves, the pot rack, bars...) are wall
    if (cls[i] == kCls_Floor && IsWallAttr(attr[i]))
      cls[i] = kCls_Wall;
    // door openings (collision 0x80-0x8f, 0xf0 and up): walked through, so
    // flat; the wall around them still stands
    if (IsWallClass(cls[i]) && (attr[i] >= 0x80 && attr[i] <= 0x8f || attr[i] >= 0xf0))
      cls[i] = kCls_Floor;
    // The fortune teller's table (T3 0x54: curtain, counter and crystal ball,
    // room 290): its counter tiles are seeded wall (16 px) and the ball block
    // (24 px), and she sits right behind them: only her hat showed. In 2D the
    // counter is a low 3/4 drawing she shows above: a 12 px counter, a 10 px ball
    for (int l = 0; l < 2 && objects; l++) {
      int o = g_tile_obj[l][i], t = (l ? dung_bg1 : dung_bg2)[i] & 0x3ff;
      if (!o || g_room_objs[o - 1].code != (kHd3d_ObjSubtype3 | 0x54) || g_tile_override[t])
        continue;
      if (t == 0x0e4 || t == 0x0e5)
        cls[i] = kCls_Small, g_hlayer[i] = (uint8)l;
      else if ((t >= 0x16b && t <= 0x16c) || (t >= 0x17b && t <= 0x17d) || (t >= 0x18b && t <= 0x18d) ||
               t == 0x1b2 || t == 0x140 || t == 0x141)
        cls[i] = kCls_Furniture, g_hlayer[i] = (uint8)l;
      break;
    }
  }
  // Chest platforms (T1 0xdc, also the throne room's dais): the rectangle of
  // the tiles it drew is raised kPlatformH. Its rim and corner trims are its
  // edge, flat on top; its front row stays a wall (as tall as the raise, the
  // art standing up as its face); the stairs in it are a ramp (below)
  uint8 plat[64 * 64];
  memset(plat, 0, sizeof(plat));
  for (int o = 0; objects && o < g_n_room_objs; o++) {
    if (g_room_objs[o].code != (kHd3d_ObjSubtype1 | 0xdc))
      continue;
    int x0 = 64, y0 = 64, x1 = -1, y1 = -1;
    for (int i = 0; i < 64 * 64; i++) {
      if (g_tile_obj[0][i] != o + 1 && g_tile_obj[1][i] != o + 1)
        continue;
      int x = i & 63, y = i >> 6;
      x0 = IntMin(x0, x), x1 = IntMax(x1, x), y0 = IntMin(y0, y), y1 = IntMax(y1, y);
      if (cls[i] == kCls_Small)
        cls[i] = kCls_Floor;   // the rim, the trims and the steps
    }
    for (int y = y0; y <= y1; y++)
      for (int x = x0; x <= x1; x++)
        plat[y * 64 + x] = 1;
  }
  FindUpper(attr, cls);
  bool two = g_two_levels;
  g_level_h = two ? LevelHeight(cls) : 0;
  bool holes = false;
  for (int i = 0; i < 64 * 64 && !holes; i++)
    holes = g_lower[i];
  // Upper floor edges over a hole are drawn as walls (the ledge lips, 0x28-
  // 0x2b, and the solid corners between them): they are the upper floor's
  // rim, flat at its height, and the drop below them is its side
  if (holes) {
    uint8 rim[64 * 64];
    for (int i = 0; i < 64 * 64; i++) {
      rim[i] = 0;
      if (!g_upper[i] || !IsWallClass(cls[i]) || cls[i] == kCls_Ceiling)
        continue;
      int x = i & 63, y = i >> 6;
      bool ledge_n = false, lower_n = false;
      for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
          int nx = x + dx, ny = y + dy;
          if ((dx | dy) == 0 || nx < 0 || nx > 63 || ny < 0 || ny > 63)
            continue;
          int n = ny * 64 + nx;
          lower_n |= g_lower[n];
          ledge_n |= (dx == 0 || dy == 0) && IsLedgeAttr(attr[n]);
        }
      rim[i] = IsLedgeAttr(attr[i]) || (IsWallAttr(attr[i]) && ledge_n && lower_n);
    }
    for (int i = 0; i < 64 * 64; i++)
      if (rim[i])
        cls[i] = kCls_Floor;
  }
  // Wall tiles: the wall objects' tiles. Only the top rows of a north wall
  // are solid for the game; its painted face below them is walkable, but it
  // is part of the wall and stands up with it. A run of wall tiles with no
  // solid tile at all (a doorway) stays flat. The ceiling (the dark void
  // above walls) does not count toward a wall's height: it becomes a flat
  // dark top at the height of the wall in front of it.
  uint8 wall[64 * 64], ceil[64 * 64], solid[64 * 64], side[64 * 64];
  memset(side, 0, sizeof(side));
  for (int i = 0; i < 64 * 64; i++) {
    ceil[i] = cls[i] == kCls_Ceiling;
    wall[i] = IsWallClass(cls[i]) && !ceil[i];
    solid[i] = wall[i] || ceil[i];
  }

  memset(g_hmap, 0, sizeof(g_hmap));
  memset(g_hfold, 0, sizeof(g_hfold));
  memset(g_hartw, 0, sizeof(g_hartw));
  memset(g_hbase, 0, sizeof(g_hbase));
  for (int cx = 0; cx < 64; cx++) {
    int cy = 0;
    while (cy < 64) {
      int c = cy * 64 + cx;
      if (wall[c]) {
        int y0 = cy;
        bool any_solid = false, touches_upper = false;
        int beside = 0;   // rows with floor to the east or west
        while (cy < 64 && wall[cy * 64 + cx] && g_upper[cy * 64 + cx] == g_upper[c]) {
          any_solid |= IsWallAttr(attr[cy * 64 + cx]);
          beside += FloorBeside(wall, solid, attr, cx, cy);
          for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) {
              int nx = cx + dx, ny = cy + dy;
              if (nx >= 0 && nx < 64 && ny >= 0 && ny < 64)
                touches_upper |= g_upper[ny * 64 + nx];
            }
          cy++;
        }
        if (!any_solid)
          continue;   // a doorway: walkable all the way
        bool floor_n = y0 > 0 && !solid[(y0 - 1) * 64 + cx];
        bool floor_s = cy < 64 && !solid[cy * 64 + cx];
        int hgt = (cy - y0) * 8;
        int fold = 1, base = cy;
        if (two && !g_upper[c] && y0 > 0 && g_upper[(y0 - 1) * 64 + cx]) {
          hgt = g_level_h;                 // the cliff up to the upper floor
        } else if (holes && !g_upper[c] && touches_upper) {
          hgt = g_level_h, fold = false;   // the pit's other walls: up to the rim
        } else if (cy - y0 > 6 && beside * 2 >= cy - y0) {
          // east and west walls: long runs with floor beside them, folded
          // sideways (below); a north wall with walkable face tiles under it
          // runs as long, but has wall on both sides
          hgt = 32, fold = false;
          for (int y = y0; y < cy; y++)
            side[y * 64 + cx] = 1;
        } else if (floor_n && !floor_s && cy - y0 >= 6) {
          // a deep south wall (around a south door): it stands as tall as the
          // side walls, its art folded onto its north face (the rows by the
          // floor at its foot)
          hgt = 32, fold = 2, base = y0;
          for (int y = y0; y < cy; y++)
            g_hartw[y * 64 + cx] = (uint8)IntMin((cy - y0) * 8, 64);
        } else if (floor_n && !floor_s) {
          hgt = 16, fold = false;          // south wall: we look at its top
        } else if (!floor_s) {
          if (hgt > 32) hgt = 32;          // side walls (run to the next wall)
        }
        if (hgt > kWallMax) hgt = kWallMax;
        for (int y = y0; y < cy; y++)
          g_hmap[y * 64 + cx] = (uint8)hgt, g_hfold[y * 64 + cx] = (uint8)fold, g_hbase[y * 64 + cx] = (uint8)base;
        cells += cy - y0;
        continue;
      }
      int k = cls[c];
      if (k != kCls_Floor && !IsWallClass(k)) {
        // an object: as tall as its class (or its depth, if smaller)
        int y0 = cy;
        while (cy < 64 && cls[cy * 64 + cx] == k && g_upper[cy * 64 + cx] == g_upper[c])
          cy++;
        int hgt = (cy - y0) * 8;
        if (hgt > kClsHeight[k]) hgt = kClsHeight[k];
        for (int y = y0; y < cy; y++)
          g_hmap[y * 64 + cx] = (uint8)hgt, g_hfold[y * 64 + cx] = 1, g_hbase[y * 64 + cx] = (uint8)cy;
        cells += cy - y0;
        continue;
      }
      cy++;
    }
  }
  // East and west walls: in 2D their face is painted as the columns next to
  // the floor, so it folds up sideways like a north wall's: a face point z
  // up shows the art z pixels from the face, the top the art shifted by the
  // height. Each row's run of such cells faces the floor beside it.
  memset(g_hfoldx, 0, sizeof(g_hfoldx));
  memset(g_hbasex, 0, sizeof(g_hbasex));
  for (int cy = 0; cy < 64; cy++) {
    int cx = 0;
    while (cx < 64) {
      if (!side[cy * 64 + cx]) {
        cx++;
        continue;
      }
      int x0 = cx;
      while (cx < 64 && side[cy * 64 + cx] && g_hmap[cy * 64 + cx] == g_hmap[cy * 64 + x0])
        cx++;
      // open: flat and not ceiling (walkable wall tiles of a doorway stay
      // flat but are still wall class)
      #define OPEN(n) (!g_hmap[n] && !ceil[n])
      bool floor_e = cx < 64 && OPEN(cy * 64 + cx), floor_w = x0 > 0 && OPEN(cy * 64 + x0 - 1);
      #undef OPEN
      if (!floor_e && !floor_w)
        continue;
      if (floor_e && floor_w)
        floor_e = x0 + cx < 64;   // a free-standing wall: its face looks toward the room's middle
      // all of the run's art (up to twice the height) goes on the face, so
      // the top shows what lies beyond the wall (the dark ceiling), as a
      // north wall's top does
      int artw = IntMax(IntMin((cx - x0) * 8, 2 * g_hmap[cy * 64 + x0]), g_hmap[cy * 64 + x0]);
      for (int x = x0; x < cx; x++)
        g_hfoldx[cy * 64 + x] = floor_e ? 1 : 2, g_hbasex[cy * 64 + x] = (uint8)(floor_e ? cx : x0),
        g_hartw[cy * 64 + x] = (uint8)artw;
    }
  }
  // ceilings: flat and dark, as high as the wall next to them (south first)
  for (int cx = 0; cx < 64; cx++) {
    int cy = 0;
    while (cy < 64) {
      if (!ceil[cy * 64 + cx]) {
        cy++;
        continue;
      }
      int y0 = cy;
      while (cy < 64 && ceil[cy * 64 + cx])
        cy++;
      int hgt = 0;
      if (cy < 64 && wall[cy * 64 + cx])
        hgt = g_hmap[cy * 64 + cx];
      else if (y0 > 0 && wall[(y0 - 1) * 64 + cx])
        hgt = g_hmap[(y0 - 1) * 64 + cx];
      for (int y = y0; y < cy; y++)
        g_hmap[y * 64 + cx] = (uint8)hgt, g_hfold[y * 64 + cx] = 0;
      cells += cy - y0;
    }
  }
  // the upper floor and everything on it; stairs down from it are a ramp
  uint8 floor_h[64 * 64];
  for (int i = 0; i < 64 * 64; i++)
    floor_h[i] = two && g_upper[i] ? (uint8)g_level_h : 0;
  // One layer with ledges: the flood that found the upper floor stops at
  // walls, so the walls around it stood on the lower floor, their tops level
  // with the upper floor. A wall (or flat walkable wall tile, or ceiling)
  // whose floor across walls (within 8: south if it finds one, else east or
  // west, else north) is upper stands on the upper floor; the cliff below a
  // ledge reaches the lower floor first.
  if (two && !holes) {
    static const int kDx[4] = { 0, 1, -1, 0 }, kDy[4] = { 1, 0, 0, -1 };
    for (int i = 0; i < 64 * 64; i++) {
      if (g_upper[i] || !solid[i])
        continue;   // walls and the ceilings above them
      // south decides when it finds floor (a north wall beside a door's
      // opening looks onto the floor in front of it), else the nearest
      int x = i & 63, y = i >> 6, best = 99, up = 0;
      for (int d = 0; d < 4; d++) {
        if ((d == 1 || d == 3) && best != 99)
          break;   // south found it, or east/west did (north is the last resort)
        for (int s = 1; s <= 8 && s < best; s++) {
          int nx = x + kDx[d] * s, ny = y + kDy[d] * s;
          if (nx < 0 || nx > 63 || ny < 0 || ny > 63)
            break;
          int n = ny * 64 + nx;
          if (!solid[n]) {
            best = s, up = g_upper[n];
            break;
          }
        }
      }
      if (up)
        floor_h[i] = (uint8)g_level_h;
    }
  }
  if (two) {
    for (int cx = 0; cx < 64; cx++) {
      for (int cy = 1; cy < 64; cy++) {
        int c = cy * 64 + cx;
        if (g_upper[c] || !g_upper[c - 64] || !IsStairsAttr(attr[c]))
          continue;
        int y0 = cy, n = 0;
        while (cy < 64 && IsStairsAttr(attr[cy * 64 + cx]))
          n++, cy++;
        for (int k = 0; k < n; k++) {
          int r = (y0 + k) * 64 + cx;
          floor_h[r] = (uint8)(g_level_h * (n - k) / (n + 1));
          g_hmap[r] = 0;   // a step, not a wall
        }
      }
    }
  }
  // the platforms' raise; their stairs (collision 0x22) climb it as a ramp
  g_raised = two;
  for (int cx = 0; cx < 64; cx++) {
    for (int cy = 0; cy < 64; cy++) {
      int c = cy * 64 + cx;
      if (!plat[c] || wall[c])
        continue;   // the front row: its wall already reaches the top
      g_raised = true;
      if (attr[c] != 0x22) {
        floor_h[c] = (uint8)(floor_h[c] + kPlatformH);
        continue;
      }
      int y0 = cy, n = 0;
      while (cy < 64 && plat[cy * 64 + cx] && attr[cy * 64 + cx] == 0x22)
        n++, cy++;
      for (int k = 0; k < n; k++) {
        int r = (y0 + k) * 64 + cx;
        floor_h[r] = (uint8)(floor_h[r] + kPlatformH * (n - k) / (n + 1));
        g_hmap[r] = 0;
      }
      cy--;
    }
  }
  // Bridges: a narrow strip of upper floor (10 tiles at most) with holes at
  // both ends, across or along, and the lower floor walkable under it (BG1's
  // collision): an 8 pixel deck, open below, so the lower level passes
  // under it. Cells with walls under them stay solid: the supports.
  memset(g_hbot, 0, sizeof(g_hbot));

  if (holes && g_level_h > 8) {
    for (int i = 0; i < 64 * 64; i++) {
      uint8 below = dung_bg1_attr_table[i];
      if (!g_upper[i] || !(below == 0x00 || below == 0x09))
        continue;
      int x = i & 63, y = i >> 6;
      bool bridge = false;
      for (int axis = 0; axis < 2 && !bridge; axis++) {
        int dx = axis ? 1 : 0, dy = axis ? 0 : 1, len = 1;
        bool ends = true;
        for (int dir = -1; dir <= 1; dir += 2) {
          int nx = x + dir * dx, ny = y + dir * dy;
          while (nx >= 0 && nx < 64 && ny >= 0 && ny < 64 && g_upper[ny * 64 + nx])
            nx += dir * dx, ny += dir * dy, len++;
          ends &= nx >= 0 && nx < 64 && ny >= 0 && ny < 64 && g_lower[ny * 64 + nx];
        }
        bridge = ends && len <= 10;
      }
      if (bridge)
        g_hbot[i] = (uint8)(g_level_h - 8);
    }
  }
  g_holes_room = holes;
  g_hmax = 0;
  for (int i = 0; i < 64 * 64; i++) {
    int f = floor_h[i];
    g_hfloor[i] = (uint8)f;
    if (f) {
      if (!g_hmap[i])
        g_hfold[i] = 0;   // flat upper floor: its art is under it
      g_hmap[i] = (uint8)(g_hmap[i] + f > 255 ? 255 : g_hmap[i] + f);
    }
    if (g_hmap[i] > g_hmax) g_hmax = g_hmap[i];
  }
  g_stat_wall_cells += cells;
  BuildPixelMasks(ppu, cls, attr);
  if (g_room_dump_request) {
    g_room_dump_request = false;
    if (!objects)
      Hd3d_Log("room dump: no object info for room %d (built for %d)", dungeon_room_index, g_room_id);
    g_log_keep = true;
    RoomDump(attr, cls);
    g_log_keep = false;
  }
}

// --- the forest ---
//
// First outdoor heights: the Lost Woods and Skull Woods only. Each 8x8 cell's
// class comes from its collision and the priority bit of its tile (the part of
// a tree the 2D game draws over Link). From the art (rendered offline, 2026-10-30):
//   canopy  solid, priority: round tree crowns, and the walls of hollow logs
//   arch    walkable, priority: the path inside a log, leaves over a path
//   trunk   solid, no priority: yellow hedges with a scalloped edge, the dark
//           roots under a crown, stumps (small groups with rings on top)
//   small   liftable things: bushes
// Shapes are per pixel: the outline (color 1 of the tile) bounds a floodfill from
// outside, so what remains is the drawing's own silhouette, and the distance to
// its edge rounds it (the outlines inside a crown make its clumps of leaves).
enum { kOw_Floor, kOw_Trunk, kOw_Small, kOw_Canopy, kOw_Arch };
enum { kForestTreeH = 24, kForestMassH = 32, kForestTreeCells = 40 };   // kinds of trunk mass; one this small is a stump
static const char kOwLetters[] = ".TbCA";
enum { kForestPlainFace = 255 };   // g_fband: sides of plain fill, top its own art (a hedge)
enum { kForestStatue = 253 };      // g_fband: a drawing stood up whole: every face shows art row front - z
enum { kForestSmallTree = 254 };   // g_fband: a small tree's dome; below its rim, the roots' art
enum { kSmallTreeR = 16, kSmallTreeRim = 14, kSmallTreeDome = 12, kSmallTreeTrunkR = 10 };
// a small tree is four map16s around its centre, in a 32 pixel block: where the
// centre lies from this map16's top left corner, in pixels; false = not one
// --- the window build (runs on its own thread) ---
// From here to OwBuildJob the window names are the set being built: what is
// drawn meanwhile is not touched. Its inputs (g_job_m16, g_job_ppu, the
// window's place, g_ow_trees_only) are set before the thread starts.
static uint8 g_bk_hmap[kGridMax * kGridMax];
static Ppu g_job_ppu;   // the PPU (VRAM: the tiles' art) when the build started
static uint16 g_job_m16[(kGridMax / 2) * (kGridMax / 2)];
#define g_fw g_bk_fw
#define g_fwc g_bk_fwc
#define g_fwshift g_bk_fwshift
#define g_gmask g_bk_gmask
#define g_gshift g_bk_gshift
#define g_gx0 g_bk_gx0
#define g_gy0 g_bk_gy0
#define g_hmax g_bk_hmax
#define g_hmap g_bk_hmap
#define g_terrain g_bk_terrain
#define g_ftop g_bk_ftop
#define g_fbot g_bk_fbot
#define g_fdown g_bk_fdown
#define g_fband g_bk_fband
#define g_fcov g_bk_fcov
#define g_fgnd g_bk_fgnd
#define g_fgband g_bk_fgband
#define g_fgdown g_bk_fgdown
#define GridCell BkGridCell

static bool SmallTreeCentre(int m, int *cx, int *cy) {
  switch (m) {
  case 0x08c: case 0x0ba: case 0x3c3: *cx = 16, *cy = 16; return true;   // 3c3-3c8: Kakariko's round pink trees
  case 0x08d: case 0x0bb: case 0x3c4: *cx = 0, *cy = 16; return true;
  case 0x096: case 0x020: case 0x3c7: *cx = 16, *cy = 0; return true;
  case 0x097: case 0x021: case 0x3c8: *cx = 0, *cy = 0; return true;
  }
  return false;
}
enum { kForestRim = 28, kForestDome = 16, kForestArchBot = 16, kForestUnderside = 18, kForestOverhang = 10, kForestOutlineD = 10 };
static uint8 g_ow_cls[kGridMax * kGridMax];
static int g_ow_cells;
static bool g_ow_trees_only;     // outside the Lost Woods / Skull Woods: only trees stand (ForestHeightsOn)

// each connected group of trunk cells: a stump if small and away from leaves
static void ForestMassHeights(uint8 *mass_h) {
  static uint16 queue[kGridMax * kGridMax];
  static uint16 group[kGridMax * kGridMax];
  memset(mass_h, 0, g_fwc * g_fwc);
  for (int i = 0; i < g_fwc * g_fwc; i++) {
    if (g_ow_cls[i] != kOw_Trunk || mass_h[i])
      continue;
    int qn = 0, n = 0;
    bool leaves = false;
    mass_h[i] = 1, queue[qn++] = (uint16)i;
    while (qn) {
      int q = queue[--qn], x = q & (g_fwc - 1), y = q >> g_gshift;
      group[n++] = (uint16)q;
      for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
          int nx = x + dx, ny = y + dy;
          if (nx < 0 || nx >= g_fwc || ny < 0 || ny >= g_fwc)
            continue;
          int m = ny * g_fwc + nx;
          leaves |= g_ow_cls[m] == kOw_Canopy || g_ow_cls[m] == kOw_Arch;
          if (g_ow_cls[m] == kOw_Trunk && !mass_h[m])
            mass_h[m] = 1, queue[qn++] = (uint16)m;
        }
      }
    }
    int hgt = !leaves && n <= kForestTreeCells ? kForestTreeH : kForestMassH;
    for (int k = 0; k < n; k++)
      mass_h[group[k]] = (uint8)hgt;
  }
}

static int ForestMap16(int px, int py);
static int OgMap16(int px, int py);
// The map16 of each cell of the forest window, window-relative (y * 128 + x),
// 0xffff = none. The window is g_fw pixels around Link, filled from the
// current area and the continuous world's other areas (OgMap16), so the
// neighbouring areas stand too; the build works window-relative, and its
// results are then turned to world positions & (g_fw - 1) (what the ray caster reads)
static uint16 g_ow_m16[kGridMax * kGridMax];
// 1 = a solid cell drawn over Link that is not a tree (tile 0x40 and up: house
// roofs, the Kakariko gate's posts): it stands like a crown, but on the
// ground, with no overhang (the gate's posts floated 18 pixels up)
static uint8 g_ow_built[kGridMax * kGridMax];
// 1 = a cell of a low hedge wall (Kakariko's garden fences: solid, no
// priority, tiles 100/101 face, 160/161/170/171/176 top). It stands as a
// block of kFenceH with its face on the art's bottom rows
static uint8 g_ow_fence[kGridMax * kGridMax];
enum { kFenceH = 10, kFenceBand = 8 };
static bool IsFenceMap16(int m) {
  switch (m) {
  case 0x3cb: case 0x3cc: case 0x3cd: case 0x3cf: case 0x3d0: case 0x3d1: case 0x3e7: case 0x3ea:
  case 0x3ed: case 0x3ee: case 0x3ef: case 0x3f4: case 0x3f5: case 0x3f6: case 0x41e: case 0x41f:
  case 0x427: case 0x442: case 0x443:
  case 0x422: case 0x423:              // log benches (tiles 106/107/138/139)
  case 0x334: case 0x10a: case 0x29d:  // wooden pole fences (stakes 188/198, 18a/19a, collision 27)
    return true;
  }
  return false;
}
// a bush or a liftable rock (collision 0x50-0x57): a dome over its 16 pixel
// map16, from its middle, whatever the outlines around it
enum { kForestBush = 252, kBushR = 8, kBushRim = 4, kBushDome = 8 };

// a rounded profile: 0 at the edge, 1 from `r` pixels in
static float ForestRound(int dist, int r) {
  float t = dist >= r ? 0.0f : 1.0f - (float)dist / r;
  return sqrtf(1.0f - t * t);
}

// The pixel shapes, from the cell classes and the tiles in video memory. The
// outline of a drawing often lies in cells the game calls walkable, and a
// crown's side lobes in cells without priority, so the classes alone do not
// give the shapes. Instead a flood from the clean floor cells (no outline pixel)
// stops at outlines: what it does not reach is standing. Each region inside
// outlines is then a crown's if it is small and has priority cells (the big
// regions are hedges, which overlap the stairs of a crown's cells), is small,
// mostly in walkable cells and beside priority cells (a crown's side lobes are
// drawn on walkable cells), or is mostly priority cells (a log).
static uint8 g_fin[kFwMax * kFwMax];   // 1 = standing, 2 = and an outline pixel
static uint8 g_fcrown[kFwMax * kFwMax];
static uint32 g_fqueue[kFwMax * kFwMax];
enum { kForestHedgeRegion = 2000 };

static void ForestDistance(uint8 *dist, const uint8 *in) {
  for (int i = 0; i < g_fw * g_fw; i++)
    dist[i] = !in[i] ? 0 : in[i] == 2 ? kForestOutlineD : 255;
  for (int y = 1; y < g_fw; y++)
    for (int x = 1; x < g_fw; x++) {
      int i = y * g_fw + x, a = dist[i - 1] + 1, b = dist[i - g_fw] + 1;
      if (dist[i] > a) dist[i] = (uint8)a;
      if (dist[i] > b) dist[i] = (uint8)b;
    }
  for (int y = (g_fw - 2); y >= 0; y--)
    for (int x = (g_fw - 2); x >= 0; x--) {
      int i = y * g_fw + x, a = dist[i + 1] + 1, b = dist[i + g_fw] + 1;
      if (dist[i] > a) dist[i] = (uint8)a;
      if (dist[i] > b) dist[i] = (uint8)b;
    }
}

static inline bool ForestLeafCell(int x, int y) {
  int k = g_ow_cls[(y >> 3) * g_fwc + (x >> 3)];
  return k == kOw_Canopy || k == kOw_Arch;
}

// A drawing on a pedestal stood up whole (window-relative pixels): the art
// x0..x0+w, y0..y0+ah above a pedestal ph pixels deep under it. The pedestal
// is a block kStatueBase high; the drawing's silhouette (what a flood from the
// art's edge does not reach through non-outline pixels) stands as a 2 pixel
// slab at the pedestal's middle, each column from its lowest to its highest
// art pixel, open below where the column does not reach down (the bird above
// the pole's sides). Its flat copy on the ground is covered (g_fcov).
enum { kStatueBase = 8 };
static void ForestStatue(int x0, int y0, int w, int ah, int ph) {
  Ppu *ppu = &g_job_ppu;
  const uint16 *map8 = GetMap16toMap8Table();
  int base = y0 + ah + ph / 2 - 4;   // the foot of the pole, inside the pedestal's round top
  int H = ah;   // the drawing's own rows: the pedestal's art below them is not part of the slab
  static uint8 sil[64 * 64];         // 0 open, 1 art, 2 outline, 3 reached
  if (w > 64 || H > 64 || base <= y0 + ah)
    return;
  for (int r = 0; r < H; r++)
    for (int c = 0; c < w; c++) {
      int x = x0 + c, y = y0 + r, m = g_ow_m16[(y >> 3) * g_fwc + (x >> 3)];
      uint16 wd = m != 0xffff && m < 0x2000 ? map8[m * 4 + ((g_gy0 + (y >> 3)) & 1) * 2 + ((g_gx0 + (x >> 3)) & 1)] : 0;
      sil[r * 64 + c] = (TileWordPixel(ppu, 1, wd, x & 7, y & 7) & 7) == 1 ? 2 : 1;
    }
  // flood from the top and side edges through non-outline pixels
  static uint16 q[64 * 64];
  int qn = 0;
  for (int r = 0; r < H; r++)
    for (int c = 0; c < w; c++)
      if ((r == 0 || c == 0 || c == w - 1) && sil[r * 64 + c] == 1)
        sil[r * 64 + c] = 3, q[qn++] = (uint16)(r * 64 + c);
  while (qn) {
    int i = q[--qn], r = i >> 6, c = i & 63;
    static const int kDr[4] = { -1, 1, 0, 0 }, kDc[4] = { 0, 0, -1, 1 };
    for (int d = 0; d < 4; d++) {
      int nr = r + kDr[d], nc = c + kDc[d];
      if (nr >= 0 && nr < H && nc >= 0 && nc < w && sil[nr * 64 + nc] == 1)
        sil[nr * 64 + nc] = 3, q[qn++] = (uint16)(nr * 64 + nc);
    }
  }
  // the pedestal
  for (int y = y0 + ah; y < y0 + ah + ph; y++)
    for (int x = x0; x < x0 + w; x++) {
      int i = y * g_fw + x;
      g_ftop[i] = kStatueBase, g_fbot[i] = 0, g_fband[i] = kStatueBase;
      g_fdown[i] = (uint8)(y0 + ah + ph - y - 1);
    }
  // the slab, and the cover over the drawing's flat copy
  for (int c = 0; c < w; c++) {
    int rmin = -1, rmax = -1;
    for (int r = 0; r < H; r++)
      if (sil[r * 64 + c] != 3) {
        if (rmin < 0) rmin = r;
        rmax = r;
        if (y0 + r < y0 + ah)
          g_fcov[(y0 + r) * g_fw + x0 + c] = -2;   // 32 pixels west: the ground beside it
      }
    if (rmin < 0)
      continue;
    // a column that reaches the drawing's bottom is the pole: down to the pedestal
    int top = kStatueBase + base - (y0 + rmin), bot = rmax >= H - 2 ? 0 : kStatueBase + base - (y0 + rmax) - 1;
    for (int y = base - 2; y < base; y++) {
      int i = y * g_fw + x0 + c;
      g_ftop[i] = (uint8)IntMin(top, 255), g_fbot[i] = (uint8)bot, g_fband[i] = kForestStatue;
      g_fdown[i] = (uint8)(base + kStatueBase - y - 1);   // front - z = the art row z - base above the foot
    }
  }
  for (int y = y0; y < y0 + ah + ph; y++)
    for (int x = x0; x < x0 + w; x++) {
      int i = y * g_fw + x;
      if (!g_ftop[i])
        continue;
      int cc = GridCell(g_gx0 + (x >> 3), g_gy0 + (y >> 3));
      g_ow_cells += !g_hmap[cc];
      g_hmap[cc] = (uint8)IntMax(g_hmap[cc], g_ftop[i]);
      g_hmax = IntMax(g_hmax, g_ftop[i]);
    }
}

static void BuildForestShapes(const uint8 *mass_h) {
  static const int kDx[4] = { 0, 0, -1, 1 }, kDy[4] = { -1, 1, 0, 0 };
  static uint8 dist[kFwMax * kFwMax], crown_dist[kFwMax * kFwMax], mask[kFwMax * kFwMax];
  Ppu *ppu = &g_job_ppu;
  const uint16 *map8 = GetMap16toMap8Table();
  int qn = 0, seeds = 0, sealed = 0;
  static uint64 out_bits[65536];
  static uint32 out_stamp[65536], out_gen;
  if (++out_gen == 0)
    memset(out_stamp, 0, sizeof(out_stamp)), out_gen = 1;
  // cells are window-relative here
  for (int cy = 0; cy < g_fwc; cy++) {
    for (int cx = 0; cx < g_fwc; cx++) {
      int wcx = g_gx0 + cx, wcy = g_gy0 + cy, m = g_ow_m16[cy * g_fwc + cx];
      uint16 w = m != 0xffff ? map8[m * 4 + (wcy & 1) * 2 + (wcx & 1)] : 0;
      // each tile word's outline pixels, decoded once a build
      if (out_stamp[w] != out_gen) {
        uint64 bits = 0;
        for (int y = 0; y < 8; y++)
          for (int x = 0; x < 8; x++)
            if ((TileWordPixel(ppu, 1, w, x, y) & 7) == 1)
              bits |= 1ull << (y * 8 + x);
        out_bits[w] = bits, out_stamp[w] = out_gen;
      }
      uint64 ob = out_bits[w];
      bool outline = ob != 0;
      for (int y = 0; y < 8; y++) {
        uint8 *row = &g_fin[(cy * 8 + y) * g_fw + cx * 8];
        for (int x = 0; x < 8; x++)
          row[x] = (ob >> (y * 8 + x) & 1) ? 2 : 1;
      }
      // solid cells with no outline are fill (a hedge's middle): they stand,
      // whatever gets past an outline
      if (g_ow_cls[cy * g_fwc + cx] != kOw_Floor) {
        for (int y = 0; y < 8 && !outline; y++)
          memset(&g_fin[(cy * 8 + y) * g_fw + cx * 8], 3, 8);
        sealed += !outline;
        continue;
      }
      if (outline)
        continue;
      seeds++;
      for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
          uint32 i = (cy * 8 + y) * g_fw + cx * 8 + x;
          g_fin[i] = 0, g_fqueue[qn++] = i;
        }
      }
    }
  }
  while (qn) {
    uint32 i = g_fqueue[--qn];
    int x = i & (g_fw - 1), y = i >> g_fwshift;
    for (int dir = 0; dir < 4; dir++) {
      int nx = x + kDx[dir], ny = y + kDy[dir];
      if (nx < 0 || nx > (g_fw - 1) || ny < 0 || ny > (g_fw - 1))
        continue;
      uint32 n = ny * g_fw + nx;
      if (g_fin[n] == 1)
        g_fin[n] = 0, g_fqueue[qn++] = n;
    }
  }
  for (int i = 0; i < g_fw * g_fw; i++)
    if (g_fin[i] == 3)
      g_fin[i] = 1;
  // the mouths of the logs: the walkable cells just north and south of a path
  // inside a log stay open, though their drawing is outlined; the path always
  // stands, or the log would be cut in two
  for (int cy = 0; cy < g_fwc; cy++) {
    for (int cx = 0; cx < g_fwc; cx++) {
      if (g_ow_cls[cy * g_fwc + cx] != kOw_Arch)
        continue;
      // (hollow logs are the forests' own; elsewhere an arch is a crown's
      // edge drawn over a walkable cell, with nothing to open under it)
      for (int dir = -1; dir <= 1 && !g_ow_trees_only; dir += 2) {
        for (int k = 1; k <= 3; k++) {
          int ny = cy + dir * k;
          if (ny < 0 || ny >= g_fwc || g_ow_cls[ny * g_fwc + cx] != kOw_Floor)
            break;
          for (int y = 0; y < 8; y++)
            memset(&g_fin[(ny * 8 + y) * g_fw + cx * 8], 0, 8);
        }
      }
      for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++)
          if (!g_fin[(cy * 8 + y) * g_fw + cx * 8 + x])
            g_fin[(cy * 8 + y) * g_fw + cx * 8 + x] = 1;
    }
  }
  // Walkable cells that stand nearly whole (the dark strip painted at a
  // hedge's foot, the dark fill of a doorway in a tree): Link walks there, so
  // they are flat. They stood as low blocks he sank into, and bits of the
  // strip came out as crown: the thin pillars and floating pieces
  int flattened = 0;
  for (int cy = 0; cy < g_fwc; cy++) {
    for (int cx = 0; cx < g_fwc; cx++) {
      if (g_ow_cls[cy * g_fwc + cx] != kOw_Floor)
        continue;
      int standing = 0;
      for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++)
          standing += g_fin[(cy * 8 + y) * g_fw + cx * 8 + x] != 0;
      if (standing < 48)
        continue;
      flattened++;
      for (int y = 0; y < 8; y++)
        memset(&g_fin[(cy * 8 + y) * g_fw + cx * 8], 0, 8);
    }
  }
  // Outside the forests, what the flood did not reach only stands in a tree's
  // cells and the walkable cells within 2 of them (a crown's side lobes): a
  // house, a wall or a fence is outlined too, and stood up as a hedge
  int cleared = 0;
  if (g_ow_trees_only) {
    static uint8 near_tree[kGridMax * kGridMax];
    memset(near_tree, 0, sizeof(near_tree));
    for (int cy = 0; cy < g_fwc; cy++)
      for (int cx = 0; cx < g_fwc; cx++) {
        int kc = g_ow_cls[cy * g_fwc + cx];
        if (kc == kOw_Floor)
          continue;
        int r = kc == kOw_Small || g_ow_fence[cy * g_fwc + cx] ? 0 : 2;   // a bush or a fence keeps its own cell only
        for (int dy = -r; dy <= r; dy++)
          for (int dx = -r; dx <= r; dx++) {
            int nx = cx + dx, ny = cy + dy;
            if ((unsigned)nx < g_fwc && (unsigned)ny < g_fwc)
              near_tree[ny * g_fwc + nx] = 1;
          }
      }
    for (int cy = 0; cy < g_fwc; cy++)
      for (int cx = 0; cx < g_fwc; cx++) {
        if (near_tree[cy * g_fwc + cx])
          continue;
        for (int y = 0; y < 8; y++) {
          uint8 *row = &g_fin[(cy * 8 + y) * g_fw + cx * 8];
          for (int x = 0; x < 8; x++)
            cleared += row[x] != 0, row[x] = 0;
        }
      }
  }
  // the regions inside the outlines
  memset(g_fcrown, 0, (size_t)g_fw * g_fw);
  memset(mask, 0, (size_t)g_fw * g_fw);
  int kept = 0, crowns = 0;
  static uint8 canopy_near[kGridMax * kGridMax];   // a crown cell within 6 in the row
  for (int cy = 0; cy < g_fwc; cy++)
    for (int cx = 0; cx < g_fwc; cx++) {
      bool b = false;
      for (int k = -6; k <= 6 && !b; k++)
        b = cx + k >= 0 && cx + k < g_fwc && g_ow_cls[cy * g_fwc + cx + k] == kOw_Canopy;
      canopy_near[cy * g_fwc + cx] = b;
    }
  for (int i0 = 0; i0 < g_fw * g_fw; i0++) {
    kept += g_fin[i0] != 0;
    if (g_fin[i0] != 1 || mask[i0])
      continue;
    int n = 0, leaf = 0, walk = 0;
    bool beside = false, against = false;
    mask[i0] = 1, g_fqueue[qn++] = i0;
    while (qn) {
      uint32 i = g_fqueue[--qn];
      int x = i & (g_fw - 1), y = i >> g_fwshift;
      n++, leaf += ForestLeafCell(x, y), walk += g_ow_cls[(y >> 3) * g_fwc + (x >> 3)] == kOw_Floor;
      // a side lobe lies against its crown: within 3 pixels of a priority cell
      against = against || (x >= 3 && ForestLeafCell(x - 3, y)) || (x <= (g_fw - 4) && ForestLeafCell(x + 3, y)) ||
                (y >= 3 && ForestLeafCell(x, y - 3)) || (y <= (g_fw - 4) && ForestLeafCell(x, y + 3));
      beside = beside || canopy_near[(y >> 3) * g_fwc + (x >> 3)];
      for (int dir = 0; dir < 4; dir++) {
        int nx = x + kDx[dir], ny = y + kDy[dir];
        if (nx < 0 || nx > (g_fw - 1) || ny < 0 || ny > (g_fw - 1))
          continue;
        uint32 m = ny * g_fw + nx;
        if (g_fin[m] == 1 && !mask[m])
          mask[m] = 1, g_fqueue[qn++] = m;
      }
    }
    if (!(n < kForestHedgeRegion && (leaf || (beside && against && walk * 2 >= n))) && !(leaf * 2 >= n))
      continue;
    // again, to mark it (the queue holds no list of the region)
    crowns += n;
    g_fcrown[i0] = 1, g_fqueue[qn++] = i0;
    while (qn) {
      uint32 i = g_fqueue[--qn];
      int x = i & (g_fw - 1), y = i >> g_fwshift;
      for (int dir = 0; dir < 4; dir++) {
        int nx = x + kDx[dir], ny = y + kDy[dir];
        if (nx < 0 || nx > (g_fw - 1) || ny < 0 || ny > (g_fw - 1))
          continue;
        uint32 m = ny * g_fw + nx;
        if (g_fin[m] == 1 && !g_fcrown[m])
          g_fcrown[m] = 1, g_fqueue[qn++] = m;
      }
    }
  }
  // Solid priority cells are always crown (or a log's wall): a big crown's
  // region runs into the hedge around it through gaps in the outlines, and the
  // whole crown came out hedge height with only its rim cells raised
  for (int i = 0; i < g_fw * g_fw; i++)
    if (g_fin[i] == 1 && !g_fcrown[i] && g_ow_cls[(i >> (g_fwshift + 3)) * g_fwc + ((i & (g_fw - 1)) >> 3)] == kOw_Canopy)
      g_fcrown[i] = 1, crowns++;
  // outlines go with the crown they touch; a crown's inner outlines stay
  // marked 2, so the distance dips there (its clumps of leaves). The dark
  // fills inside a crown are the outline color too: in a priority cell they
  // are the crown's, not a hole with an overhang around it
  for (int y = 0; y < g_fw; y++) {
    for (int x = 0; x < g_fw; x++) {
      int i = y * g_fw + x;
      mask[i] = g_fcrown[i];
      if (g_fin[i] != 2)
        continue;
      bool touches = false;
      for (int dir = 0; dir < 4 && !touches; dir++) {
        int nx = x + kDx[dir], ny = y + kDy[dir];
        touches = nx >= 0 && nx <= (g_fw - 1) && ny >= 0 && ny <= (g_fw - 1) && g_fcrown[ny * g_fw + nx] == 1;
      }
      mask[i] = touches || ForestLeafCell(x, y) ? 2 : 0;
    }
  }
  ForestDistance(crown_dist, mask);
  ForestDistance(dist, g_fin);
  static int8 small_c[kGridMax * kGridMax], small_cx[kGridMax * kGridMax], small_cy[kGridMax * kGridMax];
  for (int c = 0; c < g_fwc * g_fwc; c++) {
    int tx = 0, ty = 0, tm = g_ow_m16[c];
    small_c[c] = tm != 0xffff && SmallTreeCentre(tm, &tx, &ty);
    small_cx[c] = (int8)tx, small_cy[c] = (int8)ty;
  }
  memset(g_ftop, 0, (size_t)g_fw * g_fw);
  memset(g_fcov, 0, sizeof(g_fcov[0]) * g_fw * g_fw);
  memset(g_fbot, 0, (size_t)g_fw * g_fw);
  memset(g_fband, 0, (size_t)g_fw * g_fw);
  for (int y = 0; y < g_fw; y++) {
    for (int x = 0; x < g_fw; x++) {
      int i = y * g_fw + x;
      if (!g_fin[i])
        continue;
      int cx = x >> 3, cy = y >> 3, k = g_ow_cls[cy * g_fwc + cx], d = dist[i];
      int tx, ty, wpx = g_gx0 * 8 + x, wpy = g_gy0 * 8 + y;
      int8 st = small_c[cy * g_fwc + cx];
      tx = small_cx[cy * g_fwc + cx], ty = small_cy[cy * g_fwc + cx];
      if (st) {
        // round whatever its neighbours are: inside a hedge it has no edge of
        // its own for the distance to find
        float dx = (float)((wpx & 15) - tx) + 0.5f, dy = (float)((wpy & 15) - ty) + 0.5f;
        float r2 = dx * dx + dy * dy;
        if (r2 < kSmallTreeR * kSmallTreeR) {
          g_ftop[i] = (uint8)(kSmallTreeRim + kSmallTreeDome * sqrtf(1.0f - r2 / (kSmallTreeR * kSmallTreeR)));
          g_fbot[i] = r2 > kSmallTreeTrunkR * kSmallTreeTrunkR ? kSmallTreeRim - 4 : 0;
          g_fband[i] = kForestSmallTree;
          continue;
        }
      }
      if (mask[i] || k == kOw_Arch) {
        d = crown_dist[i];
        g_ftop[i] = (uint8)(kForestRim + kForestDome * ForestRound(d, 24));
        // near an arch: the wall of a hollow log, down to the ground
        bool log = k == kOw_Arch && !g_ow_trees_only;
        for (int s = 1; s <= 3 && !log && !g_ow_trees_only; s++)
          log = (cx >= s && g_ow_cls[cy * g_fwc + cx - s] == kOw_Arch) ||
                (cx + s < g_fwc && g_ow_cls[cy * g_fwc + cx + s] == kOw_Arch);
        // a crown overhangs its edge; the middle is the trunk
        g_fbot[i] = k == kOw_Arch ? kForestArchBot :
                    !log && !g_ow_built[cy * g_fwc + cx] && d < kForestOverhang ? kForestUnderside : 0;
      } else if (k == kOw_Small) {
        g_ftop[i] = (uint8)(4 + 8 * ForestRound(d, 6));
        g_fband[i] = 5;
      } else {
        // the roots: just south of a crown
        bool roots = false;
        for (int s = 1; s <= 3 && !roots; s++)
          roots = cy >= s && g_ow_cls[(cy - s) * g_fwc + cx] == kOw_Canopy;
        if (roots) {
          g_ftop[i] = kForestUnderside, g_fband[i] = 16;
        } else if (mass_h[cy * g_fwc + cx] == kForestTreeH) {
          g_ftop[i] = 12, g_fband[i] = 12;   // a stump
        } else {
          g_ftop[i] = (uint8)(10 + 6 * ForestRound(d, 6));   // a hedge
          g_fband[i] = kForestPlainFace;
        }
      }
    }
  }
  // bushes and fences: their own shapes, over whatever the outlines gave
  int bushes = 0, fences = 0;
  for (int cy = 0; cy < g_fwc; cy++) {
    for (int cx = 0; cx < g_fwc; cx++) {
      int c = cy * g_fwc + cx;
      bool fence = g_ow_fence[c] != 0, bush = g_ow_cls[c] == kOw_Small;
      if (!fence && !bush)
        continue;
      fences += fence, bushes += bush;
      for (int y = cy * 8; y < cy * 8 + 8; y++) {
        for (int x = cx * 8; x < cx * 8 + 8; x++) {
          int i = y * g_fw + x;
          g_fbot[i] = 0, g_fcov[i] = 0;
          if (fence) {
            g_ftop[i] = kFenceH, g_fband[i] = kFenceBand;
            continue;
          }
          float dx = (float)(((g_gx0 * 8 + x) & 15) - 8) + 0.5f, dy = (float)(((g_gy0 * 8 + y) & 15) - 8) + 0.5f;
          float r2 = (dx * dx + dy * dy) / ((kBushR + 0.5f) * (kBushR + 0.5f));
          g_ftop[i] = r2 < 1.0f ? (uint8)(kBushRim + kBushDome * sqrtf(1.0f - r2)) : 0;
          g_fband[i] = r2 < 1.0f ? kForestBush : 0;
        }
      }
    }
  }
  // rows down to each column's front, and the cells the caster has to look into
  memset(g_hmap, 0, sizeof(g_hmap));
  g_hmax = 0, g_ow_cells = 0;
  static int downs[kFwMax];
  memset(downs, 0, sizeof(downs));
  for (int y = (g_fw - 1); y >= 0; y--) {
    for (int x = 0; x < g_fw; x++) {
      int i = y * g_fw + x, down = downs[x];
      // a small tree's front is its own, not a hedge's it stands in
      // (each bush's front too: they stand in rows)
      bool tree_starts = (g_fband[i] == kForestSmallTree && (y == (g_fw - 1) || g_fband[i + g_fw] != kForestSmallTree)) ||
                         (g_fband[i] == kForestBush && (y == (g_fw - 1) || ((g_gy0 * 8 + y) & 15) == 15));
      down = downs[x] = !g_ftop[i] ? 0 : tree_starts ? 1 : IntMin(down + 1, 256);
      g_fdown[i] = (uint8)(down ? IntMin(down - 1, 255) : 0);
      if (g_ftop[i]) {
        int c = GridCell(g_gx0 + (x >> 3), g_gy0 + (y >> 3));
        g_ow_cells += !g_hmap[c];
        g_hmap[c] = (uint8)IntMax(g_hmap[c], g_ftop[i]);
        g_hmax = IntMax(g_hmax, g_ftop[i]);
      }
    }
  }
  // Kakariko's weathervane: tiles 10d-12f and 1de (the bird and its pole,
  // walkable, drawn over Link) above a 32 pixel stone pedestal (144-164,
  // 116-117). The pedestal is a low block; the bird and the pole stand up as
  // a thin cutout of their own drawing on its middle, and their flat copy on
  // the ground is covered with the ground beside it
  int vanes = 0;
  for (int c = 0; c < g_fwc * g_fwc && g_ow_trees_only; c++) {
    int m = g_ow_m16[c];
    if (m == 0xffff || m >= 0x2000)
      continue;
    int cx = c & (g_fwc - 1), cy = c >> g_gshift;
    uint16 w = GetMap16toMap8Table()[m * 4 + ((g_gy0 + cy) & 1) * 2 + ((g_gx0 + cx) & 1)];
    if ((w & 0x3ff) != 0x10d || cx + 4 > g_fwc || cy + 7 > g_fwc)
      continue;
    ForestStatue(cx * 8, cy * 8, 32, 24, 32);
    vanes++;
  }
  Hd3d_Log("forest shapes built: area 0x%02x, %d raised cells, tallest %d, %d clean floor cells, %d fill cells, standing pixels %d, crowns %d, "
           "%d walkable cells flattened, %s (%d pixels away from trees left flat), bush cells %d, fence cells %d",
           (uint8)overworld_area_index, g_ow_cells, g_hmax, seeds, sealed, kept, crowns, flattened,
           g_ow_trees_only ? "trees only" : "whole forest", cleared, bushes, fences);
  if (vanes)
    Hd3d_Log("  %d weathervane(s) stood up", vanes);
}

// The Lost Woods and Skull Woods: everything solid stands (crowns, hedges,
// roots, stumps). Every other overworld area (phase 1 of the overworld plan):
// only the trees, the same shapes, found the same way: crowns (solid tiles
// drawn over Link), the roots and trunks just under them, the bushes. Walls,
// houses, cliffs and rocks stay flat there for now (g_ow_trees_only)

// 0x80 = the Master Sword grove (a special area, module 11, inside the Lost
// Woods): forest rules too
static bool IsForestArea(void) {
  uint8 area = (uint8)overworld_area_index;
  return area == 0x00 || area == 0x40 || overworld_screen_index == 0x80;
}

// Normal areas (module 9) and the Master Sword grove (module 11, area 0x80).
// Special areas have no continuous world: the window holds their own map only
static bool ForestHeightsOn(void) {
  int mod = main_module_index == 14 ? saved_module_for_menu : main_module_index;
  if (player_is_indoors)
    return false;
  return (mod == 9 && overworld_screen_index < 0x80) || (mod == 11 && overworld_screen_index == 0x80);
}

// the map16 at world pixel (px, py) of the current area, -1 = outside it
static int ForestMap16(int px, int py) {
  int dx = px - overworld_offset_base_x * 8, dy = py - overworld_offset_base_y;
  if (dx < 0 || dy < 0 || dx > (overworld_offset_mask_x * 8 | 0xf) || dy > (overworld_offset_mask_y | 0xf))
    return -1;
  return overworld_tileattr[(dy >> 4) * 64 + (dx >> 4)];
}

static int ForestClass(uint8 a, bool prio) {
  if (a >= 0x50 && a <= 0x57)
    return kOw_Small;
  bool solid = (a >= 0x01 && a <= 0x03) || a == 0x27 || a == 0x42 || a == 0x43 || a == 0x46;
  return solid ? (prio ? kOw_Canopy : kOw_Trunk) : (prio ? kOw_Arch : kOw_Floor);
}

// --- outdoor terrain heights (overworld 3D, phase 3) ---
//
// Every pixel of the window gets a ground height (g_fgnd); what stands on it
// (crowns, hedges, roofs) stands on top. Prototyped offline in
// ow_tools\owslope.py on Kakariko. The ground of an area is mostly one
// connected walkable region: a plateau joins the lower ground around the ends
// of its ledge, and stairs (collision 0x22, 0x1d-0x1f) are walkable. So:
//  - a step is a vertical run of 1-8 blocking cells holding a ledge (0x28-0x2f)
//    or a diagonal slope (0x10-0x13, 0x18-0x1b), walkable above and below it;
//    the north side is higher by 6.4 * the run's length (at most 32). Runs in
//    rows of fewer than 4 columns are bits of art and are dropped.
//  - steps whose ledge cells touch are one chain. For each chain, the walking
//    distance du from its top side and dl from its bottom side: a cell much
//    nearer the top is up (1), much nearer the bottom down (0), with a
//    smooth ramp kTerrainRamp cells either side of where they meet (around the
//    ledge's ends, along the stairs).
//  - one weight per chain, fitted (least squares) so every step comes out at
//    its own height: ledges that border the same high ground share it. Each
//    weight is kept within 0..1.25x its chain's tallest step: unbounded, chains
//    whose up and down sides meet nearby took huge or negative weights and the
//    ground climbed far above a slope's top, then fell back.
// Land sits kLandBase above 0 so water can be kWaterDepth below its shore.
// The blocking cells of a step (the cliff: the lip and the wall art under it)
// take the top side's height, and their south face shows their art.
static uint8 g_ow_attr[kGridMax * kGridMax];   // collision per window cell (0xff = none)
enum { kLandBase = 8, kWaterDepth = 8, kTerrainRamp = 6, kMaxChains = 48, kMaxSteps = 4096, kGeoInf = 30000 };

static inline bool TerrLand(uint8 a) {
  return a == 0x00 || a == 0x48 || a == 0x4a || a == 0x40 || a == 0x42 || a == 0x46 || (a >= 0x50 && a <= 0x57) ||
         (a >= 0x80 && a <= 0x8f) || a == 0x22 || (a >= 0x1d && a <= 0x1f);
}
static inline bool TerrWater(uint8 a) {
  return a == 0x08 || a == 0x09;
}
static inline bool TerrLedge(uint8 a) {
  return (a >= 0x28 && a <= 0x2f) || (a >= 0x10 && a <= 0x13) || (a >= 0x18 && a <= 0x1b);
}

typedef struct TerrStep { int16 x, yn, ys, h, chain; } TerrStep;

static void TerrGeo(int16 *dist, const TerrStep *st, int n, bool north, int chain) {
  static int32 q[kGridMax * kGridMax];
  static const int kDx[4] = { 1, -1, 0, 0 }, kDy[4] = { 0, 0, 1, -1 };
  int W = g_fwc, qn = 0, qi = 0;
  for (int i = 0; i < W * W; i++)
    dist[i] = kGeoInf;
  for (int k = 0; k < n; k++) {
    if (st[k].chain != chain)
      continue;
    int c = (north ? st[k].yn : st[k].ys) * W + st[k].x;
    if (dist[c])
      dist[c] = 0, q[qn++] = c;
  }
  while (qi < qn) {
    int c = q[qi++], x = c & (W - 1), y = c >> g_gshift;
    for (int d = 0; d < 4; d++) {
      int nx = x + kDx[d], ny = y + kDy[d];
      if ((unsigned)nx >= (unsigned)W || (unsigned)ny >= (unsigned)W)
        continue;
      int m = ny * W + nx;
      if (dist[m] > dist[c] + 1 && TerrLand(g_ow_attr[m]))
        dist[m] = (int16)(dist[c] + 1), q[qn++] = m;
    }
  }
}

// solves a w = b (a symmetric, positive) with each w[i] kept in 0..cap[i]:
// projected Gauss-Seidel
static void TerrSolveBox(const double *a, const double *b, const double *cap, double *w, int n) {
  for (int it = 0; it < 200; it++)
    for (int i = 0; i < n; i++) {
      double s = b[i];
      for (int k = 0; k < n; k++)
        if (k != i) s -= a[i * n + k] * w[k];
      double v = a[i * n + i] > 1e-9 ? s / a[i * n + i] : 0;
      w[i] = v < 0 ? 0 : v > cap[i] ? cap[i] : v;
    }
}

// window-relative, after BuildForestShapes; adds the ground under g_ftop
static void BuildOwTerrain(void) {
  int W = g_fwc;
  static TerrStep st[kMaxSteps];
  static int16 run_of[kGridMax * kGridMax];     // cliff cells: step index + 1
  static int16 chain_of[kGridMax * kGridMax];   // ledge cells: chain + 1
  static float th[kGridMax * kGridMax];
  static int16 du[kGridMax * kGridMax], dl[kGridMax * kGridMax];
  static float tc[kMaxChains][kGridMax * kGridMax];
  static uint8 known[kGridMax * kGridMax];
  static int32 q[kGridMax * kGridMax];
  static int16 at[kGridMax * kGridMax];
  int n = 0;
  memset(run_of, 0, sizeof(run_of));
  memset(chain_of, 0, sizeof(chain_of));
  memset(g_fgnd, 0, (size_t)g_fw * g_fw);
  memset(g_fgband, 0, (size_t)g_fw * g_fw);
  memset(g_fgdown, 0, (size_t)g_fw * g_fw);
  bool any_water = false;
  for (int i = 0; i < W * W; i++)
    any_water |= TerrWater(g_ow_attr[i]);
  // the steps
  for (int x = 0; x < W; x++) {
    int y = 1;
    while (y < W) {
      uint8 a = g_ow_attr[y * W + x];
      if (TerrLand(a) || TerrWater(a)) {
        y++;
        continue;
      }
      int y0 = y;
      bool led = false;
      while (y < W && !TerrLand(g_ow_attr[y * W + x]) && !TerrWater(g_ow_attr[y * W + x]))
        led |= TerrLedge(g_ow_attr[y * W + x]), y++;
      if (y >= W || !led || y - y0 > 8 || !TerrLand(g_ow_attr[(y0 - 1) * W + x]) || !TerrLand(g_ow_attr[y * W + x]) ||
          n >= kMaxSteps)
        continue;
      st[n].x = (int16)x, st[n].yn = (int16)(y0 - 1), st[n].ys = (int16)y;
      st[n].h = (int16)IntMin(32 * (y - y0) / 5, 32), st[n].chain = -1;   // 6.4 px a cell
      n++;
    }
  }
  // drop rows of fewer than 4 columns (same north row, side by side)
  memset(at, 0, sizeof(at));
  for (int k = 0; k < n; k++)
    at[st[k].yn * W + st[k].x] = (int16)(k + 1);
  int m = 0;
  for (int k = 0; k < n; k++) {
    int a = st[k].x, b = st[k].x, row = st[k].yn * W;
    while (a > 0 && at[row + a - 1]) a--;
    while (b < W - 1 && at[row + b + 1]) b++;
    if (b - a + 1 >= 4)
      st[m++] = st[k];
  }
  n = m;
  // chains: the ledge cells of the steps' runs, 8-connected
  int nch = 0;
  for (int k = 0; k < n; k++) {
    for (int y = st[k].yn + 1; y < st[k].ys; y++) {
      int c = y * W + st[k].x;
      run_of[c] = (int16)(k + 1);
      if (!TerrLedge(g_ow_attr[c]))
        continue;
      if (!chain_of[c] && nch < kMaxChains) {
        int qn = 0;
        chain_of[c] = (int16)(++nch), q[qn++] = c;
        while (qn) {
          int e = q[--qn], ex = e & (W - 1), ey = e >> g_gshift;
          for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) {
              int nx = ex + dx, ny = ey + dy;
              if ((unsigned)nx >= (unsigned)W || (unsigned)ny >= (unsigned)W)
                continue;
              int f = ny * W + nx;
              if (!chain_of[f] && TerrLedge(g_ow_attr[f]))
                chain_of[f] = (int16)nch, q[qn++] = f;
            }
        }
      }
      if (st[k].chain < 0 && chain_of[c])
        st[k].chain = (int16)(chain_of[c] - 1);
    }
  }
  g_terrain = n > 0 || any_water;
  if (!g_terrain)
    return;
  // each chain's up/down field
  for (int c = 0; c < nch; c++) {
    TerrGeo(du, st, n, true, c);
    TerrGeo(dl, st, n, false, c);
    for (int i = 0; i < W * W; i++) {
      float t = 0;
      if (TerrLand(g_ow_attr[i]) && (du[i] < kGeoInf || dl[i] < kGeoInf)) {
        t = ((float)dl[i] - (float)du[i]) / (2.0f * kTerrainRamp) + 0.5f;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        t = t * t * (3 - 2 * t);
      }
      tc[c][i] = t;
    }
  }
  // the weights: least squares over the steps (normal equations, a little ridge)
  double w[kMaxChains] = { 0 };
  if (nch) {
    static double A[kMaxChains * kMaxChains];
    double B[kMaxChains] = { 0 };
    memset(A, 0, sizeof(double) * nch * nch);
    for (int k = 0; k < n; k++) {
      double row[kMaxChains];
      int pn = st[k].yn * W + st[k].x, ps = st[k].ys * W + st[k].x;
      for (int c = 0; c < nch; c++)
        row[c] = tc[c][pn] - tc[c][ps];
      for (int i = 0; i < nch; i++) {
        B[i] += row[i] * st[k].h;
        for (int j = 0; j < nch; j++)
          A[i * nch + j] += row[i] * row[j];
      }
    }
    double cap[kMaxChains] = { 0 };
    for (int k = 0; k < n; k++)
      if (st[k].chain >= 0)
        cap[st[k].chain] = fmax(cap[st[k].chain], 1.25 * st[k].h);
    for (int i = 0; i < nch; i++)
      A[i * nch + i] += 1e-3;
    TerrSolveBox(A, B, cap, w, nch);
  }
  // cell heights: land
  float lo = 1e9f;
  for (int i = 0; i < W * W; i++) {
    float h = 0;
    for (int c = 0; c < nch; c++)
      h += (float)w[c] * tc[c][i];
    th[i] = h;
    if (TerrLand(g_ow_attr[i]) && h < lo)
      lo = h;
  }
  if (lo > 1e8f)
    lo = 0;
  for (int i = 0; i < W * W; i++) {
    known[i] = TerrLand(g_ow_attr[i]);
    th[i] = known[i] ? th[i] - lo + kLandBase : 0;
  }
  // cliffs: the top side's height
  for (int i = 0; i < W * W; i++)
    if (run_of[i]) {
      const TerrStep *s = &st[run_of[i] - 1];
      th[i] = th[s->yn * W + s->x], known[i] = 2;
    }
  // water: its shore's height less kWaterDepth; everything else (houses, trees,
  // rocks): the highest known neighbour, spreading out one cell per pass
  for (int pass = 0; pass < 96; pass++) {
    bool more = false;
    for (int i = 0; i < W * W; i++) {
      if (known[i])
        continue;
      int x = i & (W - 1), y = i >> g_gshift;
      bool wet = TerrWater(g_ow_attr[i]);
      float best = -1e9f;
      int nb[4] = { x > 0 ? i - 1 : -1, x < W - 1 ? i + 1 : -1, y > 0 ? i - W : -1, y < W - 1 ? i + W : -1 };
      for (int k = 0; k < 4; k++) {
        int j = nb[k];
        if (j < 0 || !known[j] || known[j] == 3)
          continue;
        // water is its shore's height less the depth; water next to water the same
        float v = wet && !TerrWater(g_ow_attr[j]) ? th[j] - kWaterDepth : th[j];
        best = fmaxf(best, v);
      }
      if (best <= -1e9f) {
        more = true;
        continue;
      }
      th[i] = fmaxf(best, 0);
      known[i] = 3;   // filled this pass: not read again until the next
    }
    for (int i = 0; i < W * W; i++)
      if (known[i] == 3)
        known[i] = 4;
    if (!more)
      break;
  }
  // per pixel: land blends with its land neighbours (ramps without stairs);
  // the rest is flat per cell
  int tallest = 0;
  for (int y = 0; y < g_fw; y++) {
    for (int x = 0; x < g_fw; x++) {
      int cx = x >> 3, cy = y >> 3, c = cy * W + cx, i = y * g_fw + x;
      float h = th[c];
      if (TerrLand(g_ow_attr[c])) {
        float fx = ((x & 7) + 0.5f) / 8.0f - 0.5f, fy = ((y & 7) + 0.5f) / 8.0f - 0.5f;
        int nx = cx + (fx < 0 ? -1 : 1), ny = cy + (fy < 0 ? -1 : 1);
        bool okx = (unsigned)nx < (unsigned)W, oky = (unsigned)ny < (unsigned)W;
        float hx = okx && TerrLand(g_ow_attr[cy * W + nx]) ? th[cy * W + nx] : h;
        float hy = oky && TerrLand(g_ow_attr[ny * W + cx]) ? th[ny * W + cx] : h;
        float hxy = okx && oky && TerrLand(g_ow_attr[ny * W + nx]) ? th[ny * W + nx] : h;
        float ax = fabsf(fx), ay = fabsf(fy);
        h = (h * (1 - ax) + hx * ax) * (1 - ay) + (hy * (1 - ax) + hxy * ax) * ay;
      }
      int g = (int)(h + 0.5f);
      g = g < 0 ? 0 : g > 200 ? 200 : g;
      g_fgnd[i] = (uint8)g;
      if (run_of[c]) {
        const TerrStep *s = &st[run_of[c] - 1];
        g_fgband[i] = (uint8)((s->ys - s->yn - 1) * 8);
      }
      tallest = IntMax(tallest, g + g_ftop[i]);
    }
  }
  // rows down to each ground column's front, and the cells the caster visits
  // (row by row from the bottom, each column's count kept: walking down a
  // column jumps a whole row each step)
  static int downs[kFwMax];
  memset(downs, 0, sizeof(downs));
  for (int y = g_fw - 1; y >= 0; y--) {
    for (int x = 0; x < g_fw; x++) {
      int i = y * g_fw + x;
      bool front = y == g_fw - 1 || g_fgnd[i + g_fw] + 1 < g_fgnd[i];
      int down = downs[x] = !g_fgnd[i] || front ? 0 : IntMin(downs[x] + 1, 255);
      g_fgdown[i] = (uint8)down;
      int tot = g_fgnd[i] + g_ftop[i];
      if (tot) {
        int c = GridCell(g_gx0 + (x >> 3), g_gy0 + (y >> 3));
        g_ow_cells += !g_hmap[c];
        g_hmap[c] = (uint8)IntMin(IntMax(g_hmap[c], tot), 255);
      }
    }
  }
  g_hmax = IntMax(g_hmax, IntMin(tallest, 255));
  char ws[256];
  int wn = 0;
  for (int c = 0; c < nch && wn < (int)sizeof(ws) - 12; c++)
    wn += snprintf(ws + wn, sizeof(ws) - wn, " %.0f", w[c]);
  Hd3d_Log("  terrain: %d steps, %d chains (weights%s), water %s, tallest %d", n, nch, nch ? ws : " -",
           any_water ? "yes" : "no", tallest);
}

// the build: the window g_bk_* from g_job_m16 (on the build thread)
static void OwBuildJob(void) {
  const uint16 *map8 = GetMap16toMap8Table();
  const uint8 *attrs = GetMap8toTileAttr();
  static uint8 floor_open[kGridMax * kGridMax], g_ow_gap[kGridMax * kGridMax], mass_h[kGridMax * kGridMax];
  memset(floor_open, 0, sizeof(floor_open));
  memset(g_ow_gap, 0, sizeof(g_ow_gap));
  memset(g_ow_built, 0, sizeof(g_ow_built));
  memset(g_ow_fence, 0, sizeof(g_ow_fence));
  for (int cy = 0; cy < g_fwc; cy++)
    for (int cx = 0; cx < g_fwc; cx++)
      g_ow_m16[cy * g_fwc + cx] = g_job_m16[(cy >> 1) * (g_fwc / 2) + (cx >> 1)];
  for (int cy = 0; cy < g_fwc; cy++) {
    for (int cx = 0; cx < g_fwc; cx++) {
      int wcx = g_gx0 + cx, wcy = g_gy0 + cy, m = g_ow_m16[cy * g_fwc + cx], k = kOw_Floor;
      g_ow_attr[cy * g_fwc + cx] = 0xff;
      if (m != 0xffff && m < 0x2000) {
        uint16 w = map8[m * 4 + (wcy & 1) * 2 + (wcx & 1)];
        k = ForestClass(attrs[w & 0x1ff], (w >> 13 & 1) != 0);
        // outside the forests: house roofs (solid, priority, tiles from
        // 0c0) stand like crowns, which the user liked, and so does the
        // Kakariko gate's beam (14b-16d); Kakariko's weathervane (10d-12f,
        // 1de, walkable with priority) stood up as a tree: flat for now
        int tn = w & 0x3ff;
        if (g_ow_trees_only && k == kOw_Arch && ((tn >= 0x10d && tn <= 0x12f) || tn == 0x1de))
          k = kOw_Floor;
        g_ow_built[cy * g_fwc + cx] = g_ow_trees_only && k == kOw_Canopy && tn >= 0x40;
        uint8 a = attrs[w & 0x1ff];
        g_ow_attr[cy * g_fwc + cx] = a;
        // the hedge walls' solid quarters (not the ground in their top half)
        if (IsFenceMap16(m) && a >= 0x01 && a <= 0x43 && (k != kOw_Floor || a == 0x27))
          g_ow_fence[cy * g_fwc + cx] = 1, k = kOw_Trunk;
        floor_open[cy * g_fwc + cx] = a == 0x00 || a == 0x48;
      }
      g_ow_cls[cy * g_fwc + cx] = (uint8)k;
    }
  }
  // outside the forests: solid cells without priority are a tree's only
  // when they are its roots (1-3 cells under a crown) or beside one; walls,
  // houses, cliffs and fences stay flat
  if (g_ow_trees_only) {
    static uint8 keep[kGridMax * kGridMax];
    memset(keep, 0, sizeof(keep));
    for (int cy = 0; cy < g_fwc; cy++)
      for (int cx = 0; cx < g_fwc; cx++) {
        if (g_ow_cls[cy * g_fwc + cx] != kOw_Canopy)
          continue;
        for (int dy = -1; dy <= 3; dy++)
          for (int dx = -1; dx <= 1; dx++) {
            int nx = cx + dx, ny = cy + dy;
            if ((unsigned)nx < g_fwc && (unsigned)ny < g_fwc)
              keep[ny * g_fwc + nx] = 1;
          }
      }
    int tx, ty;
    for (int i = 0; i < g_fwc * g_fwc; i++)
      if (g_ow_cls[i] == kOw_Trunk && !keep[i] && !g_ow_fence[i] &&
          !(g_ow_m16[i] != 0xffff && SmallTreeCentre(g_ow_m16[i], &tx, &ty)))
        g_ow_cls[i] = kOw_Floor;   // (small trees are their own trunk)
  }
  // a gap one cell wide between solid cells is too narrow for Link: part of
  // the tree around it (the middle of a small tree's drawing)
  #define SOLID_AT(xx, yy) ((unsigned)(xx) < g_fwc && (unsigned)(yy) < g_fwc && \
                            !g_ow_fence[(yy) * g_fwc + (xx)] &&                               (g_ow_cls[(yy) * g_fwc + (xx)] == kOw_Trunk || g_ow_cls[(yy) * g_fwc + (xx)] == kOw_Canopy))
  for (int cy = 0; cy < g_fwc; cy++) {
    for (int cx = 0; cx < g_fwc; cx++) {
      int c = cy * g_fwc + cx;
      if (g_ow_cls[c] == kOw_Floor && floor_open[c] && !g_ow_gap[c] &&
          ((SOLID_AT(cx, cy - 1) && SOLID_AT(cx, cy + 1)) || (SOLID_AT(cx - 1, cy) && SOLID_AT(cx + 1, cy))))
        g_ow_gap[c] = 1;
    }
  }
  #undef SOLID_AT
  for (int i = 0; i < g_fwc * g_fwc; i++)
    if (g_ow_gap[i])
      g_ow_cls[i] = kOw_Trunk;
  ForestMassHeights(mass_h);
  uint64 t0 = SDL_GetPerformanceCounter();
  BuildForestShapes(mass_h);
  uint64 t1 = SDL_GetPerformanceCounter();
  BuildOwTerrain();
  double tf = SDL_GetPerformanceFrequency() / 1000.0;
  Hd3d_Log("  (built in %.1f ms: shapes %.1f, terrain %.1f; window %d px at cell %d, %d)", (SDL_GetPerformanceCounter() - t0) / tf,
           (t1 - t0) / tf, (SDL_GetPerformanceCounter() - t1) / tf, g_fw, g_gx0, g_gy0);
  // window-relative -> world positions & (g_fw - 1) (cells & (g_fwc - 1)), as the
  // ray caster and the dump read them
  int ox = (g_gx0 * 8) & (g_fw - 1), oy = (g_gy0 * 8) & (g_fw - 1);
  if (ox | oy) {
    static uint8 tmp[kFwMax * kFwMax];
    uint8 *arrs[8] = { g_ftop, g_fbot, g_fdown, g_fband, (uint8 *)g_fcov, g_fgnd, g_fgband, g_fgdown };
    for (int a = 0; a < 8; a++) {
      memcpy(tmp, arrs[a], (size_t)g_fw * g_fw);
      for (int y = 0; y < g_fw; y++) {
        uint8 *dst = arrs[a] + ((y + oy) & (g_fw - 1)) * g_fw;
        const uint8 *src = tmp + y * g_fw;
        memcpy(dst + ox, src, g_fw - ox);
        memcpy(dst, src + g_fw - ox, ox);
      }
    }
    static uint8 ctmp[kGridMax * kGridMax];
    memcpy(ctmp, g_ow_cls, sizeof(ctmp));
    for (int i = 0; i < g_fwc * g_fwc; i++)
      g_ow_cls[GridCell(g_gx0 + (i & (g_fwc - 1)), g_gy0 + (i >> g_gshift))] = ctmp[i];
  }
}

static SDL_atomic_t g_job_done;
static int SDLCALL OwBuildThread(void *arg) {
  OwBuildJob();
  SDL_AtomicSet(&g_job_done, 1);
  return 0;
}

#undef g_fw
#undef g_fwc
#undef g_fwshift
#undef g_gmask
#undef g_gshift
#undef g_gx0
#undef g_gy0
#undef g_hmax
#undef g_hmap
#undef g_terrain
#undef g_ftop
#undef g_fbot
#undef g_fdown
#undef g_fband
#undef g_fcov
#undef g_fgnd
#undef g_fgband
#undef g_fgdown
#undef GridCell

static void ForestDump(void) {
  const uint16 *map8 = GetMap16toMap8Table();
  const uint8 *attrs = GetMap8toTileAttr();
  int counts[5] = { 0 };
  for (int i = 0; i < g_fwc * g_fwc; i++)
    counts[g_ow_cls[i]]++;
  int lx = link_x_coord + 8, ly = link_y_coord + 16;
  Hd3d_Log("forest dump: area 0x%02x, Link at (%d, %d), grid at cell (%d, %d), tallest %d", (uint8)overworld_area_index,
           lx, ly, g_gx0, g_gy0, g_hmax);
  Hd3d_Log("  cells: floor %d, trunk %d, small %d, canopy %d, arch %d", counts[0], counts[1], counts[2], counts[3], counts[4]);
  Hd3d_Log("  each cell: map16/8x8 tile, collision, class (. floor T trunk b small C canopy A arch), height/deck underside");
  for (int cy = (ly >> 3) - 8; cy <= (ly >> 3) + 8; cy++) {
    char row[512];
    int n = snprintf(row, sizeof(row), "  y%3d:", cy);
    for (int cx = (lx >> 3) - 7; cx <= (lx >> 3) + 7 && n < (int)sizeof(row) - 32; cx++) {
      int m = OgMap16(cx * 8, cy * 8), c = GridCell(cx, cy);
      if (m < 0) {
        n += snprintf(row + n, sizeof(row) - n, " ---");
        continue;
      }
      uint16 w = map8[m * 4 + (cy & 1) * 2 + (cx & 1)];
      n += snprintf(row + n, sizeof(row) - n, " %c%03x/%03x %02x %c%2d/%2d", cx == lx >> 3 && cy == ly >> 3 ? '*' : ' ', m,
                    w & 0x3ff, attrs[w & 0x1ff], kOwLetters[g_ow_cls[c]], g_hmap[c], g_fbot[(cy & (g_fwc - 1)) * 8 * g_fw + (cx & (g_fwc - 1)) * 8 + 4]);
    }
    Hd3d_Log("%s", row);
  }
}

// The window drawn (front) and the one being built (job). The build runs on
// its own thread while the old window is still drawn; it is swapped in at the
// start of the first frame after it is done. Only when nothing usable is drawn
// (the first build, a new draw distance, entering or leaving the forests,
// Link near the drawn window's edge) does the frame wait for it.
typedef struct OwWindow {
  bool valid, trees_only, terrain;
  int fw, gx0, gy0, hmax, cells, area;
  uint32 hash;
} OwWindow;
static OwWindow g_front, g_job;
static SDL_Thread *g_job_thread;
static bool g_job_busy;
static uint8 g_front_hmap[kGridMax * kGridMax];   // the drawn window's cell heights (rooms reuse g_hmap)
static bool g_ow_cells_stale = true;               // g_hmap and its kin hold something else

static void OwSwapIn(bool waited) {
  uint64 t0 = SDL_GetPerformanceCounter();
  if (g_job_thread)
    SDL_WaitThread(g_job_thread, NULL);
  if (waited)
    Hd3d_Log("  (the frame waited %.1f ms for the window)", (SDL_GetPerformanceCounter() - t0) * 1000.0 / SDL_GetPerformanceFrequency());
  g_job_thread = NULL, g_job_busy = false;
  uint8 **pf[8] = { &g_ftop, &g_fbot, &g_fdown, &g_fband, (uint8 **)&g_fcov, &g_fgnd, &g_fgband, &g_fgdown };
  uint8 **pb[8] = { &g_bk_ftop, &g_bk_fbot, &g_bk_fdown, &g_bk_fband, (uint8 **)&g_bk_fcov, &g_bk_fgnd, &g_bk_fgband, &g_bk_fgdown };
  for (int k = 0; k < 8; k++) {
    uint8 *t = *pf[k];
    *pf[k] = *pb[k], *pb[k] = t;
  }
  memcpy(g_front_hmap, g_bk_hmap, sizeof(g_front_hmap));
  g_front = g_job;
  g_front.valid = true, g_front.hmax = g_bk_hmax, g_front.terrain = g_bk_terrain, g_front.cells = g_ow_cells;
  g_ow_cells_stale = true;
}

static void OwLaunch(int fw, int gx0, int gy0, bool trees_only, uint32 hash, const uint16 *m16) {
  g_bk_fw = fw, g_bk_fwc = fw / 8, g_bk_fwshift = fw == 2048 ? 11 : 10;
  g_bk_gmask = g_bk_fwc - 1, g_bk_gshift = g_bk_fwshift - 3;
  g_bk_gx0 = gx0, g_bk_gy0 = gy0;
  g_ow_trees_only = trees_only;
  memcpy(g_job_m16, m16, sizeof(uint16) * (fw / 16) * (fw / 16));
  memcpy(&g_job_ppu, g_zenv.ppu, sizeof(Ppu));
  memset(&g_job, 0, sizeof(g_job));
  g_job.fw = fw, g_job.gx0 = gx0, g_job.gy0 = gy0, g_job.trees_only = trees_only, g_job.hash = hash;
  g_job.area = overworld_area_index;
  SDL_AtomicSet(&g_job_done, 0);
  g_job_busy = true;
  g_job_thread = SDL_CreateThread(OwBuildThread, "hd3d window", NULL);
  if (!g_job_thread) {   // no thread: build it here
    OwBuildJob();
    SDL_AtomicSet(&g_job_done, 1);
  }
}

static void BuildForestHeights(void) {
  // the window's size follows the draw distance (Hd3d_SetDrawDistance)
  int fw = g_view3d_dist ? 2048 : 1024, fwc = fw / 8;
  // The window: fw pixels around Link, moved in steps of 64 pixels when he
  // is more than fw / 4 pixels from its middle (each move is a build)
  static int wx0 = -1 << 20, wy0, wx0_fw;
  int lcx = (link_x_coord + 8) >> 3, lcy = (link_y_coord + 16) >> 3;
  if (abs(lcx - (wx0 + fwc / 2)) > fwc / 4 || abs(lcy - (wy0 + fwc / 2)) > fwc / 4 || wx0_fw != fw)
    wx0 = (lcx - fwc / 2) & ~7, wy0 = (lcy - fwc / 2) & ~7, wx0_fw = fw;
  bool trees_only = !IsForestArea();
  // the tiles change when a bush is lifted or a tree burns, or the window moves
  uint32 hash = 2166136261u ^ (uint32)wx0 ^ (uint32)wy0 << 12 ^ (uint32)trees_only << 31 ^ (uint32)fw << 20;
  static uint16 m16[(kGridMax / 2) * (kGridMax / 2)];
  for (int j = 0; j < fwc / 2; j++)
    for (int i = 0; i < fwc / 2; i++) {
      int m = OgMap16((wx0 + i * 2) * 8, (wy0 + j * 2) * 8);
      m16[j * (fwc / 2) + i] = (uint16)m;
      hash = (hash ^ (uint16)m) * 16777619u;
    }
  // a finished build: drawn from now on
  if (g_job_busy && SDL_AtomicGet(&g_job_done))
    OwSwapIn(false);
  // and again half a second later when the area changed: its graphics may
  // still be loading (a move inside the same area builds once)
  static int again, built_area = -1;
  for (int tries = 0; tries < 2; tries++) {
    if (!g_job_busy) {
      bool build = !g_front.valid || hash != g_front.hash;
      if (build) {
        if (built_area != overworld_area_index)
          again = 30, built_area = overworld_area_index;
      } else if (again && !--again) {
        build = true;
      }
      if (build)
        OwLaunch(fw, wx0, wy0, trees_only, hash, m16);
    }
    // nothing usable drawn: wait for the build
    int ffc = g_front.fw / 8;
    bool unusable = !g_front.valid || g_front.fw != fw || g_front.trees_only != trees_only ||
                    abs(lcx - (g_front.gx0 + ffc / 2)) > ffc * 3 / 8 || abs(lcy - (g_front.gy0 + ffc / 2)) > ffc * 3 / 8;
    if (!(g_job_busy && unusable))
      break;
    OwSwapIn(true);
  }
  // the drawn window's settings (rooms set their own)
  g_fw = g_front.fw ? g_front.fw : fw, g_fwc = g_fw / 8, g_fwshift = g_fw == 2048 ? 11 : 10;
  g_gmask = g_fwc - 1, g_gshift = g_fwshift - 3, g_grid_out = true;
  g_gx0 = g_front.gx0, g_gy0 = g_front.gy0;
  g_hmax = g_front.hmax, g_terrain = g_front.terrain;
  g_raised = false, g_holes_room = false;
  if (g_ow_cells_stale) {
    memcpy(g_hmap, g_front_hmap, sizeof(g_hmap));
    memset(g_hfold, 0, sizeof(g_hfold));
    memset(g_hfoldx, 0, sizeof(g_hfoldx));
    memset(g_hfloor, 0, sizeof(g_hfloor));
    memset(g_hbot, 0, sizeof(g_hbot));
    memset(g_partial, 0, sizeof(g_partial));
    g_ow_cells_stale = false;
  }
  g_stat_wall_cells += g_front.cells;
  if (g_room_dump_request && !g_front.trees_only && !g_job_busy) {
    g_room_dump_request = false;
    g_log_keep = true;
    ForestDump();
    g_log_keep = false;
  }
}

// --- the outdoor grid (overworld 3D, phase 0) ---
//
// A window of 128x128 cells (1024 pixels) around Link, anywhere outdoors: each
// 8x8 cell's map16, its 8x8 tile word, collision and class. The current area
// comes from the game's map, the areas around it from the continuous world
// (HdWorld_WorldTile, with lifted bushes and burned trees); without the
// continuous world, cells past the area are "none". Nothing stands yet: the
// grid is what the next phases (trees, houses, ledges and cliffs) read, and
// key 8 dumps it. Classes come from the collision and the tile's priority bit;
// hd3d_ow_tiles.txt ("<map16 hex> <class>") overrides whole map16s.
enum { kOgN = 128 };   // the outdoor grid: 1024 pixels
enum {
  kOg_None, kOg_Floor, kOg_Solid, kOg_Canopy, kOg_Arch, kOg_Small, kOg_Rock, kOg_Grave, kOg_Sign, kOg_Post,
  kOg_Water, kOg_Ledge, kOg_Slope, kOg_Stairs, kOg_Hole, kOg_Door, kOg_Grass, kOg_Dig, kOg_Other, kOg_Count,
};
static const char kOgLetter[kOg_Count + 1] = "-.WCAbrgsp~L/SODnd?";
static const char *const kOgName[kOg_Count] = {
  "none", "floor", "solid", "canopy", "arch", "small", "rock", "grave", "sign", "post",
  "water", "ledge", "slope", "stairs", "hole", "door", "grass", "dig", "other",
};
static int g_og_x0 = -1 << 20, g_og_y0;        // world cell of the window's corner
static uint16 g_og_m16[kOgN * kOgN];  // map16, 0xffff = none
static uint8 g_og_attr[kOgN * kOgN];
static uint8 g_og_cls[kOgN * kOgN];
static uint8 g_og_override[0x2000];           // map16 -> class + 1, 0 = none
static uint32 g_og_hash;

static int OgClass(uint8 a, bool prio) {
  if (a == 0x00) return prio ? kOg_Arch : kOg_Floor;
  if (a >= 0x01 && a <= 0x03) return prio ? kOg_Canopy : kOg_Solid;
  if (a == 0x08 || a == 0x09) return kOg_Water;
  if ((a >= 0x10 && a <= 0x13) || (a >= 0x18 && a <= 0x1b)) return kOg_Slope;
  if (a >= 0x1d && a <= 0x1f) return kOg_Stairs;
  if (a == 0x20) return kOg_Hole;
  if (a == 0x27) return kOg_Post;
  if (a >= 0x28 && a <= 0x2f) return kOg_Ledge;
  if (a == 0x40) return kOg_Grass;
  if (a == 0x42) return kOg_Grave;
  if (a == 0x43) return prio ? kOg_Canopy : kOg_Solid;
  if (a == 0x46) return kOg_Sign;
  if (a == 0x48 || a == 0x4a) return kOg_Dig;
  if (a == 0x57) return kOg_Rock;
  if (a >= 0x50 && a <= 0x56) return kOg_Small;
  if (a >= 0x80 && a <= 0x8f) return kOg_Door;
  return kOg_Other;
}

static void OgLoadOverrides(void) {
  memset(g_og_override, 0, sizeof(g_og_override));
  g_og_loaded = true, g_og_hash = 0;
  FILE *f = fopen("hd3d_ow_tiles.txt", "r");
  if (!f)
    return;
  char line[256], name[32];
  unsigned m;
  int n = 0, bad = 0;
  while (fgets(line, sizeof(line), f)) {
    char *hash = strchr(line, '#');
    if (hash) *hash = 0;
    if (sscanf(line, "%x %31s", &m, name) != 2)
      continue;
    int c = -1;
    for (int k = 0; k < kOg_Count; k++)
      if (!strcmp(name, kOgName[k])) c = k;
    if (m >= 0x2000 || c < 0) {
      bad++;
      continue;
    }
    g_og_override[m] = (uint8)(c + 1), n++;
  }
  fclose(f);
  Hd3d_Log("hd3d_ow_tiles.txt: %d map16 classes%s", n, bad ? " (some lines not understood)" : "");
}

// the map16 at world pixel (px, py): the current area's own map, else the
// continuous world's; -1 = none
static int OgMap16(int px, int py) {
  int m = ForestMap16(px, py);
  return m >= 0 ? m : HdWorld_WorldTile(px, py);
}

static void BuildOutdoorGrid(void) {
  if (!g_og_loaded)
    OgLoadOverrides();
  // centred on Link, moved in steps of 64 pixels (8 cells)
  int x0 = (((link_x_coord + 8) >> 3) - kOgN / 2) & ~7, y0 = (((link_y_coord + 16) >> 3) - kOgN / 2) & ~7;
  uint32 hash = 2166136261u ^ (uint32)x0 ^ (uint32)y0 << 12 ^ (uint32)overworld_area_index << 24;
  static uint16 m16[(kOgN / 2) * (kOgN / 2)];
  for (int j = 0; j < kOgN / 2; j++)
    for (int i = 0; i < kOgN / 2; i++) {
      int m = OgMap16((x0 + i * 2) * 8, (y0 + j * 2) * 8);
      m16[j * (kOgN / 2) + i] = (uint16)m;
      hash = (hash ^ (uint16)m) * 16777619u;
    }
  if (hash == g_og_hash)
    return;
  g_og_hash = hash, g_og_x0 = x0, g_og_y0 = y0;
  const uint16 *map8 = GetMap16toMap8Table();
  const uint8 *attrs = GetMap8toTileAttr();
  for (int cy = 0; cy < kOgN; cy++)
    for (int cx = 0; cx < kOgN; cx++) {
      int c = cy * kOgN + cx, m = m16[(cy >> 1) * (kOgN / 2) + (cx >> 1)];
      if (m == 0xffff || m >= 0x2000) {
        g_og_m16[c] = 0xffff, g_og_attr[c] = 0, g_og_cls[c] = kOg_None;
        continue;
      }
      uint16 w = map8[m * 4 + ((y0 + cy) & 1) * 2 + ((x0 + cx) & 1)];
      uint8 a = attrs[w & 0x1ff];
      g_og_m16[c] = (uint16)m, g_og_attr[c] = a;
      g_og_cls[c] = (uint8)(g_og_override[m] ? g_og_override[m] - 1 : OgClass(a, (w >> 13 & 1) != 0));
    }
}

// Key 8 outdoors (outside the forest): the cells around Link, then every map16
// of the window that is not plain floor, with its four collisions, priority
// bits and classes: the list to name trees, houses and cliffs from
static void OutdoorDump(void) {
  const uint16 *map8 = GetMap16toMap8Table();
  const uint8 *attrs = GetMap8toTileAttr();
  int counts[kOg_Count] = { 0 };
  for (int i = 0; i < kOgN * kOgN; i++)
    counts[g_og_cls[i]]++;
  int lx = link_x_coord + 8, ly = link_y_coord + 16;
  Hd3d_Log("=== outdoor dump: area 0x%02x (screen 0x%02x), module %d, Link at (%d, %d), window at cell (%d, %d), continuous world %s",
           (uint8)overworld_area_index, BYTE(overworld_screen_index), main_module_index, lx, ly, g_og_x0, g_og_y0,
           HdWorld_Active() ? "on" : "off");
  char line[1024];
  int n = snprintf(line, sizeof(line), "  cells:");
  for (int k = 0; k < kOg_Count; k++)
    if (counts[k]) n += snprintf(line + n, sizeof(line) - n, " %s(%c) %d", kOgName[k], kOgLetter[k], counts[k]);
  Hd3d_Log("%s", line);
  Hd3d_Log("  each cell: map16/8x8 tile, collision, class letter; [ ] = Link. Letters: - none . floor W solid C canopy A arch "
           "b small r rock g grave s sign p post ~ water L ledge / slope S stairs O hole D door n grass d dig ? other");
  for (int cy = (ly >> 3) - 8; cy <= (ly >> 3) + 8; cy++) {
    n = snprintf(line, sizeof(line), "  y%4d:", cy);
    for (int cx = (lx >> 3) - 8; cx <= (lx >> 3) + 8 && n < (int)sizeof(line) - 32; cx++) {
      int gx = cx - g_og_x0, gy = cy - g_og_y0;
      if (gx < 0 || gy < 0 || gx >= kOgN || gy >= kOgN || g_og_m16[gy * kOgN + gx] == 0xffff) {
        n += snprintf(line + n, sizeof(line) - n, "  ---------- ");
        continue;
      }
      int c = gy * kOgN + gx, m = g_og_m16[c];
      uint16 w = map8[m * 4 + (cy & 1) * 2 + (cx & 1)];
      bool me = cx == lx >> 3 && cy == ly >> 3;
      n += snprintf(line + n, sizeof(line) - n, " %c%03x/%03x %02x %c%c", me ? '[' : ' ', m, w & 0x3ff, g_og_attr[c],
                    kOgLetter[g_og_cls[c]], me ? ']' : ' ');
    }
    Hd3d_Log("%s", line);
  }
  // the map16s of the window, most used first
  static uint16 uses[0x2000];
  memset(uses, 0, sizeof(uses));
  for (int cy = 0; cy < kOgN; cy += 2)
    for (int cx = 0; cx < kOgN; cx += 2) {
      int m = g_og_m16[cy * kOgN + cx];
      if (m != 0xffff && uses[m] < 0xffff) uses[m]++;
    }
  Hd3d_Log("  map16s in the window (not all floor), most used first: map16 xN, four 8x8 tiles as tile/collision (* = priority), classes");
  for (int shown = 0; shown < 160; shown++) {
    int best = -1;
    for (int m = 0; m < 0x2000; m++) {
      if (!uses[m])
        continue;
      bool plain = true;
      for (int q = 0; q < 4; q++) {
        uint16 w = map8[m * 4 + q];
        plain &= OgClass(attrs[w & 0x1ff], (w >> 13 & 1) != 0) == kOg_Floor;
      }
      if (plain && !g_og_override[m]) {
        uses[m] = 0;
        continue;
      }
      if (best < 0 || uses[m] > uses[best]) best = m;
    }
    if (best < 0)
      break;
    n = snprintf(line, sizeof(line), "    %03x x%-4d", best, uses[best]);
    char cl[5];
    for (int q = 0; q < 4; q++) {
      uint16 w = map8[best * 4 + q];
      uint8 a = attrs[w & 0x1ff];
      n += snprintf(line + n, sizeof(line) - n, " %03x/%02x%c", w & 0x3ff, a, w & 0x2000 ? '*' : ' ');
      cl[q] = kOgLetter[g_og_override[best] ? g_og_override[best] - 1 : OgClass(a, (w >> 13 & 1) != 0)];
    }
    cl[4] = 0;
    Hd3d_Log("%s  %s%s", line, cl, g_og_override[best] ? " (hd3d_ow_tiles.txt)" : "");
    uses[best] = 0;
  }
}

// ground color at frame coordinates (u, v): the PPU frame inside the SNES
// screen, past it the room tiles
static bool SampleSurface(const Ground *gr, float u, float v, uint32 *out) {
  int ui = (int)floorf(u), vi = (int)floorf(v);
  if (ui >= 0 && ui < g_w && vi >= 0 && vi < g_h) {
    *out = g_floor[vi * g_w + ui];
    return true;
  }
  return Ground_Sample(gr, ui, vi, out);   // (DrawTerrain counts these)
}

// --- ray casting the raised room ---
//
// Every screen pixel's ray walks the room's 8x8 cells (a grid traversal, like
// a voxel renderer) from where it comes down to the tallest wall, until it
// hits a raised surface or reaches the ground. Object cells are walked again
// pixel by pixel (g_praise). The face that was hit decides the art:
//   top     fold-up surfaces show the art `height` rows north (the painted
//           top), flat tops (south walls, ceilings) the art under them;
//   south   the painted face standing up: art z rows north of its base;
//   sides   the same face rows, darkened, the face's edge tile spread
//   north   across the depth (never the floor smeared along the ray).
// With the world curve on, heights are measured from the sphere under the
// ray, so walls stand on the curved floor.

enum { kFace_Top, kFace_South, kFace_North, kFace_East, kFace_West };

typedef struct WallHit {
  float t, z;          // ray parameter, height above the floor
  float hx, hy;        // room pixel coordinates of the hit
  int face, cell, pix; // pix: object pixel index, -1 = whole cell
  bool ground;         // outdoors: the raised ground under the pixel, not what stands on it
} WallHit;

// height of the (curved) floor below frame point (x, y)
static inline float FloorZ(const Cam *cm, float x, float y) {
  if (cm->R == 0.0f)
    return 0.0f;
  float dx = x - cm->tx, dy = y - cm->ty, r2 = dx * dx + dy * dy, R2 = cm->R * cm->R;
  return r2 >= R2 ? -1e9f : sqrtf(R2 - r2) - cm->R;
}

static inline float RayZ(const Cam *cm, const float *d, float t) {
  return cm->oz + t * d[2] - FloorZ(cm, cm->ox + t * d[0], cm->oy + t * d[1]);
}

// one surface of height H between t0 and t1, entered through face `entered`:
// false = the ray passes over it
// B: underside of a bridge deck (rays passing below it go on), 0 = solid
// The ray's height at the last t asked: each cell starts where the one
// before it ended, so a walk takes one RayZ (a square root with the curve
// on) per cell instead of two
typedef struct RayZCache { float t, z; } RayZCache;

static inline float RayZAt(const Cam *cm, const float *d, float t, RayZCache *zc) {
  if (t != zc->t)
    zc->t = t, zc->z = RayZ(cm, d, t);
  return zc->z;
}

static inline bool HitBox(const Cam *cm, const float *d, float t0, float t1, float H, float B, int entered,
                          RayZCache *zc, WallHit *hit) {
  float z0 = RayZAt(cm, d, t0, zc);
  if (z0 < B)
    return false;   // under the deck (rays only go down)
  if (z0 < H) {
    hit->t = t0, hit->z = z0, hit->face = entered;
    return true;
  }
  float z1 = RayZAt(cm, d, t1, zc);
  if (z1 >= H)
    return false;
  hit->t = t0 + (z0 - H) / (z0 - z1) * (t1 - t0);
  hit->z = H, hit->face = kFace_Top;
  return true;
}

// the object pixels of cell (cx, cy) between t0 and t1
static bool CastPixels(const Cam *cm, const float *d, float px0, float py0, float t0, float t1, int cx, int cy,
                       int entered, RayZCache *zc, WallHit *hit) {
  int floor_h = g_hfloor[GridCell(cx, cy)];
  float x = px0 + t0 * d[0], y = py0 + t0 * d[1];
  int x0 = cx * 8, y0 = cy * 8;
  int ix = (int)floorf(x), iy = (int)floorf(y);
  ix = ix < x0 ? x0 : ix > x0 + 7 ? x0 + 7 : ix;
  iy = iy < y0 ? y0 : iy > y0 + 7 ? y0 + 7 : iy;
  int sx = d[0] > 0 ? 1 : -1, sy = d[1] > 0 ? 1 : -1;
  float adx = fabsf(d[0]), ady = fabsf(d[1]);
  float tdx = adx > 1e-9f ? 1.0f / adx : 1e30f, tdy = ady > 1e-9f ? 1.0f / ady : 1e30f;
  float nx = adx > 1e-9f ? t0 + (sx > 0 ? ix + 1 - x : x - ix) / adx : 1e30f;
  float ny = ady > 1e-9f ? t0 + (sy > 0 ? iy + 1 - y : y - iy) / ady : 1e30f;
  float t = t0;
  for (;;) {
    float te = nx < ny ? nx : ny;
    if (te > t1) te = t1;
    int i = (iy & 511) * 512 + (ix & 511);
    int H = floor_h + g_praise[i];
    if (H && HitBox(cm, d, t, te, (float)H, g_hbot[GridCell(cx, cy)], entered, zc, hit)) {
      hit->pix = i;
      return true;
    }
    if (te >= t1)
      return false;
    if (nx < ny) {
      ix += sx, t = nx, nx += tdx;
      entered = sx > 0 ? kFace_West : kFace_East;
      if (ix < x0 || ix > x0 + 7) return false;
    } else {
      iy += sy, t = ny, ny += tdy;
      entered = sy > 0 ? kFace_North : kFace_South;
      if (iy < y0 || iy > y0 + 7) return false;
    }
  }
}

// the forest's pixels of cell (cx, cy) between t0 and t1 (as CastPixels)
static bool CastForest(const Cam *cm, const float *d, float px0, float py0, float t0, float t1, int cx, int cy,
                       int entered, RayZCache *zc, WallHit *hit) {
  float x = px0 + t0 * d[0], y = py0 + t0 * d[1];
  int x0 = cx * 8, y0 = cy * 8;
  int ix = (int)floorf(x), iy = (int)floorf(y);
  ix = ix < x0 ? x0 : ix > x0 + 7 ? x0 + 7 : ix;
  iy = iy < y0 ? y0 : iy > y0 + 7 ? y0 + 7 : iy;
  int sx = d[0] > 0 ? 1 : -1, sy = d[1] > 0 ? 1 : -1;
  float adx = fabsf(d[0]), ady = fabsf(d[1]);
  float tdx = adx > 1e-9f ? 1.0f / adx : 1e30f, tdy = ady > 1e-9f ? 1.0f / ady : 1e30f;
  float nx = adx > 1e-9f ? t0 + (sx > 0 ? ix + 1 - x : x - ix) / adx : 1e30f;
  float ny = ady > 1e-9f ? t0 + (sy > 0 ? iy + 1 - y : y - iy) / ady : 1e30f;
  float t = t0;
  for (;;) {
    float te = nx < ny ? nx : ny;
    if (te > t1) te = t1;
    int i = (iy & (g_fw - 1)) * g_fw + (ix & (g_fw - 1));
    int G = g_fgnd[i];
    if (g_ftop[i] && HitBox(cm, d, t, te, (float)(G + g_ftop[i]), (float)(G + g_fbot[i]), entered, zc, hit)) {
      hit->pix = i, hit->ground = false;
      return true;
    }
    // the raised ground under it (open undersides show it)
    if (G && HitBox(cm, d, t, te, (float)G, 0.0f, entered, zc, hit)) {
      hit->pix = i, hit->ground = true;
      return true;
    }
    if (te >= t1)
      return false;
    if (nx < ny) {
      ix += sx, t = nx, nx += tdx;
      entered = sx > 0 ? kFace_West : kFace_East;
      if (ix < x0 || ix > x0 + 7) return false;
    } else {
      iy += sy, t = ny, ny += tdy;
      entered = sy > 0 ? kFace_North : kFace_South;
      if (iy < y0 || iy > y0 + 7) return false;
    }
  }
}

static bool CastWalls(const Cam *cm, const Ground *gr, const float *d, float t_end, WallHit *hit) {
  // rays going up still hit what stands taller than the camera (raised
  // ground outdoors, the houses on it) until they climb past the tallest
  float t = 0.0f;
  if (d[2] >= 0) {
    if (cm->oz >= g_hmax)
      return false;
    if (d[2] > 1e-6f)
      t_end = fminf(t_end, (g_hmax - cm->oz) / d[2]);
  } else if (cm->oz > g_hmax) {
    t = (g_hmax - cm->oz) / d[2];
  }
  if (t >= t_end)
    return false;
  // room pixel coordinates along the ray: (px0, py0) + t * d
  float px0 = gr->org_x + cm->ox, py0 = gr->org_y + cm->oy;
  float x = px0 + t * d[0], y = py0 + t * d[1];
  int cx = (int)floorf(x * 0.125f), cy = (int)floorf(y * 0.125f);
  int sx = d[0] > 0 ? 1 : -1, sy = d[1] > 0 ? 1 : -1;
  float adx = fabsf(d[0]), ady = fabsf(d[1]);
  float tdx = adx > 1e-9f ? 8.0f / adx : 1e30f, tdy = ady > 1e-9f ? 8.0f / ady : 1e30f;
  float nx = adx > 1e-9f ? t + (sx > 0 ? (cx + 1) * 8 - x : x - cx * 8) / adx : 1e30f;
  float ny = ady > 1e-9f ? t + (sy > 0 ? (cy + 1) * 8 - y : y - cy * 8) / ady : 1e30f;
  int entered = kFace_Top;   // starting inside a cell: as if from above
  RayZCache zc = { -1.0f, 0.0f };
  for (;;) {
    float te = nx < ny ? nx : ny;
    if (te > t_end) te = t_end;
    int c = GridCell(cx, cy);
    if (gr->clip && ((cx < gr->x0 >> 3 && sx < 0) || (cx >= gr->x1 >> 3 && sx > 0) ||
                     (cy < gr->y0 >> 3 && sy < 0) || (cy >= gr->y1 >> 3 && sy > 0)))
      return false;   // left the room for good
    if (g_grid_out && ((cx < g_gx0 && sx < 0) || (cx >= g_gx0 + g_fwc && sx > 0) ||
                       (cy < g_gy0 && sy < 0) || (cy >= g_gy0 + g_fwc && sy > 0)))
      return false;   // left the 3D window for good
    if (g_hmap[c] && Ground_InRoom(gr, cx * 8, cy * 8) &&
        (!g_grid_out || ((unsigned)(cx - g_gx0) < (unsigned)g_fwc && (unsigned)(cy - g_gy0) < (unsigned)g_fwc))) {
      bool got;
      if (g_grid_out) {
        // a cell the ray passes over whole needs no walk through its pixels
        // (with terrain nearly every cell is raised)
        float za = RayZAt(cm, d, t, &zc), zb = RayZAt(cm, d, te, &zc);
        got = (za < zb ? za : zb) < g_hmap[c] + 1.0f && CastForest(cm, d, px0, py0, t, te, cx, cy, entered, &zc, hit);
      } else if (g_partial[c]) {
        got = CastPixels(cm, d, px0, py0, t, te, cx, cy, entered, &zc, hit);
      } else {
        hit->pix = -1;
        got = HitBox(cm, d, t, te, g_hmap[c], g_hbot[c], entered, &zc, hit);
      }
      if (got) {
        hit->cell = c;
        hit->hx = px0 + hit->t * d[0], hit->hy = py0 + hit->t * d[1];
        return true;
      }
    }
    if (te >= t_end)
      return false;
    if (nx < ny) {
      cx += sx, t = nx, nx += tdx;
      entered = sx > 0 ? kFace_West : kFace_East;
    } else {
      cy += sy, t = ny, ny += tdy;
      entered = sy > 0 ? kFace_North : kFace_South;
    }
  }
}

// art for a hit, at frame coordinates (*fu, *fv); false = nothing there
static bool ShadeWall(const Ground *gr, const WallHit *h, uint32 *out, float *fu, float *fv) {
  // a point just inside the surface that was hit
  float ix = h->hx, iy = h->hy;
  switch (h->face) {
  case kFace_East: ix -= 0.5f; break;
  case kFace_West: ix += 0.5f; break;
  case kFace_South: iy -= 0.5f; break;
  case kFace_North: iy += 0.5f; break;
  }
  if (g_grid_out) {
    // the forest: tops are their own art, seen from above. A crown's sides
    // show the leaves around them, dark below the rim (the trunk in its
    // shadow). The others stand on a band of art rows at their south end (the
    // roots, the hedge's edge); the top behind it stretches back to its own art.
    if (h->ground) {
      // raised ground: the top shows its own art; a cliff's top the ground just
      // above the cliff art, its south face that art squeezed onto its height;
      // other faces (ramps, ground beside water) the ground art near them
      int G = g_fgnd[h->pix], gb = g_fgband[h->pix], k = g_fgdown[h->pix], shade = 256;
      float front = floorf(iy) + k + 1.0f, au = ix, av = iy, z = h->z;
      switch (h->face) {
      case kFace_Top:
        if (gb)
          av = front - gb - 1.0f - k * 0.5f;
        break;
      case kFace_South:
        av = gb ? front - 0.5f - z / (G ? G : 1) * gb : front - 0.5f - (G - z) * 0.5f;
        shade = 210;
        break;
      case kFace_East: au = ix - (G - z) * 0.5f, shade = 180; break;
      case kFace_West: au = ix + (G - z) * 0.5f, shade = 164; break;
      case kFace_North: av = iy + (G - z) * 0.5f, shade = 150; break;
      }
      if (h->face == kFace_Top && g_ftop[h->pix] && g_fbot[h->pix])
        shade = 176;   // under an overhang
      *fu = au - gr->org_x, *fv = av - gr->org_y;
      if (!SampleSurface(gr, *fu, *fv, out))
        return false;
      if (shade < 256)
        *out = (*out & 0xff000000) | Lerp(*out, 0, 256 - shade);
      return true;
    }
    int top = g_ftop[h->pix], band = g_fband[h->pix], shade = 256;
    float front = floorf(iy) + g_fdown[h->pix] + 1.0f, d = g_fdown[h->pix] + 0.5f;
    float z = h->z - g_fgnd[h->pix], au = ix, av = iy;
    if (band == kForestSmallTree && z < kSmallTreeRim) {
      av = front - 0.5f - z * 10.0f / kSmallTreeRim;
      shade = h->face == kFace_South ? 208 : h->face == kFace_North ? 150 : 176;
    } else if (!band || band == kForestSmallTree || band == kForestBush) {
      float in = (top - z) * 0.5f;
      switch (h->face) {
      case kFace_Top: break;
      case kFace_South: av = iy - in, shade = 208; break;
      case kFace_East: au = ix - in, shade = 180; break;
      case kFace_West: au = ix + in, shade = 164; break;
      case kFace_North: av = iy + in, shade = 150; break;
      }
      if (!band && z < kForestRim)
        shade = shade * 7 / 16;
    } else if (band == kForestStatue) {
      av = front - 0.5f - (h->face == kFace_Top ? top : z);
      shade = h->face == kFace_North ? 170 : h->face == kFace_East || h->face == kFace_West ? 200 : 256;
    } else if (band == kForestPlainFace) {
      // the fill a little way in: the art of the edge itself, a scalloped
      // outline running along the rows, stretched up into stripes
      float in = 12.0f + z * 0.5f;
      switch (h->face) {
      case kFace_Top: break;
      case kFace_South: av = front - in, shade = 200; break;
      case kFace_East: au = ix - in, shade = 180; break;
      case kFace_West: au = ix + in, shade = 164; break;
      case kFace_North: av = iy + in, shade = 150; break;
      }
    } else {
      switch (h->face) {
      case kFace_Top:
        if (d < 2 * band)
          av = front - band - d * 0.5f;
        break;
      case kFace_South: av = front - 0.5f - z * band / top; break;
      case kFace_East: au = ix - z, shade = 196; break;
      case kFace_West: au = ix + z, shade = 176; break;
      case kFace_North: av = iy + z, shade = 160; break;
      }
    }
    *fu = au - gr->org_x, *fv = av - gr->org_y;
    if (!SampleSurface(gr, *fu, *fv, out))
      return false;
    if (shade < 256)
      *out = (*out & 0xff000000) | Lerp(*out, 0, 256 - shade);
    return true;
  }
  int c = h->cell;
  // heights above the cell's own floor (the upper level is raised whole)
  float f = g_hfloor[c];
  bool floor_pix = h->pix >= 0 && !g_praise[h->pix];
  float H = floor_pix ? 0 : h->pix >= 0 ? g_praise[h->pix] : g_hmap[c] - f;
  float z = h->z - f;
  z = z < 0 ? 0 : z > H ? H : z;
  float au = ix, av = iy;
  int shade = 256;
  if (floor_pix || H <= 0) {
    // the raised floor itself: its art under it, the edge rows down its sides
    switch (h->face) {
    case kFace_Top: break;
    case kFace_South: av = iy - fmodf(f - h->z > 0 ? f - h->z : 0, 8.0f), shade = 200; break;
    default: shade = 160; break;
    }
  } else if (h->pix >= 0 && g_pbox[h->pix]) {
    // object box (or chair): seen in 3/4 view, a surface point `d` pixels
    // behind the front and `z` up is drawn z + kt * d rows above the front,
    // scaled by k so the drawing's rows cover the whole box: the face is the
    // lower rows, the top the rows above; a chair's seat front, seat, back
    // and back top in turn
    const ObjBox *bx = &g_boxes[g_pbox[h->pix] - 1];
    float base = floorf(iy) + g_pdown[h->pix] + 1.0f;
    float d = g_pdown[h->pix] + 0.5f;
    // the sides and the back wear the front art at the same height (a
    // chair's back above its seat), wrapped around the box: each side and
    // the back show the whole front once, so the corners meet
    float p = z > bx->seat_h ? z + bx->kt * bx->seat_d : z;
    float face_v = base - 0.5f - p * bx->k;
    float lx = (float)(((h->pix & 511) - bx->x0) & 511) + (ix - floorf(ix));   // across the front
    float across = d * bx->w / bx->depth;
    switch (h->face) {
    case kFace_Top: av = base - (H + bx->kt * d) * bx->k; break;
    case kFace_South: av = base - 0.5f - (z + bx->kt * g_pdown[h->pix]) * bx->k; break;
    case kFace_East: au = ix - lx + bx->w - across, av = face_v, shade = 212; break;
    case kFace_West: au = ix - lx + across, av = face_v, shade = 196; break;
    case kFace_North: au = ix - lx + bx->w - lx, av = face_v, shade = 180; break;
    }
  } else if (h->pix >= 0) {
    // object pixel: its column's face stands at its front, g_pdown rows south
    float base = floorf(iy) + g_pdown[h->pix] + 1.0f;
    switch (h->face) {
    case kFace_Top: av = iy - H; break;
    case kFace_South: av = iy - z; break;
    case kFace_East: av = base - 0.5f - z, shade = 196; break;
    case kFace_West: av = base - 0.5f - z, shade = 176; break;
    case kFace_North: av = base - 0.5f - z, shade = 150; break;
    }
  } else if (g_hfold[c] == 2) {
    // deep south wall: the face looks north from base (its north edge), the
    // art runs south of it, squeezed by g_hartw / H; the top shows what lies
    // beyond (as a north wall's top)
    int row = (int)floorf(iy * 0.125f);
    float base = (float)((row - (row & g_gmask) + g_hbase[c]) * 8);
    float face_v = base + 0.5f + z * g_hartw[c] / (H > 0 ? H : 1.0f);
    switch (h->face) {
    case kFace_Top: av = iy + g_hartw[c]; break;
    case kFace_North: av = face_v, shade = 224; break;
    case kFace_South: av = face_v, shade = 150; break;
    case kFace_East: av = face_v, shade = 196; break;
    case kFace_West: av = face_v, shade = 176; break;
    }
  } else if (g_hfold[c]) {
    int row = (int)floorf(iy * 0.125f);
    float base = (float)((row - (row & g_gmask) + g_hbase[c]) * 8);
    float dd = base - iy;
    float k = dd > 0 ? fmodf(dd, 8.0f) : 0.0f;   // depth into the run, tiled per 8 pixels
    switch (h->face) {
    case kFace_Top: av = iy - H; break;
    case kFace_South: av = iy - z; break;
    case kFace_East: au = ix - k, av = base - 0.5f - z, shade = 196; break;
    case kFace_West: au = ix + k, av = base - 0.5f - z, shade = 176; break;
    case kFace_North: av = base - 0.5f - z, shade = 150; break;
    }
  } else if (g_hfoldx[c]) {
    // east/west wall folded sideways: the face stands at base, the art
    // runs away from the floor; the back and the run's ends show the face art
    int col = (int)floorf(ix * 0.125f);
    float base = (float)((col - (col & g_gmask) + g_hbasex[c]) * 8);
    bool east = g_hfoldx[c] == 1;   // the face looks east, the art lies to its west
    float a = g_hartw[c], dz = 0.5f + z * a / (H > 0 ? H : 1.0f);
    float face_u = east ? base - dz : base + dz;
    // the run's ends: the face art 3 tiles into the run (its own end row is
    // often the dark base trim)
    switch (h->face) {
    case kFace_Top: au = east ? ix - a : ix + a; break;
    case kFace_East: au = face_u, shade = east ? 224 : 150; break;
    case kFace_West: au = face_u, shade = east ? 150 : 224; break;
    case kFace_South: au = face_u, av = iy - 24.0f, shade = 200; break;
    case kFace_North: au = face_u, av = iy + 24.0f, shade = 176; break;
    }
  } else {
    // flat top (south wall, ceiling): its south rows repeat down the face
    switch (h->face) {
    case kFace_Top: break;
    case kFace_South: av = iy - fmodf(f + H - h->z > 0 ? f + H - h->z : 0, 8.0f), shade = 200; break;
    // the other faces: the art lying behind them, z pixels in (one edge
    // pixel smeared up the face looked black)
    case kFace_East: au = ix - z, shade = 196; break;
    case kFace_West: au = ix + z, shade = 176; break;
    case kFace_North: av = iy + z, shade = 160; break;
    }
  }
  *fu = au - gr->org_x, *fv = av - gr->org_y;
  if (!SampleSurface(gr, *fu, *fv, out))
    return false;
  if (shade < 256)
    *out = (*out & 0xff000000) | Lerp(*out, 0, 256 - shade);
  return true;
}

// Worker threads for the ray caster: every pixel is its own ray and only
// reads the room, so the rows are shared out (an atomic row counter) between
// this thread and one worker per extra core
typedef void RowFn(void *ctx, int y);
static struct {
  int n;               // workers, -1 = not started yet
  SDL_sem *go, *done;
  SDL_atomic_t next;
  int rows;
  RowFn *fn;
  void *ctx;
} g_pool = { -1 };

static void Pool_RunRows(void) {
  int y;
  while ((y = SDL_AtomicAdd(&g_pool.next, 1)) < g_pool.rows)
    g_pool.fn(g_pool.ctx, y);
}

static int SDLCALL Pool_Worker(void *arg) {
  (void)arg;
  for (;;) {
    SDL_SemWait(g_pool.go);
    Pool_RunRows();
    SDL_SemPost(g_pool.done);
  }
  return 0;
}

static void ParallelRows(int rows, RowFn *fn, void *ctx) {
  if (g_pool.n < 0) {
    g_pool.n = 0;
    int want = SDL_GetCPUCount() - 1;
    want = want < 0 ? 0 : want > 7 ? 7 : want;
    g_pool.go = SDL_CreateSemaphore(0), g_pool.done = SDL_CreateSemaphore(0);
    for (int i = 0; i < want && g_pool.go && g_pool.done; i++) {
      SDL_Thread *t = SDL_CreateThread(Pool_Worker, "hd3d_rays", NULL);
      if (!t)
        break;
      SDL_DetachThread(t);
      g_pool.n++;
    }
    Hd3d_Log("ray caster: %d worker threads", g_pool.n);
  }
  g_pool.rows = rows, g_pool.fn = fn, g_pool.ctx = ctx;
  SDL_AtomicSet(&g_pool.next, 0);
  for (int i = 0; i < g_pool.n; i++)
    SDL_SemPost(g_pool.go);
  Pool_RunRows();
  for (int i = 0; i < g_pool.n; i++)
    SDL_SemWait(g_pool.done);
}

typedef struct TerrainCtx {
  uint32 *out;
  int pitch_px;
  const Cam *cm;
  const Ground *gr;
  const Sky *sk;
  uint32 fog;
  SDL_atomic_t outside, missing;
} TerrainCtx;

static void DrawTerrainRow(void *ctx, int y) {
  TerrainCtx *tc = (TerrainCtx *)ctx;
  const Cam *cm = tc->cm;
  const Ground *gr = tc->gr;
  const Sky *sk = tc->sk;
  int w = g_w, h = g_h, outside = 0, missing = 0;
  uint32 fog = tc->fog, *out = tc->out;
  int pitch_px = tc->pitch_px;
  uint32 *dst = out + y * pitch_px;
  for (int x = 0; x < w; x++) {
    int i = y * w + x;
    float d[3], u, v, depth;
    Cam_Dir(cm, x + 0.5f, y + 0.5f, &d[0], &d[1], &d[2]);
    bool ground = Cam_Ray(cm, x + 0.5f, y + 0.5f, &u, &v, &depth) && depth < kFogEnd;
    WallHit hit;
    uint32 px;
    bool ok;
    if (CastWalls(cm, gr, d, (ground ? depth : kFogEnd) / cm->F, &hit)) {
      depth = hit.t * cm->F;
      ok = ShadeWall(gr, &hit, &px, &u, &v);
    } else if (ground) {
      int wx = gr->org_x + (int)floorf(u), wy = gr->org_y + (int)floorf(v);
      int pi = (wy & 511) * 512 + (wx & 511);
      if (!g_grid_out && g_partial[GridCell(wx >> 3, wy >> 3)] && g_pcover[pi])
        u += g_pcover[pi] * 16;
      else if (g_grid_out && (unsigned)(wx - g_gx0 * 8) < (unsigned)g_fw && (unsigned)(wy - g_gy0 * 8) < (unsigned)g_fw &&
               g_fcov[(wy & (g_fw - 1)) * g_fw + (wx & (g_fw - 1))])
        u += g_fcov[(wy & (g_fw - 1)) * g_fw + (wx & (g_fw - 1))] * 16;
      ok = Ground_InRoom(gr, wx, wy) && SampleSurface(gr, u, v, &px);
      // under an overhang: its own drawing is on this ground, in shadow
      if (ok && g_grid_out && (unsigned)(wx - g_gx0 * 8) < (unsigned)g_fw && (unsigned)(wy - g_gy0 * 8) < (unsigned)g_fw &&
          g_ftop[(wy & (g_fw - 1)) * g_fw + (wx & (g_fw - 1))])
        px = (px & 0xff000000) | Lerp(px, 0, 176);
    } else {
      dst[x] = Sky_Color(sk, cm, x + 0.5f, y + 0.5f, x, y);
      g_depth[i] = 1e9f, g_uv[i] = kUvNone, g_kind[i] = kKind_Sky;
      continue;
    }
    int su = (int)floorf(u), sv = (int)floorf(v);
    bool in_frame = su >= 0 && su < w && sv >= 0 && sv < h;
    outside += !in_frame;
    g_depth[i] = depth;
    g_uv[i] = PackUv(su, sv);
    g_wuv[i * 2] = u, g_wuv[i * 2 + 1] = v;
    if (!ok) {
      missing++;
      dst[x] = fog, g_kind[i] = kKind_Sky;
      continue;
    }
    g_kind[i] = in_frame ? kKind_Frame : kKind_Outside;
    if (depth > kFogStart) {
      int f = (int)((depth - kFogStart) * (256.0f / (kFogEnd - kFogStart)));
      px = (px & 0xff000000) | Lerp(px, fog, f > 256 ? 256 : f);
    }
    dst[x] = px;
  }
  SDL_AtomicAdd(&tc->outside, outside);
  SDL_AtomicAdd(&tc->missing, missing);
}

static void DrawTerrain(uint32 *out, int pitch_px, const Cam *cm, const Ground *gr, const Sky *sk) {
  TerrainCtx tc = { out, pitch_px, cm, gr, sk, sk->outdoors ? 3u << 24 | sk->horizon : 5u << 24 };
  SDL_AtomicSet(&tc.outside, 0);
  SDL_AtomicSet(&tc.missing, 0);
  // the workers only read the area pictures, made ready here
  bool world = gr->source == kSource_World;
  if (world)
    HdWorld_SampleBegin(gr->org_x - (int)kFogEnd - 256, gr->org_y - (int)kFogEnd - 256,
                        gr->org_x + g_w + (int)kFogEnd + 256, gr->org_y + g_h + (int)kFogEnd + 256);
  ParallelRows(g_h, DrawTerrainRow, &tc);
  if (world)
    HdWorld_SampleEnd();
  g_stat_outside += SDL_AtomicGet(&tc.outside), g_stat_missing += SDL_AtomicGet(&tc.missing);
}

// floor height under frame point (u, v) in the last 3D frame with walls
// (lower = on the lower level: under a bridge, not on it)
static float FloorUnder(float u, float v, bool lower) {
  if (g_depth_valid && g_grid_out && g_terrain) {
    int wx = g_org_x + (int)floorf(u), wy = g_org_y + (int)floorf(v);
    if ((unsigned)(wx - g_gx0 * 8) < (unsigned)g_fw && (unsigned)(wy - g_gy0 * 8) < (unsigned)g_fw)
      return g_fgnd[(wy & (g_fw - 1)) * g_fw + (wx & (g_fw - 1))];
    return 0.0f;
  }
  if (!g_depth_valid || !g_raised)
    return 0.0f;
  int wx = g_org_x + (int)floorf(u), wy = g_org_y + (int)floorf(v);
  int c = GridCell(wx >> 3, wy >> 3);
  // on the lower level: under a bridge's deck, and under any of the upper
  // floor of a two-layer room (the 2D game hides him under BG2 there; he
  // stood on top of it, floating above the floor he walks on)
  if (lower && (g_hbot[c] || (g_holes_room && !g_lower[c & (64 * 64 - 1)])))
    return 0.0f;
  return g_hfloor[c];
}

// The follower (Zelda, the old man, the chest...): its OAM entries, position
// and level, told by Tagalong_Draw each game frame. Its pieces have no owner,
// so it stood on its drawing's bottom, always on the upper level, and was
// taken for a held-up item (put on Link's feet) when above his head
enum { kKey_Follower = 17 };
static int g_fol_first, g_fol_n, g_fol_x, g_fol_y;
static bool g_fol_lower, g_fol_live;

// Sprite_Main, at the start of each game frame: the follower is gone until
// Tagalong_Draw draws it again. Not at the end of each picture: with
// HighRefreshInterpolation a picture can come without a game frame, and then
// the follower was a loose drawing on every other picture (standing elsewhere:
// it flickered between two places)
void Hd3d_SpritesFrame(void) {
  g_fol_live = false;
}

void Hd3d_Follower(int oam_first, int n, int x, int y, bool lower) {
  if (g_hd_neighbor_tick)
    return;
  g_fol_first = oam_first, g_fol_n = n, g_fol_x = x, g_fol_y = y, g_fol_lower = lower, g_fol_live = true;
}

static inline bool IsFollowerOam(int i) {
  return g_fol_live && i >= g_fol_first && i < g_fol_first + g_fol_n;
}

// whether a sprite group is on the lower level: Link by his layer, enemies
// by theirs (sprite_floor)
static bool GroupLower(int key) {
  if (key == 0) return link_is_on_lower_level != 0;
  if (key >= 1 && key <= 16) return sprite_floor[key - 1] != 0;
  if (key >= 160 && key < 176) return sprite_floor[key - 160] != 0;
  if (key == kKey_Follower) return g_fol_lower;
  // loose pieces (his sword beam, bombs, arrows, the boomerang, items): the
  // game does not say whose they are; nearly all are Link's, so his level
  return link_is_on_lower_level != 0;
}

typedef struct Group {
  int key;
  float depth;         // of the feet from the camera, -1 = not drawn
  float ax, ay;        // feet: where the cutout stands on the ground (GroupAnchor)
  int x0, y0, x1, y1;
  bool far;            // drawn from the OAM table (pieces outside the SNES screen)
  uint8 solid_depth;   // furniture sprites: a box this deep (DrawSolidSprite), 0 = a cutout
  uint8 solid_top;     // and the drawing rows on its top
  float solid_vf, solid_fl;   // its front (ground v) and bottom (height)
  int n_ents;
  uint16 ents[40];     // entries of a far group (0-127 OAM, then far pieces), first wins
} Group;

enum { kMaxGroups = 64 };

static const uint8 kObjSizes[8][2] = {   // same as kSpriteSizes in snes/ppu.c
  {8, 16}, {8, 32}, {8, 64}, {16, 32},
  {16, 64}, {32, 64}, {16, 32}, {16, 32}
};

// Group of each OAM entry this frame (OamGroups)
static int g_key_of[128];

static int GroupKey(int oam) {
  return g_key_of[oam];
}

static int UfFind(int *parent, int i) {
  while (parent[i] != i)
    i = parent[i] = parent[parent[i]];
  return i;
}

// Link's pieces are one group, each enemy/NPC slot one group. Pieces with no
// owner (Zelda and the other followers, items, effects) are joined when they
// touch, so a follower's head and body stand up together as one cutout.
//
// Link's own effects (ancillae): the ones drawn at his sword or around him
// (sparkles at the sword's tip, the spin attack's trail, the Cane of Byrna's
// ring, the dash dust, his poof) join his cutout; they place themselves with
// the facing he is drawn with (Hd3d_ViewFacing), so they stay on the sword.
// The hookshot's head and chain links stand each on its own ground spot, so
// the chain lies along the floor instead of standing up as one picture.
enum { kAnc_Loose = 0, kAnc_Link = 1, kAnc_Alone = 2 };

static int AncillaGrouping(int i) {
  switch (g_ancilla_oam_type[i]) {
  case 0x0d: case 0x1e: case 0x23: case 0x26: case 0x2a: case 0x2b:
  case 0x30: case 0x31: case 0x3b: case 0x3c:
    return kAnc_Link;
  case 0x1f:
    return kAnc_Alone;
  default:
    return kAnc_Loose;
  }
}

static void OamGroups(const bool *vis, const int *fx, const int *fy, const int *sz) {
  int parent[128];
  for (int i = 0; i < 128; i++)
    parent[i] = i;
  for (int i = 0; i < 128; i++) {
    if (!vis[i] || g_link_oam_mask[i] || g_sprite_oam_owner[i] < 16 || IsFollowerOam(i) || AncillaGrouping(i))
      continue;
    for (int j = i + 1; j < 128; j++) {
      if (!vis[j] || g_link_oam_mask[j] || g_sprite_oam_owner[j] < 16 || IsFollowerOam(j) || AncillaGrouping(j))
        continue;
      // rectangles overlap or touch (1 pixel gap allowed)
      if (fx[i] <= fx[j] + sz[j] && fx[j] <= fx[i] + sz[i] &&
          fy[i] <= fy[j] + sz[j] && fy[j] <= fy[i] + sz[i]) {
        int a = UfFind(parent, i), b = UfFind(parent, j);
        if (a != b)
          parent[a > b ? a : b] = a < b ? a : b;
      }
    }
  }
  for (int i = 0; i < 128; i++) {
    if (g_link_oam_mask[i])
      g_key_of[i] = 0;                               // Link (body, shield, sword, shadow)
    else if (g_sprite_oam_owner[i] < 16)
      g_key_of[i] = 1 + g_sprite_oam_owner[i];       // an enemy / NPC slot
    else if (IsFollowerOam(i))
      g_key_of[i] = kKey_Follower;
    else if (AncillaGrouping(i) == kAnc_Link)
      g_key_of[i] = 0;                               // on Link's sword / around him
    else
      g_key_of[i] = 32 + UfFind(parent, i);          // touching unowned pieces
  }
}

// Where a group stands. The bottom of its pixel box moved whenever a weapon
// or an attack pose stuck out below the body (a guard turning to Link and
// thrusting its sword down jumped toward the camera and back), so Link and
// each enemy slot stand on their game position instead: 16 pixels below
// the top of the body for enemies, 24 for Link (z left out: a jump lifts
// the picture off its feet). Kept within the box: never below its bottom
// (no rows cut off), and the box is used when the position is far from it.
static void GroupAnchor(Group *g, Ppu *ppu) {
  g->ax = (g->x0 + g->x1 + 1) * 0.5f, g->ay = (float)(g->y1 + 1);
  int key = g->key, wx, wy;
  float link_fx = (int16)(link_x_coord + 8 - BG2HOFS_copy2) - ppu->objBiasX + ppu->extraLeftRight;
  float link_fy = (int16)(link_y_coord + 24 - BG2VOFS_copy2) - ppu->objBiasY;
  // how far the drawing may hang above its feet: things in the air (a pot
  // carried over Link's head or thrown, an item held up) stand on the ground
  // under them, or they slid north across the floor as they rose
  int lift = 0;
  if (key == 0) {
    wx = link_x_coord + 8, wy = link_y_coord + 24;
  } else if (key == kKey_Follower) {
    // placed like Link (its positions are his, a few steps back)
    wx = g_fol_x + 8, wy = g_fol_y + 24;
  } else if (key >= 32 && key < 160) {
    // loose pieces (the item from a chest, held up): on Link while he
    // receives an item or carries something, when above his head
    if (!link_receiveitem_index && !(link_state_bits & 0x80))
      return;
    float cx = (g->x0 + g->x1 + 1) * 0.5f;
    if (fabsf(cx - link_fx) > 16.0f || g->y1 >= link_fy || g->y1 < link_fy - 64.0f)
      return;
    g->ax = cx, g->ay = link_fy;
    return;
  } else {
    int slot = key >= 1 && key <= 16 ? key - 1 : key >= 160 && key < 176 ? key - 160 : -1;
    if (slot < 0 || !sprite_state[slot])
      return;
    if (sprite_state[slot] == 10) {
      // carried: Link's feet
      g->ax = (g->x0 + g->x1 + 1) * 0.5f, g->ay = link_fy;
      return;
    }
    wx = (sprite_x_hi[slot] << 8 | sprite_x_lo[slot]) + 8;
    wy = (sprite_y_hi[slot] << 8 | sprite_y_lo[slot]) + 16;
    lift = sprite_z[slot];
  }
  float fx = (int16)(wx - BG2HOFS_copy2) - ppu->objBiasX + ppu->extraLeftRight;
  float fy = (int16)(wy - BG2VOFS_copy2) - ppu->objBiasY;
  if (fy > g->y1 + 1 + lift) fy = (float)(g->y1 + 1 + lift);
  if (fy < g->y1 + 1 - 32 || fx < g->x0 - 16 || fx > g->x1 + 17)
    return;
  g->ax = fx, g->ay = fy;
}

// Furniture sprites (the throne room's mantle, statues, blocks): solid boxes
// fixed in the room, not cutouts turned to the camera. depth = pixels from
// the front to the back, top = drawing rows shown on the top (the rest stand
// up on the front, at one row per pixel). on_wall: painted on a north
// wall's face in 2D, so it sticks out `depth` pixels from that face, at the
// height the wall's art puts it (a cutout stood inside the wall, hidden).
// e: only that sprite_E (a sprite type shared by several things), 0xff = any
static const struct { uint8 type, e, depth, top, on_wall; } kSolidSprites[] = {
  { 0xee, 0xff, 8, 4, 0 },     // movable mantle (Hyrule Castle throne room)
  { 0x73, 2, 8, 4, 0 },        // sanctuary mantle (0x73 is also the uncle and the priest)
  { 0x1c, 0xff, 12, 6, 0 },    // movable statue
  { 0x38, 0xff, 12, 6, 0 },    // eye statue
  { 0x57, 0xff, 12, 6, 0 },    // desert palace statue
  { 0x8a, 0xff, 12, 6, 0 },    // spike block
  { 0xf2, 0xff, 12, 6, 0 },    // medallion tablet
  { 0x04, 0xff, 3, 0, 1 },     // pull switches on a north wall (pulled down)
  { 0x06, 0xff, 3, 0, 1 },
};

// on_wall sprites: the face of the folded wall the drawing is painted on,
// near column u around row v (frame coordinates): its frame v and floor
static bool WallFaceAt(float u, float v, float *face_v, float *face_floor) {
  if (!g_depth_valid)
    return false;
  int wx = g_org_x + (int)floorf(u), wy = g_org_y + (int)floorf(v);
  for (int k = 0; k < 3; k++, wy -= 8) {
    int row = wy >> 3, c = GridCell(wx >> 3, row);
    if (g_hfold[c] != 1 || g_hmap[c] <= g_hfloor[c] || g_partial[c])
      continue;
    *face_v = (float)((row - (row & g_gmask) + g_hbase[c]) * 8 - g_org_y);
    *face_floor = g_hfloor[c];
    return true;
  }
  return false;
}

static int SolidSprite(int key) {
  int slot = key >= 1 && key <= 16 ? key - 1 : key >= 160 && key < 176 ? key - 160 : -1;
  if (slot < 0 || !sprite_state[slot])
    return -1;
  for (int i = 0; i < (int)(sizeof(kSolidSprites) / sizeof(kSolidSprites[0])); i++)
    if (kSolidSprites[i].type == sprite_type[slot] && (kSolidSprites[i].e == 0xff || kSolidSprites[i].e == sprite_E[slot]))
      return i;
  return -1;
}

static int CompareGroups(const void *a, const void *b) {
  const Group *ga = (const Group *)a, *gb = (const Group *)b;
  // farther away drawn first (with the camera turned, that is not the top)
  if (ga->depth != gb->depth)
    return ga->depth > gb->depth ? -1 : 1;
  return ga->y1 - gb->y1;
}

// OAM entry: visible, frame position and size, the way the PPU places it
// (true positions when ResolveSpritePositions found them, else the raw OAM)
static bool OamEntry(Ppu *ppu, int i, int *fx, int *fy, int *size) {
  int yy = ppu->oam[i * 2] >> 8;
  if (yy == 0xf0 && !(ppu->objYValid && ppu->objShowF0[i]))
    return false;
  int high = ppu->oam[0x100 + (i >> 3)] >> ((i & 7) * 2);
  *size = kObjSizes[ppu->objSize][(high >> 1) & 1];
  int x, y;
  if (ppu->objXValid) {
    x = ppu->objX[i];
  } else {
    x = (ppu->oam[i * 2] & 0xff) + (high & 1) * 256;
    if (x >= 256 + ppu->extraLeftRight)
      x -= 512;
  }
  if (ppu->objYValid)
    y = ppu->objY[i];
  else
    y = yy >= g_h ? yy - 256 : yy;
  *fx = x - ppu->objBiasX + ppu->extraLeftRight;
  *fy = y - ppu->objBiasY;
  return true;
}

// one pixel of an OAM entry (local coordinates), as the PPU fetches it
// Far enemies' pieces, kept out of the real OAM (Sprite_Main in sprite.c)
typedef struct FarPiece {
  int16 x, y;          // relative to the game camera, like the OAM
  uint16 char_flags;   // OAM word 1
  uint8 big, slot;
} FarPiece;
enum { kMaxFarPieces = 256 };
static FarPiece g_far[kMaxFarPieces];
static int g_n_far;

void Hd3d_FarPiecesClear(void) {
  g_n_far = 0;
}

void Hd3d_FarPiece(int slot, int x, int y, uint16 char_flags, int big) {
  if (g_n_far == kMaxFarPieces)
    return;
  FarPiece *f = &g_far[g_n_far++];
  f->x = (int16)x, f->y = (int16)y, f->char_flags = char_flags, f->big = (uint8)big, f->slot = (uint8)slot;
}

static bool OamPixel(Ppu *ppu, int oam1, int col, int row, int size, uint32 *out) {
  if (oam1 & 0x8000) row = size - 1 - row;
  if (oam1 & 0x4000) col = size - 1 - col;
  int obj_adr = (oam1 & 0x100) ? ppu->objTileAdr2 : ppu->objTileAdr1;
  int tile = ((((oam1 & 0xff) >> 4) + (row >> 3)) << 4) | (((oam1 & 0xf) + (col >> 3)) & 0xf);
  const uint16 *a = &ppu->vram[(obj_adr + tile * 16 + (row & 7)) & 0x7fff];
  int bit = 7 - (col & 7);
  int v = (a[0] >> bit & 1) | (a[0] >> (8 + bit) & 1) << 1 | (a[8] >> bit & 1) << 2 | (a[8] >> (8 + bit) & 1) << 3;
  if (!v)
    return false;
  *out = CgramToPixel(ppu, 0x80 + 16 * ((oam1 >> 9) & 7) + v, 4);
  return true;
}

// a furniture group's pixel at frame (x, y), from its OAM entries
static bool SolidPixel(Ppu *ppu, const Group *g, const int *efx, const int *efy, const int *esz, const int *ecf,
                       int x, int y, uint32 *out) {
  for (int e = 0; e < g->n_ents; e++) {
    int i = g->ents[e], lx = x - efx[i], ly = y - efy[i];
    if ((unsigned)lx < (unsigned)esz[i] && (unsigned)ly < (unsigned)esz[i] && OamPixel(ppu, ecf[i], lx, ly, esz[i], out))
      return true;
  }
  return false;
}

// A furniture sprite as a box: its front at solid_vf, `depth` pixels deep,
// its bottom at solid_fl, as tall as the drawing minus the rows on its top. The front shows the drawing upright, the top its top
// rows, the back the front mirrored, the sides the drawing's edge columns.
// Drawn by splatting points of the faces that look at the camera (a box's
// visible faces never cover each other), behind the walls by their depth.
static void DrawSolidSprite(uint32 *out, int pitch_px, const Cam *cm, Ppu *ppu, const Group *g, const int *efx,
                            const int *efy, const int *esz, const int *ecf) {
  int w = g_w, h = g_h;
  float X0 = (float)g->x0, X1 = (float)(g->x1 + 1), Yf = g->solid_vf, D = g->solid_depth, Yb = Yf - D;
  int span = g->y1 - g->y0 + 1, top = g->solid_top < span ? g->solid_top : span - 1;
  float H = (float)(span - top), fl = g->solid_fl;
  // samples per drawing pixel: two per screen pixel at the nearest corner
  float scmax = 0.0f;
  for (int k = 0; k < 8; k++) {
    float sx, sy, sc;
    if (Cam_ToScreenH(cm, k & 1 ? X1 : X0, k & 2 ? Yb : Yf, fl + (k & 4 ? H : 0.0f), &sx, &sy, &sc) && sc > scmax)
      scmax = sc;
  }
  if (scmax <= 0.0f)
    return;
  float step = 0.5f / scmax;
  if (step > 1.0f) step = 1.0f;
  if (step < 0.125f) step = 0.125f;
  // the camera's side of each face (the curve bends the far ground away, but
  // a sprite is near Link, where the world is flat)
  bool south = cm->oy > Yf, north = cm->oy < Yb, west = cm->ox < X0, east = cm->ox > X1;
  // the drawing's edge columns, per row, for the sides
  int8 edge_l[256], edge_r[256];
  for (int r = 0; r < span && r < 256; r++) {
    uint32 c;
    edge_l[r] = edge_r[r] = -1;
    for (int k = 0; k < 4 && edge_l[r] < 0; k++)
      if (SolidPixel(ppu, g, efx, efy, esz, ecf, g->x0 + k, g->y0 + r, &c)) edge_l[r] = (int8)k;
    for (int k = 0; k < 4 && edge_r[r] < 0; k++)
      if (SolidPixel(ppu, g, efx, efy, esz, ecf, g->x1 - k, g->y0 + r, &c)) edge_r[r] = (int8)k;
  }
  for (int f = 0; f < 5; f++) {
    // face f: 0 top, 1 front, 2 back, 3 west, 4 east; (a, b) across and up
    // (the top: across and back)
    if ((f == 1 && !south) || (f == 2 && !north) || (f == 3 && !west) || (f == 4 && !east))
      continue;
    if (f == 0 && cm->oz <= fl + H)
      continue;
    float amax = f <= 2 ? X1 - X0 : D, bmax = f == 0 ? D : H;
    for (float b = step * 0.5f; b < bmax; b += step) {
      for (float a = step * 0.5f; a < amax; a += step) {
        float u, v, z;
        int col, row;
        if (f == 0) {
          u = X0 + a, v = Yf - b, z = H;
          col = g->x0 + (int)a, row = top ? g->y0 + top - 1 - (int)(b * top / D) : g->y0;
        } else {
          z = b, row = g->y1 - (int)b;
          int r = row - g->y0;
          if (f == 1) u = X0 + a, v = Yf, col = g->x0 + (int)a;
          else if (f == 2) u = X1 - a, v = Yb, col = g->x0 + (int)a;   // seen from behind: mirrored
          else if (f == 3) u = X0, v = Yf - a, col = edge_l[r] < 0 ? -1 : g->x0 + edge_l[r];
          else u = X1, v = Yf - a, col = edge_r[r] < 0 ? -1 : g->x1 - edge_r[r];
          if (col < 0)
            continue;
        }
        float sx, sy, sc;
        if (!Cam_ToScreenH(cm, u, v, fl + z, &sx, &sy, &sc))
          continue;
        int px = (int)floorf(sx), py = (int)floorf(sy);
        if ((unsigned)px >= (unsigned)w || (unsigned)py >= (unsigned)h)
          continue;
        int p = py * w + px;
        if (g_depth_valid && g_depth[p] < cm->F / sc - 2.0f)
          continue;   // a wall in front
        uint32 c;
        if (!SolidPixel(ppu, g, efx, efy, esz, ecf, col, row, &c))
          continue;
        if (f >= 3)
          c = (c & 0xff000000) | Lerp(c, 0, 256 - (f == 3 ? 176 : 196));
        else if (f == 2)
          c = (c & 0xff000000) | Lerp(c, 0, 256 - 150);
        out[py * pitch_px + px] = c, g_uv[p] = PackUv(col, row), g_kind[p] = kKind_Sprite;
      }
    }
  }
}

static int g_stat_far_groups;
static bool g_dump_request;   // sprite dump to the log on the next 3D frame (key 6)

void Hd3d_RequestDump(void) {
  g_dump_request = true;
  Hd3d_Log("sprite dump requested (key 6)%s", g_active_last ? "" : ": the 3D view is off, it runs on the next 3D frame");
}

static int DrawSprites(uint32 *out, int pitch_px, const Cam *cm, Ppu *ppu) {
  int w = g_w, h = g_h;
  Group groups[kMaxGroups];
  int16 key_to_group[32 + 128 + 16];   // + far enemies (160 + slot)
  memset(key_to_group, 0xff, sizeof(key_to_group));
  int n = 0;

  // Groups with a piece outside the SNES screen are drawn entirely from the
  // OAM table (the PPU only drew their on-screen part)
  bool far_key[32 + 128 + 16];
  memset(far_key, 0, sizeof(far_key));
  // far pieces need their true positions (ResolveSpritePositions runs while
  // the draw distance is on)
  bool far_ok = ppu->objXValid && ppu->objYValid && g_view3d_dist > 0;
  // entries: 0-127 the OAM, then the far enemies' pieces
  static int efx[128 + kMaxFarPieces], efy[128 + kMaxFarPieces], esz[128 + kMaxFarPieces];
  static int ecf[128 + kMaxFarPieces];
  bool evis[128];
  for (int i = 0; i < 128; i++)
    ecf[i] = ppu->oam[i * 2 + 1];
  for (int i = 0; i < 128; i++)
    evis[i] = OamEntry(ppu, i, &efx[i], &efy[i], &esz[i]);
  OamGroups(evis, efx, efy, esz);
  for (int i = 0; i < 128; i++) {
    if (far_ok && evis[i] && (efx[i] < 0 || efy[i] < 0 || efx[i] + esz[i] > w || efy[i] + esz[i] > h))
      far_key[GroupKey(i)] = true;
  }

  bool dump = g_dump_request;
  g_dump_request = false;
  g_log_keep = dump;
  int captured[128];   // pixels the PPU drew for each OAM entry (dump only)
  if (dump)
    memset(captured, 0, sizeof(captured));
  memset(g_group_map, 0, w * h);
  for (int i = 0; i < w * h; i++) {
    uint8 o = g_owner[i];
    if (o >= 128)
      continue;
    if (dump)
      captured[o]++;
    // a pixel credited to an entry far from where that entry is: leave it
    // out, or its group's box (and feet) stretched across the frame and part
    // of the sprite was stood up in the wrong place
    {
      int x = i % w, y = i / w, sz = esz[o];
      int scale = ppu->objScale[o];
      int m = 2 + (scale ? IntMax(((sz * scale >> 8) - sz + 1) >> 1, 0) : 0);
      if (!evis[o] || x < efx[o] - m || x >= efx[o] + sz + m || y < efy[o] - m || y >= efy[o] + sz + m)
        continue;
    }
    int key = GroupKey(o);
    if (far_key[key])
      continue;
    int gi = key_to_group[key];
    if (gi < 0) {
      if (n == kMaxGroups)
        continue;
      gi = key_to_group[key] = n++;
      groups[gi].key = key, groups[gi].far = false, groups[gi].n_ents = 0;
      groups[gi].x0 = groups[gi].y0 = 1 << 20;
      groups[gi].x1 = groups[gi].y1 = -(1 << 20);
    }
    Group *g = &groups[gi];
    int x = i % w, y = i / w;
    if (x < g->x0) g->x0 = x;
    if (x > g->x1) g->x1 = x;
    if (y < g->y0) g->y0 = y;
    if (y > g->y1) g->y1 = y;
    g_group_map[i] = (uint8)(gi + 1);
  }
  int far_groups = 0;
  for (int i = 0; i < 128; i++) {
    if (!evis[i] || !far_key[GroupKey(i)])
      continue;
    int key = GroupKey(i);
    int gi = key_to_group[key];
    if (gi < 0) {
      if (n == kMaxGroups)
        continue;
      gi = key_to_group[key] = n++;
      groups[gi].key = key, groups[gi].far = true, groups[gi].n_ents = 0;
      groups[gi].x0 = groups[gi].y0 = 1 << 20;
      groups[gi].x1 = groups[gi].y1 = -(1 << 20);
      far_groups++;
    }
    Group *g = &groups[gi];
    if (g->n_ents == (int)(sizeof(g->ents) / sizeof(g->ents[0])))
      continue;
    g->ents[g->n_ents++] = (uint16)i;
    if (efx[i] < g->x0) g->x0 = efx[i];
    if (efx[i] + esz[i] - 1 > g->x1) g->x1 = efx[i] + esz[i] - 1;
    if (efy[i] < g->y0) g->y0 = efy[i];
    if (efy[i] + esz[i] - 1 > g->y1) g->y1 = efy[i] + esz[i] - 1;
  }
  // far enemies (kept out of the OAM): one group per enemy slot
  for (int p = 0; p < g_n_far; p++) {
    const FarPiece *f = &g_far[p];
    int e = 128 + p;
    efx[e] = f->x - ppu->objBiasX + ppu->extraLeftRight;
    efy[e] = f->y - ppu->objBiasY;
    esz[e] = kObjSizes[ppu->objSize][f->big & 1];
    ecf[e] = f->char_flags;
    int key = 160 + (f->slot & 15);
    int gi = key_to_group[key];
    if (gi < 0) {
      if (n == kMaxGroups)
        continue;
      gi = key_to_group[key] = n++;
      groups[gi].key = key, groups[gi].far = true, groups[gi].n_ents = 0;
      groups[gi].x0 = groups[gi].y0 = 1 << 20;
      groups[gi].x1 = groups[gi].y1 = -(1 << 20);
      far_groups++;
    }
    Group *g = &groups[gi];
    if (g->n_ents == (int)(sizeof(g->ents) / sizeof(g->ents[0])))
      continue;
    g->ents[g->n_ents++] = (uint16)e;
    if (efx[e] < g->x0) g->x0 = efx[e];
    if (efx[e] + esz[e] - 1 > g->x1) g->x1 = efx[e] + esz[e] - 1;
    if (efy[e] < g->y0) g->y0 = efy[e];
    if (efy[e] + esz[e] - 1 > g->y1) g->y1 = efy[e] + esz[e] - 1;
  }
  g_stat_far_groups += far_groups;
  if (dump) {
    Hd3d_Log("=== sprite dump: module=%d sub=%d room=%d area=0x%02x indoors=%d tilt=%.1f dist=%s objXValid=%d objYValid=%d "
             "bias=%d,%d objSize=%d far pieces=%d groups=%d",
             main_module_index, submodule_index, dungeon_room_index, BYTE(overworld_screen_index), player_is_indoors,
             g_angle, kDistNames[g_view3d_dist], ppu->objXValid, ppu->objYValid, ppu->objBiasX, ppu->objBiasY,
             ppu->objSize, g_n_far, n);
    for (int i = 0; i < 128; i++) {
      if (!evis[i] && !captured[i])
        continue;
      int cf = ecf[i], o = g_sprite_oam_owner[i];
      Hd3d_Log("  oam %3d: %s frame=(%d,%d) size=%d tile=0x%03x pal=%d prio=%d flip=%c%c owner=%s%d key=%d far=%d "
               "captured_px=%d",
               i, evis[i] ? "vis " : "HID ", efx[i], efy[i], esz[i], cf & 0x1ff, (cf >> 9) & 7, (cf >> 12) & 3,
               (cf & 0x4000) ? 'H' : '-', (cf & 0x8000) ? 'V' : '-',
               g_link_oam_mask[i] ? "link" : o < 16 ? "slot" : "none", o < 16 ? o : -1, GroupKey(i),
               far_key[GroupKey(i)], captured[i]);
    }
    for (int p = 0; p < g_n_far; p++)
      Hd3d_Log("  far piece %d: slot=%d cam-rel=(%d,%d) tile=0x%03x pal=%d big=%d", p, g_far[p].slot, g_far[p].x,
               g_far[p].y, g_far[p].char_flags & 0x1ff, (g_far[p].char_flags >> 9) & 7, g_far[p].big);
  }
  if (n == 0)
    return 0;
  // sort far to near, remembering each group's id in g_group_map
  for (int i = 0; i < n; i++) {
    Group *g = &groups[i];
    // its own OAM entries (overlap fill below). Link and the follower walk
    // over each other: their box is their entries' whole drawing, not only
    // the pixels the other one left them in 2D
    if (!g->far) {
      g->n_ents = 0;
      for (int e = 0; e < 128 && g->n_ents < (int)(sizeof(g->ents) / sizeof(g->ents[0])); e++)
        if (evis[e] && GroupKey(e) == g->key)
          g->ents[g->n_ents++] = (uint16)e;
      for (int e = 0; (g->key == 0 || g->key == kKey_Follower) && e < g->n_ents; e++) {
        int k = g->ents[e];
        g->x0 = IntMax(IntMin(g->x0, efx[k]), 0), g->x1 = IntMin(IntMax(g->x1, efx[k] + esz[k] - 1), w - 1);
        g->y0 = IntMax(IntMin(g->y0, efy[k]), 0), g->y1 = IntMin(IntMax(g->y1, efy[k] + esz[k] - 1), h - 1);
      }
    }
    GroupAnchor(g, ppu);
    // furniture: its box from its OAM entries (pixels Link covers in the 2D
    // frame are still there), standing at the front, the drawing's bottom
    int s = SolidSprite(g->key);
    g->solid_depth = 0;
    if (s >= 0) {
      if (!g->far) {
        g->n_ents = 0;
        for (int e = 0; e < 128 && g->n_ents < (int)(sizeof(g->ents) / sizeof(g->ents[0])); e++)
          if (evis[e] && GroupKey(e) == g->key)
            g->ents[g->n_ents++] = (uint16)e;
      }
      if (g->n_ents) {
        g->x0 = g->y0 = 1 << 20, g->x1 = g->y1 = -(1 << 20);
        for (int e = 0; e < g->n_ents; e++) {
          int k = g->ents[e];
          g->x0 = IntMin(g->x0, efx[k]), g->x1 = IntMax(g->x1, efx[k] + esz[k] - 1);
          g->y0 = IntMin(g->y0, efy[k]), g->y1 = IntMax(g->y1, efy[k] + esz[k] - 1);
        }
        g->solid_depth = kSolidSprites[s].depth, g->solid_top = kSolidSprites[s].top;
        float cx = (g->x0 + g->x1 + 1) * 0.5f, face, ff;
        g->solid_vf = (float)(g->y1 + 1);
        g->solid_fl = FloorUnder(cx, g->solid_vf, GroupLower(g->key));
        bool on_wall = kSolidSprites[s].on_wall && WallFaceAt(cx, (g->y0 + g->y1) * 0.5f, &face, &ff);
        if (on_wall) {
          // the wall shows drawing row r at height face - r above its floor
          g->solid_vf = face + g->solid_depth;
          g->solid_fl = ff + face - (g->y1 + 1);
        }
        g->ax = cx, g->ay = g->solid_vf;
        if (dump)
          Hd3d_Log("  group key=%d: furniture sprite 0x%02x, a box %dx%d, %d deep, front v=%.0f bottom z=%.0f%s", g->key,
                   kSolidSprites[s].type, g->x1 - g->x0 + 1, g->y1 - g->y0 + 1 - g->solid_top, g->solid_depth,
                   g->solid_vf, g->solid_fl, on_wall ? " (on a wall)" : kSolidSprites[s].on_wall ? " (no wall found)" : "");
      }
    }
    g->key = g->key << 8 | i;
    float sx, sy, sc;
    g->depth = Cam_ToScreenH(cm, g->ax, g->ay, FloorUnder(g->ax, g->ay, GroupLower(g->key >> 8)), &sx, &sy, &sc)
                   ? cm->F / sc : -1.0f;
  }
  qsort(groups, n, sizeof(Group), CompareGroups);

  for (int gi = 0; gi < n; gi++) {
    Group *g = &groups[gi];
    int id = (g->key & 0xff) + 1;
    float ax = g->ax, ay = g->ay;   // feet
    float sx, sy, sc;
    if (!Cam_ToScreenH(cm, ax, ay, FloorUnder(ax, ay, GroupLower(g->key >> 8)), &sx, &sy, &sc)) {
      if (dump)
        Hd3d_Log("  group key=%d far=%d box=(%d,%d)-(%d,%d): NOT DRAWN (behind the camera)", g->key >> 8, g->far,
                 g->x0, g->y0, g->x1, g->y1);
      continue;
    }
    // far away: same fog as the ground, gone at the fog end
    float depth = cm->F / sc;
    if (dump)
      Hd3d_Log("  group key=%d far=%d box=(%d,%d)-(%d,%d) pieces=%d -> screen feet=(%.0f,%.0f) scale=%.2f%s",
               g->key >> 8, g->far, g->x0, g->y0, g->x1, g->y1, g->n_ents, sx, sy, sc,
               depth >= kFogEnd ? " NOT DRAWN (past the fog)" : "");
    if (depth >= kFogEnd)
      continue;
    if (g->solid_depth) {
      DrawSolidSprite(out, pitch_px, cm, ppu, g, efx, efy, esz, ecf);
      continue;
    }
    // Where another sprite covers this one in 2D (Zelda walking right behind
    // Link: the PPU keeps only the lower OAM index), the side buffer has the
    // other one's pixels; in 3D they stand apart, so this one had a hole of
    // the other's shape, and the game swaps their OAM order as they move
    // (Tagalong_Draw): the holes flickered. Those pixels come from this
    // group's own OAM entries instead
    // behind a wall: the wall's pixels are nearer than the feet
    float zlimit = depth - 4.0f;
    // the distance fog, as on the ground at its feet (fades out, no pop)
    int fogf = depth > kFogStart ? (int)((depth - kFogStart) * (256.0f / (kFogEnd - kFogStart))) : 0;
    if (fogf > 256) fogf = 256;
#define SPRITE_FOG(c) (fogf ? ((c) & 0xff000000) | (Lerp((c), g_fog_px, fogf) & 0xffffff) : (c))
    float inv = 1.0f / sc;
    int dx0 = (int)floorf(sx + (g->x0 - ax) * sc), dx1 = (int)ceilf(sx + (g->x1 + 1 - ax) * sc);
    // rows below the feet (a weapon held down, the shadow) lie in front
    int dy0 = (int)floorf(sy + (g->y0 - ay) * sc), dy1 = (int)ceilf(sy + (g->y1 + 1 - ay) * sc);
    if (dx0 < 0) dx0 = 0;
    if (dy0 < 0) dy0 = 0;
    if (dx1 > w) dx1 = w;
    if (dy1 > h) dy1 = h;
    for (int y = dy0; y < dy1; y++) {
      int vy = (int)floorf(ay + (y + 0.5f - sy) * inv);
      if (vy < g->y0 || vy > g->y1)
        continue;
      uint32 *dst = out + y * pitch_px;
      if (!g->far) {
        const uint8 *gm = g_group_map + vy * w;
        const uint32 *src = g_side + vy * w;
        for (int x = dx0; x < dx1; x++) {
          int vx = (int)floorf(ax + (x + 0.5f - sx) * inv);
          if (vx < g->x0 || vx > g->x1 || (g_depth_valid && g_depth[y * w + x] < zlimit))
            continue;
          if (gm[vx] == id) {
            dst[x] = SPRITE_FOG(src[vx]), g_uv[y * w + x] = PackUv(vx, vy), g_kind[y * w + x] = kKind_Sprite;
          } else if (gm[vx]) {
            for (int e = 0; e < g->n_ents; e++) {
              int i = g->ents[e], lx = vx - efx[i], ly = vy - efy[i];
              uint32 c;
              if ((unsigned)lx < (unsigned)esz[i] && (unsigned)ly < (unsigned)esz[i] &&
                  OamPixel(ppu, ecf[i], lx, ly, esz[i], &c)) {
                dst[x] = SPRITE_FOG(c), g_uv[y * w + x] = PackUv(vx, vy), g_kind[y * w + x] = kKind_Sprite;
                break;
              }
            }
          }
        }
      } else {
        for (int x = dx0; x < dx1; x++) {
          int vx = (int)floorf(ax + (x + 0.5f - sx) * inv);
          if (vx < g->x0 || vx > g->x1)
            continue;
          for (int e = 0; e < g->n_ents; e++) {
            int i = g->ents[e], lx = vx - efx[i], ly = vy - efy[i];
            uint32 c;
            if ((unsigned)lx < (unsigned)esz[i] && (unsigned)ly < (unsigned)esz[i] &&
                OamPixel(ppu, ecf[i], lx, ly, esz[i], &c)) {
              if (!(g_depth_valid && g_depth[y * w + x] < zlimit))
                dst[x] = SPRITE_FOG(c), g_uv[y * w + x] = PackUv(vx, vy), g_kind[y * w + x] = kKind_Sprite;
              break;
            }
          }
        }
      }
    }
#undef SPRITE_FOG
  }
  return n;
}

static void DrawOverlay(uint32 *out, int pitch_px) {
  // BG3 (HUD, dialogue boxes, menus) stays flat where the 2D game put it
  for (int y = 0; y < g_h; y++) {
    const uint32 *src = g_side + y * g_w;
    uint32 *dst = out + y * pitch_px;
    for (int x = 0; x < g_w; x++)
      if ((src[x] >> 24 & 0xf) == 2)
        dst[x] = src[x];
  }
}

// Debug trace (View3DDebug): see hd_3d.h
static void DebugTrace(void) {
  static uint32 scene = 0xffffffff, last_line;
  static int wait = -1;
  static uint8 seen[256];       // sprite types already dumped in this scene
  static uint32 last_new;
  uint32 now = SDL_GetTicks();
  uint32 key = (player_is_indoors ? 0x80000000u | (uint32)dungeon_room_index << 8 : (uint32)overworld_area_index << 8) ^
               (uint32)main_tile_theme_index << 16 ^ (uint32)aux_tile_theme_index << 24 ^ sprite_graphics_index;
  g_log_keep = true;
  if (key != scene || g_dbg_restart) {
    scene = key, g_dbg_restart = false;
    memset(seen, 0, sizeof(seen));
    if (player_is_indoors)
      Hd3d_Log("=== debug: room %d (0x%03x), module %d/%d, tilesets main %d aux %d sprite gfx %d, link (%d, %d) ===",
               dungeon_room_index, dungeon_room_index, main_module_index, submodule_index,
               main_tile_theme_index, aux_tile_theme_index, sprite_graphics_index, link_x_coord, link_y_coord);
    else
      Hd3d_Log("=== debug: area 0x%02x (screen 0x%02x), module %d/%d, tilesets main %d aux %d sprite gfx %d, link (%d, %d) ===",
               overworld_area_index, BYTE(overworld_screen_index), main_module_index, submodule_index,
               main_tile_theme_index, aux_tile_theme_index, sprite_graphics_index, link_x_coord, link_y_coord);
    wait = 45;   // dump once the graphics and sprites have loaded
  }
  // a sprite type not seen yet in this scene: dump the sprites (at most every 2 s)
  bool fresh = false;
  for (int k = 0; k < 16; k++) {
    if (sprite_state[k] && !seen[sprite_type[k]])
      seen[sprite_type[k]] = 1, fresh = true;
  }
  if (wait > 0 && --wait == 0) {
    Hd3d_Log("debug: auto dump (scene)");
    g_dump_request = true;
    if (g_view3d_walls) {
      g_room_dump_request = true;
      if (g_tiles_ready)
        LoadTileOverrides();
      g_og_loaded = false;
    }
    last_new = now;
  } else if (fresh && wait <= 0 && now - last_new > 2000) {
    Hd3d_Log("debug: auto dump (new sprite type)");
    g_dump_request = true;
    last_new = now;
  }
  if (now - last_line >= 1000) {
    last_line = now;
    char buf[1024];
    int n = snprintf(buf, sizeof(buf), "trace: m%d/%d %s 0x%03x ts %d/%d/%d link (%d, %d) z %d %s dir %d | sprites:",
                     main_module_index, submodule_index, player_is_indoors ? "room" : "area",
                     player_is_indoors ? dungeon_room_index : overworld_area_index,
                     main_tile_theme_index, aux_tile_theme_index, sprite_graphics_index,
                     link_x_coord, link_y_coord, (int16)link_z_coord, link_is_on_lower_level ? "lower" : "upper",
                     link_direction_facing);
    int live = 0;
    for (int k = 0; k < 16 && n < (int)sizeof(buf) - 64; k++) {
      if (!sprite_state[k])
        continue;
      live++;
      n += snprintf(buf + n, sizeof(buf) - n, " %d:%02x/%d st%02x ai%d (%d,%d) z%d f%d", k, sprite_type[k],
                    sprite_subtype[k], sprite_state[k], sprite_ai_state[k],
                    sprite_x_lo[k] | sprite_x_hi[k] << 8, sprite_y_lo[k] | sprite_y_hi[k] << 8,
                    sprite_z[k], sprite_floor[k]);
    }
    if (!live)
      snprintf(buf + n, sizeof(buf) - n, " none");
    Hd3d_Log("%s", buf);
  }
  g_log_keep = false;
}

void Hd3d_EndFrame(uint8 *pixels, int pitch, int width, int height) {
  g_wuv_ready = false;
  if (!g_active_last || width != g_w || height != g_h)
    return;
  if (g_view3d_debug)
    DebugTrace();
  uint64 t0 = SDL_GetPerformanceCounter();
  int pitch_px = pitch / 4;
  for (int y = 0; y < height; y++)
    memcpy(g_floor + y * width, pixels + y * pitch, width * 4);

  Ground gr;
  Ground_Setup(&gr, g_zenv.ppu, width);
  g_org_x = gr.org_x, g_org_y = gr.org_y;
  Cam cm;
  if (g_view3d_cam == kHd3d_CamThird) {
    // Link's feet in frame coordinates, placed the way his sprite is (OAM
    // position relative to the game camera, then the sprite bias, as in
    // OamEntry). Not from the ground origin: indoors that comes from the PPU
    // scroll, which wraps at 1024, while Link's dungeon coordinates do not
    // (the camera looked far away from him in big dungeons: all black)
    Ppu *ppu = g_zenv.ppu;
    float lx = (int16)(link_x_coord - BG2HOFS_copy2) - ppu->objBiasX + ppu->extraLeftRight + 8.0f;
    float ly = (int16)(link_y_coord - BG2VOFS_copy2) - ppu->objBiasY + 20.0f;
    // aim at the floor he stands on (eased when he changes level)
    g_aim_floor += (FloorUnder(lx, ly + 4.0f, link_is_on_lower_level != 0) - g_aim_floor) * 0.15f;
    Cam_SetupThird(&cm, width, height, lx, ly, g_aim_floor);
  } else {
    Cam_Setup(&cm, width, height);
  }
  bool outdoors = IsOverworldModule(main_module_index) ||
                  (main_module_index == 14 && IsOverworldModule(saved_module_for_menu));
  Sky sk;
  Sky_Setup(&sk, outdoors, width);
  SetFogRange(g_view3d_dist);
  g_fog_px = outdoors ? 3u << 24 | sk.horizon : 5u << 24;
  uint32 *out = (uint32 *)pixels;
  bool forest = g_view3d_walls && ForestHeightsOn();
  // the outdoor grid (phase 0: classes and the key 8 dump, nothing stands yet)
  if (outdoors && g_view3d_walls && !(forest && IsForestArea())) {
    BuildOutdoorGrid();
    if (g_room_dump_request) {
      g_room_dump_request = false;
      g_log_keep = true;
      OutdoorDump();
      g_log_keep = false;
    }
  }
  bool walls = forest || (g_view3d_walls && player_is_indoors);
  if (walls) {
    if (forest)
      BuildForestHeights();
    else
      g_ow_cells_stale = true, BuildHeightMap();
    DrawTerrain(out, pitch_px, &cm, &gr, &sk);
  } else {
    DrawGround(out, pitch_px, &cm, &gr, &sk);
  }
  g_depth_valid = walls;
  int groups = DrawSprites(out, pitch_px, &cm, g_zenv.ppu);
  g_log_keep = false;
  // the ground point under each screen pixel, for the shader (sprites: the 2D
  // point they were drawn at; sky and fog: none)
  for (int i = 0, n = width * height; i < n; i++) {
    if (g_kind[i] == kKind_Sky) {
      g_wuv[i * 2] = g_wuv[i * 2 + 1] = kWuvNone;
    } else if (g_kind[i] == kKind_Sprite) {
      g_wuv[i * 2] = (int16)g_uv[i] + 0.5f;
      g_wuv[i * 2 + 1] = (int16)(g_uv[i] >> 16) + 0.5f;
    }
  }
  g_wuv_ready = true;
  // the HD light and forest fog ran on the 2D frame: the ground past it and
  // the sprites (drawn from the side buffer) get them now, at the 2D point
  // they show
  HdLight_Projected(pixels, pitch, width, height, g_uv, g_kind);
  HdFx_FogProjected(pixels, pitch, width, height, g_uv, g_kind);
  HdFx_SoftIrisProjected(pixels, pitch, width, height, g_uv, g_kind);
  if (g_weather) {
    // the game's weather layer, laid on the tilted ground and on the sprites
    // (at the 2D frame pixel each one shows, so it follows the perspective).
    // With the HD rain on it only darkens (its drops would be a second rain)
    HdWorld_SuppressOverlay(false);
    HdWorld_OverlayFlat(pixels, pitch, width, height, g_config.fx_rain && HdFx_IsRainingOutdoors(), g_uv);
  }
  HdFx_FlatWeather(pixels, pitch, width, height);   // HD rain drops and lightning, flat
  DrawOverlay(out, pitch_px);

  g_stat_ticks += SDL_GetPerformanceCounter() - t0;
  g_stat_groups += groups;
  if (groups > g_stat_max_groups)
    g_stat_max_groups = groups;
  if (++g_stat_frames == 300) {
    double ms = g_stat_ticks * 1000.0 / SDL_GetPerformanceFrequency() / g_stat_frames;
    Hd3d_Log("stats: %d frames, 3D compose %.3f ms/frame, sprite groups avg %.1f max %d, tilt %.1f, camera %s (yaw %.0f pitch %.0f), curve R=%.0f, "
             "past-screen px/frame %d (missing %d), source %s, far sprites avg %.1f (draw distance %s, %s), "
             "walls %s (wall tiles avg %d), "
             "frame %dx%d, module=%d area=0x%02x",
             g_stat_frames, ms, (double)g_stat_groups / g_stat_frames, g_stat_max_groups, g_angle,
             kCamNames[g_view3d_cam], g_yaw * (180.0f / 3.14159265f), g_pitch3, cm.R,
             g_stat_outside / g_stat_frames, g_stat_missing / g_stat_frames, kSourceNames[gr.source],
             (double)g_stat_far_groups / g_stat_frames, kDistNames[g_view3d_dist],
             g_view3d_dist && !(HdWorld_Active() || player_is_indoors) ? "needs continuous world outdoors" : "ok",
             g_view3d_walls ? (player_is_indoors ? "on" : "on (indoors and the forest)") : "off", g_stat_wall_cells / g_stat_frames,
             width, height, main_module_index, BYTE(overworld_screen_index));
    g_stat_ticks = 0, g_stat_frames = 0, g_stat_groups = 0, g_stat_max_groups = 0;
    g_stat_outside = 0, g_stat_missing = 0, g_stat_far_groups = 0, g_stat_wall_cells = 0;
  }
}
