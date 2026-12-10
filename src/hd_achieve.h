// Achievements: our own names and rules (the goals of the RetroAchievements
// set taken as ideas, plus ours), valid for the whole game like trophies,
// kept in saves/achievements.ini (also read by the launcher). Those read from
// the save data unlock silently for the game files and quick saves made
// before this feature.
#ifndef ZELDA3_HD_ACHIEVE_H_
#define ZELDA3_HD_ACHIEVE_H_

#include "types.h"

// Reads saves/achievements.ini and unlocks silently what the three game files
// of saves/sram.dat already have. After ZeldaReadSram
void HdAch_Init(void);
// After every game frame: new achievements are written and announced
void HdAch_Frame(void);
// A quick save was loaded: its achievements are unlocked without a notice
void HdAch_LoadedState(void);
// Achievements turned on or off by the menu (Achievements in the ini)
void HdAch_SetOn(bool on);
// For the Achievements page of the menu: how many there are, and achievement
// i in the language of the game (date: "" if locked, else "YYYY-MM-DD HH:MM");
// false if it is not shown (its option is off)
int HdAch_Count(void);
bool HdAch_Get(int i, int *group, const char **name, const char **text, const char **date);
// The weapon of the next damage to a sprite: the damage class of
// Sprite_Func15, or kAchW_Sword / kAchW_Hammer (Sprite_CalculateSwordDamage)
enum { kAchW_Sword = 0x40, kAchW_Hammer = 0x41 };
void HdAch_Weapon(int w);
// Around the hit of one of Link's bees (PlayerBee_HoneInOnTarget)
void HdAch_BeeHit(bool on);
// Sprite_GiveDamage: sprite k takes dmg from the weapon set before
void HdAch_Damage(int k, int dmg);

#endif  // ZELDA3_HD_ACHIEVE_H_
