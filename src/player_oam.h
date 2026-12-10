#pragma once
#include "types.h"

typedef struct SwordResult {
  uint8 r6;
  uint8 r12;
} SwordResult;

bool PlayerOam_WantInvokeSword();
void CalculateSwordHitBox();
void LinkOam_Main();
void LinkOam_ItemWalkShift(int *dx, int *dy);
int LinkOam_DrawnHeight(void);
uint8 FindMostSignificantBit(uint8 v);
bool LinkOam_SetWeaponVRAMOffsets(int r2, SwordResult *sr);
bool LinkOam_SetEquipmentVRAMOffsets(int r2, SwordResult *sr);
int LinkOam_CalculateSwordSparklePosition(int oam_pos, uint8 oam_x, uint8 oam_y);
void LinkOam_UnusedWeaponSettings(int r4loc, uint8 oam_x, uint8 oam_y);
void LinkOam_DrawDungeonFallShadow(int r4loc, uint8 xcoord);
void LinkOam_DrawFootObject(int r4loc, uint8 oam_x, uint8 oam_y);
void LinkOam_CalculateXOffsetRelativeLink(uint8 x);
void LinkOam_DrawCopy(OamEnt *oam, uint8 *ext, int xcoord, int ycoord, int dir, int yt, int rt,
                      uint16 prio, int pal, bool sword);
void LinkOam_UploadCopy(const uint16 *head, const uint16 *body, const uint16 *extra,
                        const uint16 *sword, const uint16 *shield);
