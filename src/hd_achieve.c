// Achievements: our own list, valid for the whole game like trophies
// (deleting a game file keeps them). Two kinds of rules:
// - on the save data ($7EF000 in WRAM, the same 0x500 bytes as each game
//   file in the cartridge RAM): checked every frame and, silently, on the
//   game files when the game starts, so old saves unlock them too;
// - events seen while playing (kAch_Live): HdAch_Frame compares the RAM
//   with the previous frame; the weapon that hurts an enemy comes from
//   HdAch_Weapon/HdAch_Damage, called where the game applies the damage.
// The list goes to saves/achievements.ini, which the launcher shows.
#include "hd_achieve.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "zelda_rtl.h"
#include "variables.h"
#include "config.h"
#include "features.h"
#include "hd_fx.h"
#include "hd_menu.h"
#include "hud_it.h"
#include "ancilla.h"
#include "player.h"
#include "hd_fspalace.h"

#define kAchFile "saves/achievements.ini"

enum {
  kAch_Range,           // off: a <= byte <= b
  kAch_Bits,            // off: all the bits of a set
  kAch_WordGe,          // off: 16-bit value >= a
  kAch_AllBottles,      // the four bottles
  kAch_AnyBottleOwned,  // at least one bottle
  kAch_AnyBottle,       // a bottle holding off
  kAch_EitherGe,        // off or the byte after it >= a
  kAch_Chests,          // all the chests of the set off (kChestSets)
  kAch_Boss,            // prize: bits a of off; or the boss flag of room b
  kAch_Finished,        // the ending was reached (death counter written)
  kAch_NoBottlesEnd,    // the ending without ever owning a bottle
  kAch_AllItems,        // every item, the best equipment, every upgrade
  kAch_Live,            // only while playing (HdAch_Frame)
};

// Groups, as the launcher shows them
enum { kGroup_Story, kGroup_Dungeons, kGroup_Items, kGroup_Secrets };

typedef struct Achievement {
  const char *key;  // stable: the file is read by key
  uint8 group, kind;
  uint16 off, a, b;
  const char *requires;  // option of zelda3.ini that must be on, or NULL
  // name and description: Italian, English, Spanish, French, German
  const char *text[5][2];
} Achievement;

// Chests: offset in the save data of the room (2 bytes a room) and bit
typedef struct AchBit { uint16 off; uint8 bit; } AchBit;

enum {
  kCS_castle, kCS_east, kCS_desert, kCS_hera, kCS_pod, kCS_swamp, kCS_skull,
  kCS_thieves, kCS_ice, kCS_mire, kCS_turtle, kCS_gt, kCS_lightworld,
  kCS_darkworld, kCS_mapcompass, kCS_Count
};

// {0, 0} ends a set (room 0 has no chests)
static const AchBit kChestSets[kCS_Count][40] = {
  [kCS_east] = { {0x150, 4}, {0x152, 4}, {0x154, 4}, {0x170, 4}, {0x172, 4} },  // 5
  [kCS_desert] = { {0x0e6, 4}, {0x0e8, 4}, {0x0ea, 4}, {0x10a, 4} },  // 4
  [kCS_hera] = { {0x04e, 4}, {0x04e, 5}, {0x0ee, 4}, {0x10e, 4} },  // 4
  [kCS_castle] = { {0x022, 4}, {0x022, 5}, {0x022, 6}, {0x064, 4}, {0x0aa, 4}, {0x0e2, 4}, {0x0e4, 4}, {0x100, 4}, {0x1a0, 4}, {0x1c0, 4} },  // 10
  [kCS_pod] = { {0x012, 4}, {0x014, 4}, {0x032, 4}, {0x032, 5}, {0x034, 4}, {0x034, 5}, {0x034, 6}, {0x054, 4}, {0x054, 5}, {0x056, 4}, {0x074, 4}, {0x0d4, 4}, {0x0d4, 5} },  // 13
  [kCS_swamp] = { {0x050, 4}, {0x068, 4}, {0x06a, 4}, {0x06c, 4}, {0x06e, 4}, {0x08c, 4}, {0x0cc, 4}, {0x0ec, 4}, {0x0ec, 5} },  // 9
  [kCS_skull] = { {0x0ae, 4}, {0x0ae, 5}, {0x0b0, 4}, {0x0b0, 5}, {0x0b2, 4}, {0x0ce, 4}, {0x0d0, 4} },  // 7
  [kCS_thieves] = { {0x088, 4}, {0x08a, 4}, {0x0ca, 4}, {0x196, 4}, {0x1b6, 4}, {0x1b6, 5}, {0x1b8, 4} },  // 7
  [kCS_lightworld] = { {0x024, 4}, {0x05e, 4}, {0x05e, 5}, {0x05e, 6}, {0x05e, 7}, {0x05f, 0}, {0x1de, 4}, {0x1de, 5}, {0x1de, 6}, {0x1de, 7}, {0x1df, 0}, {0x1fc, 4}, {0x1fe, 4}, {0x1fe, 5}, {0x206, 4}, {0x208, 4}, {0x20a, 4}, {0x20a, 5}, {0x20a, 6}, {0x210, 4}, {0x214, 4}, {0x216, 4}, {0x218, 4}, {0x226, 4}, {0x23a, 4}, {0x23a, 5}, {0x23a, 6}, {0x23a, 7}, {0x23b, 0}, {0x240, 4}, {0x246, 4}, {0x246, 5}, {0x246, 6}, {0x246, 7}, {0x248, 4} },  // 35
  [kCS_ice] = { {0x03e, 4}, {0x05c, 4}, {0x07e, 4}, {0x0be, 4}, {0x0fc, 4}, {0x13c, 4}, {0x15c, 4} },  // 7
  [kCS_mire] = { {0x144, 4}, {0x166, 4}, {0x182, 4}, {0x184, 4}, {0x186, 4}, {0x186, 5}, {0x1a2, 4} },  // 7
  [kCS_turtle] = { {0x008, 4}, {0x028, 4}, {0x048, 4}, {0x16c, 4}, {0x16e, 4}, {0x16e, 5}, {0x1aa, 4}, {0x1aa, 5}, {0x1aa, 6}, {0x1aa, 7}, {0x1ac, 4} },  // 11
  [kCS_darkworld] = { {0x078, 4}, {0x078, 5}, {0x078, 6}, {0x078, 7}, {0x1f0, 4}, {0x1f0, 5}, {0x20c, 4}, {0x21a, 4}, {0x21a, 5}, {0x22e, 4}, {0x238, 4}, {0x23c, 4}, {0x23c, 5}, {0x23c, 6}, {0x23c, 7} },  // 15
  [kCS_mapcompass] = { {0x034, 5}, {0x04e, 5}, {0x05c, 4}, {0x08c, 4}, {0x0ce, 4}, {0x10a, 4}, {0x13a, 4}, {0x150, 4}, {0x182, 4}, {0x1ac, 4}, {0x1b8, 4}, {0x056, 4}, {0x06e, 4}, {0x07e, 4}, {0x0b0, 5}, {0x0e4, 4}, {0x0e8, 4}, {0x0ee, 4}, {0x116, 4}, {0x154, 4}, {0x16e, 4}, {0x186, 5}, {0x1b6, 4} },  // 23
  [kCS_gt] = { {0x038, 4}, {0x038, 5}, {0x038, 6}, {0x07a, 4}, {0x07a, 5}, {0x07a, 6}, {0x09a, 4}, {0x0f6, 4}, {0x0f6, 5}, {0x0f6, 6}, {0x0f6, 7}, {0x0f8, 4}, {0x0f8, 5}, {0x0f8, 6}, {0x0f8, 7}, {0x0fa, 4}, {0x116, 4}, {0x118, 4}, {0x118, 5}, {0x118, 6}, {0x118, 7}, {0x11a, 4}, {0x13a, 4}, {0x13a, 5}, {0x13a, 6}, {0x13a, 7} },  // 26
};

static const Achievement kAch[] = {
  { "uncle_sword", 0, kAch_Range, 0x359, 1, 0xFF, NULL, {
    { "Eredit\xc3\xa0 dello zio", "Ricevi la spada e lo scudo dallo zio." },
    { "Uncle's Legacy", "Receive the sword and shield from your uncle." },
    { "El legado del t\xc3\xado", "Recibe la espada y el escudo de tu t\xc3\xado." },
    { "L'h\xc3\xa9ritage de l'oncle", "Re\xc3\xa7ois l'\xc3\xa9p\xc3\xa9" "e et le bouclier de ton oncle." },
    { "Das Erbe des Onkels", "Erhalte Schwert und Schild von Deinem Onkel." } } },
  { "lamp", 0, kAch_Range, 0x34A, 1, 0xFF, NULL, {
    { "Luce nel buio", "Trova la Lanterna." },
    { "Light in the Dark", "Find the Lamp." },
    { "Luz en la oscuridad", "Encuentra la Linterna." },
    { "Lumi\xc3\xa8re dans le noir", "Trouve la Lanterne." },
    { "Licht im Dunkeln", "Finde die Lampe." } } },
  { "zelda", 0, kAch_Range, 0x3C5, 2, 0xFF, NULL, {
    { "Rifugio sicuro", "Porta la principessa Zelda al Santuario." },
    { "Safe Haven", "Bring Princess Zelda to the Sanctuary." },
    { "Refugio seguro", "Lleva a la princesa Zelda al Santuario." },
    { "Refuge s\xc3\xbbr", "Am\xc3\xa8ne la Princesse Zelda au Sanctuaire." },
    { "Sicherer Zufluchtsort", "Bringe Prinzessin Zelda in die Kathedrale." } } },
  { "pendant_courage", 0, kAch_Boss, 0x374, 4, 0xC8, NULL, {
    { "Grand'Armos sconfitti", "Sconfiggi i Grand'Armos nel Palazzo dell'Est." },
    { "Armos Knights Defeated", "Defeat the Armos Knights in the Eastern Palace." },
    { "Caballeros Armos derrotados", "Derrota a los Caballeros Armos en el Palacio del Este." },
    { "Grand Armos vaincu", "Bats le Grand Armos au Palais de l'Est." },
    { "Armos-Ritter besiegt", "Besiege die Armos-Ritter im Ost-Palast." } } },
  { "pendant_power", 0, kAch_Boss, 0x374, 2, 0x33, NULL, {
    { "Lanmola sconfitti", "Sconfiggi i Lanmola nel Castello di Sabbia." },
    { "Lanmolas Defeated", "Defeat the Lanmolas in the Desert Palace." },
    { "Lanmola derrotados", "Derrota a los Lanmola en el Palacio del Desierto." },
    { "Lanmolas vaincus", "Bats les Lanmolas au Palais du D\xc3\xa9sert." },
    { "Lanmola besiegt", "Besiege die Lanmola im W\xc3\xbcsten-Palast." } } },
  { "pendant_wisdom", 0, kAch_Boss, 0x374, 1, 7, NULL, {
    { "Moldorm sconfitto", "Sconfiggi Moldorm nella Torre sul Monte." },
    { "Moldorm Defeated", "Defeat Moldorm in the Tower of Hera." },
    { "Moldorm derrotado", "Derrota a Moldorm en la Torre de la Monta\xc3\xb1" "a." },
    { "Moldorm vaincu", "Bats Moldorm dans la Tour d'H\xc3\xa9ra." },
    { "Moldorm besiegt", "Besiege Moldorm in Heras Turm." } } },
  { "master_sword", 0, kAch_Range, 0x359, 2, 0xFF, NULL, {
    { "La Spada Suprema", "Estrai la Spada Suprema dal suo piedistallo." },
    { "The Master Sword", "Draw the Master Sword from its pedestal." },
    { "La Espada Maestra", "Saca la Espada Maestra de su pedestal." },
    { "Excalibur", "Retire Excalibur de son pi\xc3\xa9" "destal." },
    { "Das Master-Schwert", "Ziehe das Master-Schwert aus seinem Sockel." } } },
  { "agahnim", 0, kAch_Range, 0x3C5, 3, 0xFF, NULL, {
    { "Il sacerdote sconfitto", "Sconfiggi Agahnim nel castello di Hyrule." },
    { "The Priest Falls", "Defeat Agahnim in Hyrule Castle." },
    { "La ca\xc3\xad" "da del sacerdote", "Derrota a Agahnim en el Castillo de Hyrule." },
    { "La chute du sorcier", "Bats Agahnim au Ch\xc3\xa2teau d'Hyrule." },
    { "Der Fall des Zauberers", "Besiege Agahnim in der Burg von Hyrule." } } },
  { "crystal_pod", 0, kAch_Boss, 0x37A, 2, 0x5A, NULL, {
    { "Re Elmasauro sconfitto", "Sconfiggi il Re Elmasauro nel Palazzo Cupo." },
    { "Helmasaur King Defeated", "Defeat the Helmasaur King in the Palace of Darkness." },
    { "Rey Yelmosaurio derrotado", "Derrota al Rey Yelmosaurio en el Palacio Oscuro." },
    { "Roi Cuirasse vaincu", "Bats le Roi Cuirasse au Palais des T\xc3\xa9n\xc3\xa8" "bres." },
    { "Masken\xc3\xb6nig besiegt", "Besiege den Masken\xc3\xb6nig im Palast der Dunkelheit." } } },
  { "crystal_swamp", 0, kAch_Boss, 0x37A, 0x10, 6, NULL, {
    { "Arghus sconfitto", "Sconfiggi Arghus nel Dedalo d'Acqua." },
    { "Arrghus Defeated", "Defeat Arrghus in the Swamp Palace." },
    { "Arghus derrotado", "Derrota a Arghus en las Ruinas del Pantano." },
    { "Meduso vaincu", "Bats Meduso au Palais du Marais." },
    { "Argus besiegt", "Besiege Argus im Sumpf-Palast." } } },
  { "crystal_skull", 0, kAch_Boss, 0x37A, 0x40, 0x29, NULL, {
    { "Tarmantula sconfitto", "Sconfiggi Tarmantula nel Bosco d'Ossa." },
    { "Mothula Defeated", "Defeat Mothula in Skull Woods." },
    { "Polill\xc3\xa1ntula derrotado", "Derrota a Polill\xc3\xa1ntula en el Bosque de Osamentas." },
    { "Mite vaincue", "Bats Mite dans la For\xc3\xaat des Squelettes." },
    { "Mothula besiegt", "Besiege Mothula im Skelett-Wald." } } },
  { "crystal_thieves", 0, kAch_Boss, 0x37A, 0x20, 0xAC, NULL, {
    { "Cieco il Ladrone sconfitto", "Sconfiggi Cieco il Ladrone nella Tana dei Ladroni." },
    { "Blind Defeated", "Defeat Blind in Thieves' Town." },
    { "Cegatox derrotado", "Derrota a Cegatox en la Cueva de los Bandidos." },
    { "L'Aveugle vaincu", "Bats l'Aveugle le bandit au Village des Hors-La-Loi." },
    { "Blind besiegt", "Besiege Blind, den Dieb, im Dorf der Verbannten." } } },
  { "crystal_ice", 0, kAch_Boss, 0x37A, 4, 0xDE, NULL, {
    { "Augenfrost sconfitto", "Sconfiggi Augenfrost nel Forte Ghiaccio." },
    { "Kholdstare Defeated", "Defeat Kholdstare in the Ice Palace." },
    { "Heladonte derrotado", "Derrota a Heladonte en el Palacio del Hielo." },
    { "\xc5\x92il de Glac\xc3\xa9 vaincu", "Bats \xc5\x92il de Glac\xc3\xa9 au Palais de Glace." },
    { "Froststarrer besiegt", "Besiege den Froststarrer im Eis-Palast." } } },
  { "crystal_mire", 0, kAch_Boss, 0x37A, 1, 0x90, NULL, {
    { "Vitreus sconfitto", "Sconfiggi Vitreus nella Malapalude." },
    { "Vitreous Defeated", "Defeat Vitreous in Misery Mire." },
    { "Vitreus derrotado", "Derrota a Vitreus en la Gruta de las Marismas." },
    { "Vitreux vaincu", "Bats Vitreux au Marais des D\xc3\xa9mons." },
    { "B\xc3\xb6ser Blick besiegt", "Besiege den B\xc3\xb6sen Blick im Sumpf des B\xc3\xb6sen." } } },
  { "crystal_turtle", 0, kAch_Boss, 0x37A, 8, 0xA4, NULL, {
    { "Trirex sconfitto", "Sconfiggi Trirex nella Rocca Tartaruga." },
    { "Trinexx Defeated", "Defeat Trinexx in Turtle Rock." },
    { "Trinex derrotado", "Derrota a Trinex en la Roca de la Tortuga." },
    { "Tricephale vaincu", "Bats Tricephale au Rocher de la Tortue." },
    { "Trinexx besiegt", "Besiege Trinexx im Schildkr\xc3\xb6ten-Felsen." } } },
  { "all_crystals", 0, kAch_Bits, 0x37A, 0x7F, 0, NULL, {
    { "Sette cristalli", "Libera le sette fanciulle." },
    { "Seven Crystals", "Free the seven maidens." },
    { "Siete cristales", "Libera a las siete doncellas." },
    { "Sept cristaux", "Lib\xc3\xa8re les sept jeunes filles." },
    { "Sieben Kristalle", "Befreie die sieben M\xc3\xa4" "dchen." } } },
  { "agahnim2", 0, kAch_Bits, 0x1B, 8, 0, NULL, {
    { "L'ultimo inganno", "Sconfiggi di nuovo Agahnim in cima alla Torre di Ganon." },
    { "The Last Deception", "Defeat Agahnim again at the top of Ganon's Tower." },
    { "El \xc3\xbaltimo enga\xc3\xb1o", "Derrota de nuevo a Agahnim en lo alto de la Torre de Ganon." },
    { "L'ultime tromperie", "Bats de nouveau Agahnim au sommet de la Tour de Ganon." },
    { "Die letzte T\xc3\xa4uschung", "Besiege Agahnim erneut oben in Ganons Turm." } } },
  { "ganon", 0, kAch_Finished, 0, 0, 0, NULL, {
    { "Eroe di Hyrule", "Sconfiggi Ganon." },
    { "Hero of Hyrule", "Defeat Ganon." },
    { "H\xc3\xa9roe de Hyrule", "Derrota a Ganon." },
    { "H\xc3\xa9ros d'Hyrule", "Bats Ganon." },
    { "Held von Hyrule", "Besiege Ganon." } } },
  { "chests_castle", 1, kAch_Chests, kCS_castle, 0, 0, NULL, {
    { "Castello di Hyrule svuotato", "Apri tutti i forzieri del Castello di Hyrule e delle sue fogne." },
    { "Hyrule Castle Emptied", "Open every chest in Hyrule Castle and its sewers." },
    { "Castillo de Hyrule vaciado", "Abre todos los cofres del Castillo de Hyrule y sus alcantarillas." },
    { "Ch\xc3\xa2teau d'Hyrule vid\xc3\xa9", "Ouvre tous les coffres du Ch\xc3\xa2teau d'Hyrule et de ses \xc3\xa9gouts." },
    { "Burg von Hyrule geleert", "\xc3\x96" "ffne alle Truhen der Burg von Hyrule und ihrer Kanalisation." } } },
  { "chests_east", 1, kAch_Chests, kCS_east, 0, 0, NULL, {
    { "Palazzo dell'Est svuotato", "Apri tutti i forzieri del Palazzo dell'Est." },
    { "Eastern Palace Emptied", "Open every chest in the Eastern Palace." },
    { "Palacio del Este vaciado", "Abre todos los cofres del Palacio del Este." },
    { "Palais de l'Est vid\xc3\xa9", "Ouvre tous les coffres du Palais de l'Est." },
    { "Ost-Palast geleert", "\xc3\x96" "ffne alle Truhen im Ost-Palast." } } },
  { "chests_desert", 1, kAch_Chests, kCS_desert, 0, 0, NULL, {
    { "Castello di Sabbia svuotato", "Apri tutti i forzieri del Castello di Sabbia." },
    { "Desert Palace Emptied", "Open every chest in the Desert Palace." },
    { "Palacio del Desierto vaciado", "Abre todos los cofres del Palacio del Desierto." },
    { "Palais du D\xc3\xa9sert vid\xc3\xa9", "Ouvre tous les coffres du Palais du D\xc3\xa9sert." },
    { "W\xc3\xbcsten-Palast geleert", "\xc3\x96" "ffne alle Truhen im W\xc3\xbcsten-Palast." } } },
  { "chests_hera", 1, kAch_Chests, kCS_hera, 0, 0, NULL, {
    { "Torre sul Monte svuotata", "Apri tutti i forzieri della Torre sul Monte." },
    { "Tower of Hera Emptied", "Open every chest in the Tower of Hera." },
    { "Torre de la Monta\xc3\xb1" "a vaciada", "Abre todos los cofres de la Torre de la Monta\xc3\xb1" "a." },
    { "Tour d'H\xc3\xa9ra vid\xc3\xa9" "e", "Ouvre tous les coffres de la Tour d'H\xc3\xa9ra." },
    { "Heras Turm geleert", "\xc3\x96" "ffne alle Truhen in Heras Turm." } } },
  { "chests_pod", 1, kAch_Chests, kCS_pod, 0, 0, NULL, {
    { "Palazzo Cupo svuotato", "Apri tutti i forzieri del Palazzo Cupo." },
    { "Palace of Darkness Emptied", "Open every chest in the Palace of Darkness." },
    { "Palacio Oscuro vaciado", "Abre todos los cofres del Palacio Oscuro." },
    { "Palais des T\xc3\xa9n\xc3\xa8" "bres vid\xc3\xa9", "Ouvre tous les coffres du Palais des T\xc3\xa9n\xc3\xa8" "bres." },
    { "Palast der Dunkelheit geleert", "\xc3\x96" "ffne alle Truhen im Palast der Dunkelheit." } } },
  { "chests_swamp", 1, kAch_Chests, kCS_swamp, 0, 0, NULL, {
    { "Dedalo d'Acqua svuotato", "Apri tutti i forzieri del Dedalo d'Acqua." },
    { "Swamp Palace Emptied", "Open every chest in the Swamp Palace." },
    { "Ruinas del Pantano vaciadas", "Abre todos los cofres de las Ruinas del Pantano." },
    { "Palais du Marais vid\xc3\xa9", "Ouvre tous les coffres du Palais du Marais." },
    { "Sumpf-Palast geleert", "\xc3\x96" "ffne alle Truhen im Sumpf-Palast." } } },
  { "chests_skull", 1, kAch_Chests, kCS_skull, 0, 0, NULL, {
    { "Bosco d'Ossa svuotato", "Apri tutti i forzieri del Bosco d'Ossa." },
    { "Skull Woods Emptied", "Open every chest in Skull Woods." },
    { "Bosque de Osamentas vaciado", "Abre todos los cofres del Bosque de Osamentas." },
    { "For\xc3\xaat des Squelettes vid\xc3\xa9" "e", "Ouvre tous les coffres de la For\xc3\xaat des Squelettes." },
    { "Skelett-Wald geleert", "\xc3\x96" "ffne alle Truhen im Skelett-Wald." } } },
  { "chests_thieves", 1, kAch_Chests, kCS_thieves, 0, 0, NULL, {
    { "Tana dei Ladroni svuotata", "Apri tutti i forzieri della Tana dei Ladroni." },
    { "Thieves' Town Emptied", "Open every chest in Thieves' Town." },
    { "Cueva de los Bandidos vaciada", "Abre todos los cofres de la Cueva de los Bandidos." },
    { "Village des Hors-La-Loi vid\xc3\xa9", "Ouvre tous les coffres du Village des Hors-La-Loi." },
    { "Dorf der Verbannten geleert", "\xc3\x96" "ffne alle Truhen im Dorf der Verbannten." } } },
  { "chests_ice", 1, kAch_Chests, kCS_ice, 0, 0, NULL, {
    { "Forte Ghiaccio svuotato", "Apri tutti i forzieri del Forte Ghiaccio." },
    { "Ice Palace Emptied", "Open every chest in the Ice Palace." },
    { "Palacio del Hielo vaciado", "Abre todos los cofres del Palacio del Hielo." },
    { "Palais de Glace vid\xc3\xa9", "Ouvre tous les coffres du Palais de Glace." },
    { "Eis-Palast geleert", "\xc3\x96" "ffne alle Truhen im Eis-Palast." } } },
  { "chests_mire", 1, kAch_Chests, kCS_mire, 0, 0, NULL, {
    { "Malapalude svuotata", "Apri tutti i forzieri della Malapalude." },
    { "Misery Mire Emptied", "Open every chest in Misery Mire." },
    { "Gruta de las Marismas vaciada", "Abre todos los cofres de la Gruta de las Marismas." },
    { "Marais des D\xc3\xa9mons vid\xc3\xa9", "Ouvre tous les coffres du Marais des D\xc3\xa9mons." },
    { "Sumpf des B\xc3\xb6sen geleert", "\xc3\x96" "ffne alle Truhen im Sumpf des B\xc3\xb6sen." } } },
  { "chests_turtle", 1, kAch_Chests, kCS_turtle, 0, 0, NULL, {
    { "Rocca Tartaruga svuotata", "Apri tutti i forzieri della Rocca Tartaruga." },
    { "Turtle Rock Emptied", "Open every chest in Turtle Rock." },
    { "Roca de la Tortuga vaciada", "Abre todos los cofres de la Roca de la Tortuga." },
    { "Rocher de la Tortue vid\xc3\xa9", "Ouvre tous les coffres du Rocher de la Tortue." },
    { "Schildkr\xc3\xb6ten-Felsen geleert", "\xc3\x96" "ffne alle Truhen im Schildkr\xc3\xb6ten-Felsen." } } },
  { "chests_gt", 1, kAch_Chests, kCS_gt, 0, 0, NULL, {
    { "Torre di Ganon svuotata", "Apri tutti i forzieri della Torre di Ganon." },
    { "Ganon's Tower Emptied", "Open every chest in Ganon's Tower." },
    { "Torre de Ganon vaciada", "Abre todos los cofres de la Torre de Ganon." },
    { "Tour de Ganon vid\xc3\xa9" "e", "Ouvre tous les coffres de la Tour de Ganon." },
    { "Ganons Turm geleert", "\xc3\x96" "ffne alle Truhen in Ganons Turm." } } },
  { "maps_compasses", 1, kAch_Chests, kCS_mapcompass, 0, 0, NULL, {
    { "Cartografo", "Trova tutte le mappe e le bussole dei labirinti." },
    { "Cartographer", "Find every dungeon map and compass." },
    { "Cart\xc3\xb3grafo", "Encuentra todos los mapas y br\xc3\xbajulas de las mazmorras." },
    { "Cartographe", "Trouve tous les plans et toutes les boussoles des donjons." },
    { "Kartograph", "Finde alle Karten und Kompasse der Verliese." } } },
  { "nohit_armos", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Grand'Armos senza un graffio", "Sconfiggi i Grand'Armos senza subire danni. Niente Mantello n\xc3\xa9 Bastone di Byrna." },
    { "Armos Knights Without a Scratch", "Defeat the Armos Knights without taking damage. No Magic Cape or Cane of Byrna." },
    { "Caballeros Armos sin un rasgu\xc3\xb1o", "Derrota a los Caballeros Armos sin recibir da\xc3\xb1o. Sin la Capa m\xc3\xa1gica ni la Vara de Byrna." },
    { "Grand Armos sans une \xc3\xa9gratignure", "Bats le Grand Armos sans subir de d\xc3\xa9g\xc3\xa2ts. Sans Cape Magique ni Canne de Byrna." },
    { "Armos-Ritter ohne Kratzer", "Besiege die Armos-Ritter ohne Schaden zu nehmen. Ohne Magischen Umhang und Byrna-Stab." } } },
  { "nohit_lanmolas", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Lanmola senza un graffio", "Sconfiggi i Lanmola senza subire danni. Niente Mantello n\xc3\xa9 Bastone di Byrna." },
    { "Lanmolas Without a Scratch", "Defeat the Lanmolas without taking damage. No Magic Cape or Cane of Byrna." },
    { "Lanmola sin un rasgu\xc3\xb1o", "Derrota a los Lanmola sin recibir da\xc3\xb1o. Sin la Capa m\xc3\xa1gica ni la Vara de Byrna." },
    { "Lanmolas sans une \xc3\xa9gratignure", "Bats les Lanmolas sans subir de d\xc3\xa9g\xc3\xa2ts. Sans Cape Magique ni Canne de Byrna." },
    { "Lanmola ohne Kratzer", "Besiege die Lanmola ohne Schaden zu nehmen. Ohne Magischen Umhang und Byrna-Stab." } } },
  { "nohit_moldorm", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Moldorm senza un graffio", "Sconfiggi Moldorm senza subire danni. Niente Mantello n\xc3\xa9 Bastone di Byrna." },
    { "Moldorm Without a Scratch", "Defeat Moldorm without taking damage. No Magic Cape or Cane of Byrna." },
    { "Moldorm sin un rasgu\xc3\xb1o", "Derrota a Moldorm sin recibir da\xc3\xb1o. Sin la Capa m\xc3\xa1gica ni la Vara de Byrna." },
    { "Moldorm sans une \xc3\xa9gratignure", "Bats Moldorm sans subir de d\xc3\xa9g\xc3\xa2ts. Sans Cape Magique ni Canne de Byrna." },
    { "Moldorm ohne Kratzer", "Besiege Moldorm ohne Schaden zu nehmen. Ohne Magischen Umhang und Byrna-Stab." } } },
  { "nohit_agahnim", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Agahnim senza un graffio", "Sconfiggi Agahnim nel castello senza subire danni. Niente Mantello n\xc3\xa9 Bastone di Byrna." },
    { "Agahnim Without a Scratch", "Defeat Agahnim in the castle without taking damage. No Magic Cape or Cane of Byrna." },
    { "Agahnim sin un rasgu\xc3\xb1o", "Derrota a Agahnim en el castillo sin recibir da\xc3\xb1o. Sin la Capa m\xc3\xa1gica ni la Vara de Byrna." },
    { "Agahnim sans une \xc3\xa9gratignure", "Bats Agahnim au ch\xc3\xa2teau sans subir de d\xc3\xa9g\xc3\xa2ts. Sans Cape Magique ni Canne de Byrna." },
    { "Agahnim ohne Kratzer", "Besiege Agahnim in der Burg ohne Schaden zu nehmen. Ohne Magischen Umhang und Byrna-Stab." } } },
  { "nohit_helmasaur", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Re Elmasauro senza un graffio", "Sconfiggi il Re Elmasauro senza subire danni. Niente Mantello n\xc3\xa9 Bastone di Byrna." },
    { "Helmasaur King Without a Scratch", "Defeat the Helmasaur King without taking damage. No Magic Cape or Cane of Byrna." },
    { "Rey Yelmosaurio sin un rasgu\xc3\xb1o", "Derrota al Rey Yelmosaurio sin recibir da\xc3\xb1o. Sin la Capa m\xc3\xa1gica ni la Vara de Byrna." },
    { "Roi Cuirasse sans une \xc3\xa9gratignure", "Bats le Roi Cuirasse sans subir de d\xc3\xa9g\xc3\xa2ts. Sans Cape Magique ni Canne de Byrna." },
    { "Masken\xc3\xb6nig ohne Kratzer", "Besiege den Masken\xc3\xb6nig ohne Schaden zu nehmen. Ohne Magischen Umhang und Byrna-Stab." } } },
  { "nohit_arrghus", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Arghus senza un graffio", "Sconfiggi Arghus senza subire danni. Niente Mantello n\xc3\xa9 Bastone di Byrna." },
    { "Arrghus Without a Scratch", "Defeat Arrghus without taking damage. No Magic Cape or Cane of Byrna." },
    { "Arghus sin un rasgu\xc3\xb1o", "Derrota a Arghus sin recibir da\xc3\xb1o. Sin la Capa m\xc3\xa1gica ni la Vara de Byrna." },
    { "Meduso sans une \xc3\xa9gratignure", "Bats Meduso sans subir de d\xc3\xa9g\xc3\xa2ts. Sans Cape Magique ni Canne de Byrna." },
    { "Argus ohne Kratzer", "Besiege Argus ohne Schaden zu nehmen. Ohne Magischen Umhang und Byrna-Stab." } } },
  { "nohit_mothula", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Tarmantula senza un graffio", "Sconfiggi Tarmantula senza subire danni. Niente Mantello n\xc3\xa9 Bastone di Byrna." },
    { "Mothula Without a Scratch", "Defeat Mothula without taking damage. No Magic Cape or Cane of Byrna." },
    { "Polill\xc3\xa1ntula sin un rasgu\xc3\xb1o", "Derrota a Polill\xc3\xa1ntula sin recibir da\xc3\xb1o. Sin la Capa m\xc3\xa1gica ni la Vara de Byrna." },
    { "Mite sans une \xc3\xa9gratignure", "Bats Mite sans subir de d\xc3\xa9g\xc3\xa2ts. Sans Cape Magique ni Canne de Byrna." },
    { "Mothula ohne Kratzer", "Besiege Mothula ohne Schaden zu nehmen. Ohne Magischen Umhang und Byrna-Stab." } } },
  { "nohit_blind", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Cieco il Ladrone senza un graffio", "Sconfiggi Cieco il Ladrone senza subire danni. Niente Mantello n\xc3\xa9 Bastone di Byrna." },
    { "Blind Without a Scratch", "Defeat Blind without taking damage. No Magic Cape or Cane of Byrna." },
    { "Cegatox sin un rasgu\xc3\xb1o", "Derrota a Cegatox sin recibir da\xc3\xb1o. Sin la Capa m\xc3\xa1gica ni la Vara de Byrna." },
    { "L'Aveugle sans une \xc3\xa9gratignure", "Bats l'Aveugle sans subir de d\xc3\xa9g\xc3\xa2ts. Sans Cape Magique ni Canne de Byrna." },
    { "Blind ohne Kratzer", "Besiege Blind ohne Schaden zu nehmen. Ohne Magischen Umhang und Byrna-Stab." } } },
  { "nohit_kholdstare", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Augenfrost senza un graffio", "Sconfiggi Augenfrost senza subire danni. Niente Mantello n\xc3\xa9 Bastone di Byrna." },
    { "Kholdstare Without a Scratch", "Defeat Kholdstare without taking damage. No Magic Cape or Cane of Byrna." },
    { "Heladonte sin un rasgu\xc3\xb1o", "Derrota a Heladonte sin recibir da\xc3\xb1o. Sin la Capa m\xc3\xa1gica ni la Vara de Byrna." },
    { "\xc5\x92il de Glac\xc3\xa9 sans une \xc3\xa9gratignure", "Bats \xc5\x92il de Glac\xc3\xa9 sans subir de d\xc3\xa9g\xc3\xa2ts. Sans Cape Magique ni Canne de Byrna." },
    { "Froststarrer ohne Kratzer", "Besiege den Froststarrer ohne Schaden zu nehmen. Ohne Magischen Umhang und Byrna-Stab." } } },
  { "nohit_vitreous", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Vitreus senza un graffio", "Sconfiggi Vitreus senza subire danni. Niente Mantello n\xc3\xa9 Bastone di Byrna." },
    { "Vitreous Without a Scratch", "Defeat Vitreous without taking damage. No Magic Cape or Cane of Byrna." },
    { "Vitreus sin un rasgu\xc3\xb1o", "Derrota a Vitreus sin recibir da\xc3\xb1o. Sin la Capa m\xc3\xa1gica ni la Vara de Byrna." },
    { "Vitreux sans une \xc3\xa9gratignure", "Bats Vitreux sans subir de d\xc3\xa9g\xc3\xa2ts. Sans Cape Magique ni Canne de Byrna." },
    { "B\xc3\xb6ser Blick ohne Kratzer", "Besiege den B\xc3\xb6sen Blick ohne Schaden zu nehmen. Ohne Magischen Umhang und Byrna-Stab." } } },
  { "nohit_trinexx", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Trirex senza un graffio", "Sconfiggi Trirex senza subire danni. Niente Mantello n\xc3\xa9 Bastone di Byrna." },
    { "Trinexx Without a Scratch", "Defeat Trinexx without taking damage. No Magic Cape or Cane of Byrna." },
    { "Trinex sin un rasgu\xc3\xb1o", "Derrota a Trinex sin recibir da\xc3\xb1o. Sin la Capa m\xc3\xa1gica ni la Vara de Byrna." },
    { "Tricephale sans une \xc3\xa9gratignure", "Bats Tricephale sans subir de d\xc3\xa9g\xc3\xa2ts. Sans Cape Magique ni Canne de Byrna." },
    { "Trinexx ohne Kratzer", "Besiege Trinexx ohne Schaden zu nehmen. Ohne Magischen Umhang und Byrna-Stab." } } },
  { "nohit_ganon", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Ganon senza un graffio", "Sconfiggi Ganon senza subire danni. Niente Mantello n\xc3\xa9 Bastone di Byrna." },
    { "Ganon Without a Scratch", "Defeat Ganon without taking damage. No Magic Cape or Cane of Byrna." },
    { "Ganon sin un rasgu\xc3\xb1o", "Derrota a Ganon sin recibir da\xc3\xb1o. Sin la Capa m\xc3\xa1gica ni la Vara de Byrna." },
    { "Ganon sans une \xc3\xa9gratignure", "Bats Ganon sans subir de d\xc3\xa9g\xc3\xa2ts. Sans Cape Magique ni Canne de Byrna." },
    { "Ganon ohne Kratzer", "Besiege Ganon ohne Schaden zu nehmen. Ohne Magischen Umhang und Byrna-Stab." } } },
  { "armos_boomerang", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Il cavaliere rosso", "Abbatti l'ultimo Grand'Armos, quello rosso, solo col boomerang." },
    { "The Red Knight", "Bring down the last Armos Knight, the red one, with the boomerang alone." },
    { "El caballero rojo", "Derriba al \xc3\xbaltimo Caballero Armos, el rojo, solo con el bumer\xc3\xa1n." },
    { "Le Grand Armos rouge", "Abats le dernier Grand Armos, le rouge, avec le boomerang seul." },
    { "Der rote Ritter", "Bezwinge den letzten Armos-Ritter, den roten, nur mit dem Bumerang." } } },
  { "lanmolas_arrows", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Tiro al verme", "Sconfiggi i Lanmola colpendoli solo con le frecce." },
    { "Worm Shooting", "Defeat the Lanmolas hitting them only with arrows." },
    { "Tiro al gusano", "Derrota a los Lanmola golpe\xc3\xa1ndolos solo con flechas." },
    { "Tir aux vers", "Bats les Lanmolas en ne les touchant qu'avec des fl\xc3\xa8" "ches." },
    { "Wurmschie\xc3\x9f" "en", "Besiege die Lanmola, indem Du sie nur mit Pfeilen triffst." } } },
  { "moldorm_fast", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Venti secondi", "Sconfiggi Moldorm entro 20 secondi con la prima spada e senza il Martello." },
    { "Twenty Seconds", "Defeat Moldorm within 20 seconds with the first sword and no Hammer." },
    { "Veinte segundos", "Derrota a Moldorm en 20 segundos con la primera espada y sin el Martillo." },
    { "Vingt secondes", "Bats Moldorm en 20 secondes avec la premi\xc3\xa8re \xc3\xa9p\xc3\xa9" "e et sans le Marteau." },
    { "Zwanzig Sekunden", "Besiege Moldorm in 20 Sekunden mit dem ersten Schwert und ohne Hammer." } } },
  { "agahnim_nosword", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Rete contro magia", "Sconfiggi Agahnim nel castello senza mai usare la spada." },
    { "Net Against Magic", "Defeat Agahnim in the castle without ever using your sword." },
    { "Red contra magia", "Derrota a Agahnim en el castillo sin usar nunca la espada." },
    { "Filet contre magie", "Bats Agahnim au ch\xc3\xa2teau sans jamais utiliser ton \xc3\xa9p\xc3\xa9" "e." },
    { "Netz gegen Magie", "Besiege Agahnim in der Burg, ohne je Dein Schwert zu benutzen." } } },
  { "helmasaur_hammer", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Martello e argento", "Spacca la maschera del Re Elmasauro col Martello e finiscilo con le Frecce d'argento." },
    { "Hammer and Silver", "Smash the Helmasaur King's mask with the Hammer and finish him with Silver Arrows." },
    { "Martillo y plata", "Rompe la m\xc3\xa1scara del Rey Yelmosaurio con el Martillo y rem\xc3\xa1talo con flechas de plata." },
    { "Marteau et argent", "Brise le masque du Roi Cuirasse au Marteau et ach\xc3\xa8ve-le avec les Fl\xc3\xa8" "ches d'Argent." },
    { "Hammer und Silber", "Zerschlage die Maske des Masken\xc3\xb6nigs mit dem Hammer und erledige ihn mit Silberpfeilen." } } },
  { "arrghus_ice", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Ghiaccio nell'occhio", "Nell'ultima fase colpisci Arghus solo con la Bacchetta del Ghiaccio." },
    { "Ice in the Eye", "In the last phase hit Arrghus only with the Ice Rod." },
    { "Hielo en el ojo", "En la \xc3\xbaltima fase golpea a Arghus solo con el Cetro de hielo." },
    { "De la glace dans l'oeil", "Dans la derni\xc3\xa8re phase, ne touche Meduso qu'avec la Baguette de Glace." },
    { "Eis ins Auge", "Triff Argus in der letzten Phase nur mit dem Eisstab." } } },
  { "mothula_bees", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Sciame vendicatore", "Dai a Tarmantula il colpo finale con un'ape. Niente Mantello n\xc3\xa9 Bastone di Byrna." },
    { "Avenging Swarm", "Deal the final blow to Mothula with a bee. No Magic Cape or Cane of Byrna." },
    { "Enjambre vengador", "Da a Polill\xc3\xa1ntula el golpe final con una abeja. Sin la Capa m\xc3\xa1gica ni la Vara de Byrna." },
    { "Essaim vengeur", "Porte le coup final \xc3\xa0 Mite avec une abeille. Sans Cape Magique ni Canne de Byrna." },
    { "R\xc3\xa4" "chender Schwarm", "Gib Mothula mit einer Biene den Rest. Ohne Magischen Umhang und Byrna-Stab." } } },
  { "blind_somaria", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Blocchi su Cieco il Ladrone", "Sconfiggi Cieco il Ladrone colpendolo solo col Bastone di Somaria." },
    { "Blocks on Blind", "Defeat Blind hitting it only with the Cane of Somaria." },
    { "Bloques contra Cegatox", "Derrota a Cegatox golpe\xc3\xa1ndolo solo con la Vara de Somaria." },
    { "Des blocs sur l'Aveugle", "Bats l'Aveugle en ne le touchant qu'avec la Canne de Somaria." },
    { "Bl\xc3\xb6" "cke auf Blind", "Besiege Blind, indem Du ihn nur mit dem Somaria-Stab triffst." } } },
  { "kholdstare_fire", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Disgelo", "Sconfiggi Augenfrost colpendolo solo con la Bacchetta del Fuoco." },
    { "Thaw", "Defeat Kholdstare hitting it only with the Fire Rod." },
    { "Deshielo", "Derrota a Heladonte golpe\xc3\xa1ndolo solo con el Cetro de fuego." },
    { "D\xc3\xa9gel", "Bats \xc5\x92il de Glac\xc3\xa9 en ne le touchant qu'avec la Baguette de Feu." },
    { "Tauwetter", "Besiege den Froststarrer, indem Du ihn nur mit dem Feuerstab triffst." } } },
  { "vitreous_bombs", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Bombe e frecce", "Colpisci gli occhi piccoli di Vitreus solo con le bombe e quello grande solo con le frecce." },
    { "Bombs and Arrows", "Hit Vitreous's small eyes only with bombs and the big one only with arrows." },
    { "Bombas y flechas", "Golpea los ojos peque\xc3\xb1os de Vitreus solo con bombas y el grande solo con flechas." },
    { "Bombes et fl\xc3\xa8" "ches", "Touche les petits yeux de Vitreux qu'avec des bombes et le grand qu'avec des fl\xc3\xa8" "ches." },
    { "Bomben und Pfeile", "Triff die kleinen Augen des B\xc3\xb6sen Blicks nur mit Bomben und das gro\xc3\x9f" "e nur mit Pfeilen." } } },
  { "trinexx_elements", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Tre elementi", "Trirex: la testa di fuoco col ghiaccio, quella di ghiaccio col fuoco, il resto col Martello." },
    { "Three Elements", "Hit Trinexx's fire head with ice, its ice head with fire and the rest with the Hammer." },
    { "Tres elementos", "Golpea la cabeza de fuego de Trinex con hielo, la de hielo con fuego y el resto con el Martillo." },
    { "Trois \xc3\xa9l\xc3\xa9ments", "Tricephale : la t\xc3\xaate de feu avec la glace, celle de glace avec le feu, le reste au Marteau." },
    { "Drei Elemente", "Trinexx: den Feuerkopf mit Eis, den Eiskopf mit Feuer, den Rest mit dem Hammer." } } },
  { "agahnim2_nosword", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Senza lama", "Sconfiggi Agahnim sulla Torre di Ganon senza la spada e senza il Retino." },
    { "No Blade", "Defeat Agahnim in Ganon's Tower without the sword or the Bug-Catching Net." },
    { "Sin filo", "Derrota a Agahnim en la Torre de Ganon sin la espada ni la Red." },
    { "Sans lame", "Bats Agahnim dans la Tour de Ganon sans l'\xc3\xa9p\xc3\xa9" "e ni le Filet \xc3\xa0 Papillons." },
    { "Ohne Klinge", "Besiege Agahnim in Ganons Turm ohne Schwert und ohne Schmetterlingsnetz." } } },
  { "tiles_dodge", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Pioggia di piastrelle", "Schiva tutte le piastrelle volanti di una stanza, senza porte, Mantello o Byrna." },
    { "Tile Storm", "Dodge a room's flying tiles without a doorway, Magic Cape or Cane of Byrna." },
    { "Lluvia de baldosas", "Sobrevive a todas las baldosas voladoras de una sala sin que te golpeen y sin refugiarte en una puerta. Sin la Capa m\xc3\xa1gica ni la Vara de Byrna." },
    { "Pluie de dalles", "\xc3\x89vite toutes les dalles volantes d'une salle, sans porte, Cape ni Byrna." },
    { "Fliesenregen", "Weiche allen fliegenden Fliesen eines Raumes aus, ohne T\xc3\xbcr, Umhang oder Byrna." } } },
  { "trap_maiden", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Fanciulla sospetta", "Nella Tana dei Ladroni porta la fanciulla in tutti i punti dove si rifiuta di proseguire." },
    { "Suspicious Maiden", "In Thieves' Town, take the maiden to every spot where she refuses to go on." },
    { "Doncella sospechosa", "En la Cueva de los Bandidos lleva a la doncella a todos los lugares donde se niega a seguir." },
    { "Jeune fille suspecte", "Au Village des Hors-La-Loi, m\xc3\xa8ne la jeune fille partout o\xc3\xb9 elle refuse d'avancer." },
    { "Verd\xc3\xa4" "chtiges M\xc3\xa4" "dchen", "F\xc3\xbchre das M\xc3\xa4" "dchen im Dorf der Verbannten zu jeder Stelle, an der es nicht weiter will." } } },
  { "zelda_first", 1, kAch_Range, 0x37A, 8, 8, NULL, {
    { "Prima la principessa", "Libera Zelda nella Rocca Tartaruga prima di ogni altra fanciulla." },
    { "Princess First", "Free Zelda in Turtle Rock before any other maiden." },
    { "Primero la princesa", "Libera a Zelda en la Roca de la Tortuga antes que a cualquier otra doncella." },
    { "La princesse d'abord", "Lib\xc3\xa8re Zelda au Rocher de la Tortue avant toute autre jeune fille." },
    { "Die Prinzessin zuerst", "Befreie Zelda im Schildkr\xc3\xb6ten-Felsen vor allen anderen M\xc3\xa4" "dchen." } } },
  { "gt_swordless", 1, kAch_Live, 0, 0, 0, NULL, {
    { "Senza spada fino in cima", "Lascia la spada ai fabbri e completa la Torre di Ganon senza mai uscire n\xc3\xa9 morire." },
    { "Swordless to the Top", "Leave your sword with the smiths and clear Ganon's Tower without leaving or dying." },
    { "Sin espada hasta la cima", "Deja la espada a los herreros y supera la Torre de Ganon de una vez, sin salir ni morir." },
    { "Sans \xc3\xa9p\xc3\xa9" "e jusqu'au sommet", "Laisse ton \xc3\xa9p\xc3\xa9" "e aux forgerons et termine la Tour de Ganon sans sortir ni mourir." },
    { "Ohne Schwert bis nach oben", "Lass Dein Schwert bei den Schmieden und schaffe Ganons Turm, ohne hinauszugehen oder zu sterben." } } },
  // Palace of the Four Sword (FourSwordsPalace): its bosses leave no heart,
  // the room records them (bit 0x800) and the sword of each is a bit of 0x3B3
  { "fs_guardian", 1, kAch_Live, 0, 0, 0, "FourSwordsPalace", {
    { "Degno del Palazzo", "Convinci il guardiano a lasciarti entrare nel Palazzo Quadrispada." },
    { "Worthy of the Palace", "Persuade the guardian to let you into the Palace of the Four Sword." },
    { "Digno del Palacio", "Convence al guardi\xc3\xa1n de que te deje entrar en el Palacio de la Espada Cu\xc3\xa1" "druple." },
    { "Digne du Palais", "Convaincs le gardien de te laisser entrer au Palais de l'\xc3\x89p\xc3\xa9" "e de Quatre." },
    { "Des Palastes w\xc3\xbcrdig", "Bringe den W\xc3\xa4" "chter dazu, Dich in den Palast des Schwertes der Vier zu lassen." } } },
  { "fs_arrghus", 1, kAch_Boss, 0x3B3, 1, 0xCD, "FourSwordsPalace", {
    { "Il ritorno di Arghus", "Sconfiggi Arghus nel Palazzo Quadrispada." },
    { "Arrghus Returns", "Defeat Arrghus in the Palace of the Four Sword." },
    { "El regreso de Arghus", "Derrota a Arghus en el Palacio de la Espada Cu\xc3\xa1" "druple." },
    { "Le retour de Meduso", "Bats Meduso au Palais de l'\xc3\x89p\xc3\xa9" "e de Quatre." },
    { "Argus kehrt zur\xc3\xbc" "ck", "Besiege Argus im Palast des Schwertes der Vier." } } },
  { "fs_helmasaur", 1, kAch_Boss, 0x3B3, 2, 0x69, "FourSwordsPalace", {
    { "Il ritorno del Re Elmasauro", "Sconfiggi il Re Elmasauro nel Palazzo Quadrispada." },
    { "Helmasaur King Returns", "Defeat the Helmasaur King in the Palace of the Four Sword." },
    { "El regreso del Rey Yelmosaurio", "Derrota al Rey Yelmosaurio en el Palacio de la Espada Cu\xc3\xa1" "druple." },
    { "Le retour du Roi Cuirasse", "Bats le Roi Cuirasse au Palais de l'\xc3\x89p\xc3\xa9" "e de Quatre." },
    { "Der Masken\xc3\xb6nig kehrt zur\xc3\xbc" "ck", "Besiege den Masken\xc3\xb6nig im Palast des Schwertes der Vier." } } },
  { "fs_mothula", 1, kAch_Boss, 0x3B3, 4, 0xAD, "FourSwordsPalace", {
    { "Il ritorno di Tarmantula", "Sconfiggi Tarmantula nel Palazzo Quadrispada." },
    { "Mothula Returns", "Defeat Mothula in the Palace of the Four Sword." },
    { "El regreso de Polill\xc3\xa1ntula", "Derrota a Polill\xc3\xa1ntula en el Palacio de la Espada Cu\xc3\xa1" "druple." },
    { "Le retour de Mite", "Bats Mite au Palais de l'\xc3\x89p\xc3\xa9" "e de Quatre." },
    { "Mothula kehrt zur\xc3\xbc" "ck", "Besiege Mothula im Palast des Schwertes der Vier." } } },
  { "fs_blind", 1, kAch_Boss, 0x3B3, 8, 0xEC, "FourSwordsPalace", {
    { "Lo zio impostore", "Sconfiggi Cieco il Ladrone nel Palazzo Quadrispada." },
    { "The False Uncle", "Defeat Blind in the Palace of the Four Sword." },
    { "El t\xc3\xado impostor", "Derrota a Cegatox en el Palacio de la Espada Cu\xc3\xa1" "druple." },
    { "Le faux oncle", "Bats l'Aveugle au Palais de l'\xc3\x89p\xc3\xa9" "e de Quatre." },
    { "Der falsche Onkel", "Besiege Blind im Palast des Schwertes der Vier." } } },
  { "fs_four_swords", 1, kAch_Bits, 0x3B3, 0x0F, 0, "FourSwordsPalace", {
    { "Le quattro spade", "Prendi le spade dei quattro boss del Palazzo Quadrispada." },
    { "The Four Swords", "Take the swords of the four bosses of the Palace of the Four Sword." },
    { "Las cuatro espadas", "Toma las espadas de los cuatro jefes del Palacio de la Espada Cu\xc3\xa1" "druple." },
    { "Les quatre \xc3\xa9p\xc3\xa9" "es", "Prends les \xc3\xa9p\xc3\xa9" "es des quatre boss du Palais de l'\xc3\x89p\xc3\xa9" "e de Quatre." },
    { "Die vier Schwerter", "Nimm die Schwerter der vier Bosse im Palast des Schwertes der Vier." } } },
  { "fs_final", 1, kAch_Live, 0, 0, 0, "FourSwordsPalace", {
    { "Quattro contro uno", "Sconfiggi i quattro Link nel cuore del Palazzo Quadrispada." },
    { "Four Against One", "Defeat the four Links at the heart of the Palace of the Four Sword." },
    { "Cuatro contra uno", "Derrota a los cuatro Link en el coraz\xc3\xb3n del Palacio de la Espada Cu\xc3\xa1" "druple." },
    { "Quatre contre un", "Bats les quatre Link au c\xc5\x93ur du Palais de l'\xc3\x89p\xc3\xa9" "e de Quatre." },
    { "Vier gegen einen", "Besiege die vier Links im Herzen des Palastes des Schwertes der Vier." } } },
  { "fs_nohit_links", 1, kAch_Live, 0, 0, 0, "FourSwordsPalace", {
    { "Quattro Link senza un graffio", "Sconfiggi i quattro Link senza subire danni. Niente Mantello n\xc3\xa9 Bastone di Byrna." },
    { "Four Links Without a Scratch", "Defeat the four Links without taking damage. No Magic Cape or Cane of Byrna." },
    { "Cuatro Link sin un rasgu\xc3\xb1o", "Derrota a los cuatro Link sin recibir da\xc3\xb1o. Sin la Capa m\xc3\xa1gica ni la Vara de Byrna." },
    { "Quatre Link sans une \xc3\xa9gratignure", "Bats les quatre Link sans subir de d\xc3\xa9g\xc3\xa2ts. Sans Cape Magique ni Canne de Byrna." },
    { "Vier Links ohne Kratzer", "Besiege die vier Links ohne Schaden zu nehmen. Ohne Magischen Umhang und Byrna-Stab." } } },
  { "boots", 2, kAch_Range, 0x355, 1, 0xFF, NULL, {
    { "Corsa di Pegaso", "Ottieni i Calzari di Pegaso." },
    { "Pegasus Dash", "Get the Pegasus Boots." },
    { "Carrera de Pegaso", "Consigue los Zapatos de Pegaso." },
    { "Course de P\xc3\xa9gase", "Obtiens les Bottes de P\xc3\xa9gase." },
    { "Pegasus-Sprint", "Erhalte die Pegasus-Schuhe." } } },
  { "bombs", 2, kAch_Range, 0x343, 1, 0xFF, NULL, {
    { "Bombarolo", "Procurati delle bombe." },
    { "Bomber", "Get some bombs." },
    { "Bombardero", "Consigue unas bombas." },
    { "Artificier", "Procure-toi des bombes." },
    { "Bombenleger", "Besorge Dir Bomben." } } },
  { "first_bottle", 2, kAch_AnyBottleOwned, 0, 0, 0, NULL, {
    { "Prima ampolla", "Trova un'Ampolla." },
    { "First Bottle", "Find a bottle." },
    { "Primera botella", "Encuentra una botella." },
    { "Premier flacon", "Trouve un Flacon." },
    { "Erste Flasche", "Finde eine Flasche." } } },
  { "bug_net", 2, kAch_Range, 0x34D, 1, 0xFF, NULL, {
    { "Retino per farfalle", "Ottieni il Retino per farfalle." },
    { "Bug Catcher", "Get the Bug-Catching Net." },
    { "Cazabichos", "Consigue la Red." },
    { "Chasseur de papillons", "Obtiens le Filet \xc3\xa0 Papillons." },
    { "Schmetterlingsf\xc3\xa4nger", "Erhalte das Schmetterlingsnetz." } } },
  { "magic_powder", 2, kAch_Range, 0x344, 2, 0xFF, NULL, {
    { "Polvere Magica", "Fatti preparare la Polvere Magica dalla strega." },
    { "Magic Powder", "Have the witch make the Magic Powder." },
    { "Polvos m\xc3\xa1gicos", "Haz que la bruja prepare los Polvos m\xc3\xa1gicos." },
    { "Poudre Magique", "Fais pr\xc3\xa9parer la Poudre Magique par la sorci\xc3\xa8re." },
    { "Magisches Puder", "Lass die Hexe das Magische Puder zubereiten." } } },
  { "bow", 2, kAch_Range, 0x340, 1, 0xFF, NULL, {
    { "Arciere", "Trova l'Arco." },
    { "Archer", "Find the Bow." },
    { "Arquero", "Encuentra el Arco." },
    { "Archer", "Trouve l'Arc." },
    { "Bogensch\xc3\xbctze", "Finde den Bogen." } } },
  { "book", 2, kAch_Range, 0x34E, 1, 0xFF, NULL, {
    { "Libro di Mudora", "Trova il Libro di Mudora." },
    { "Book of Mudora", "Find the Book of Mudora." },
    { "Libro de Mudora", "Encuentra el Libro de Mudora." },
    { "Livre de Mudora", "Trouve le Livre de Mudora." },
    { "Buch Mudora", "Finde das Buch Mudora." } } },
  { "hookshot", 2, kAch_Range, 0x342, 1, 0xFF, NULL, {
    { "Arpione", "Trova l'Arpione." },
    { "Hookshot", "Find the Hookshot." },
    { "Gancho", "Encuentra el Gancho." },
    { "Grappin", "Trouve le Grappin." },
    { "Enterhaken", "Finde den Enterhaken." } } },
  { "power_glove", 2, kAch_Range, 0x354, 1, 0xFF, NULL, {
    { "Guanti della Forza", "Ottieni i Guanti della Forza." },
    { "Power Glove", "Get the Power Glove." },
    { "Guante de fuerza", "Consigue el Guante de fuerza." },
    { "Gant de la Puissance", "Obtiens le Gant de la Puissance." },
    { "Krafthandschuh", "Erhalte den Krafthandschuh." } } },
  { "ice_rod", 2, kAch_Range, 0x346, 1, 0xFF, NULL, {
    { "Bacchetta del Ghiaccio", "Ottieni la Bacchetta del Ghiaccio." },
    { "Ice Rod", "Get the Ice Rod." },
    { "Cetro de hielo", "Consigue el Cetro de hielo." },
    { "Baguette de Glace", "Obtiens la Baguette de Glace." },
    { "Eisstab", "Erhalte den Eisstab." } } },
  { "flippers", 2, kAch_Range, 0x356, 1, 0xFF, NULL, {
    { "Pinne di Zora", "Ottieni le Pinne di Zora." },
    { "Zora's Flippers", "Get Zora's Flippers." },
    { "Aletas de Zora", "Consigue las Aletas de Zora." },
    { "Palmes de Zora", "Obtiens les Palmes de Zora." },
    { "Zoras Flossen", "Erhalte Zoras Flossen." } } },
  { "magic_boomerang", 2, kAch_Range, 0x341, 2, 0xFF, NULL, {
    { "Boomerang magico", "Ottieni il Boomerang magico." },
    { "Magical Boomerang", "Get the Magical Boomerang." },
    { "Bumer\xc3\xa1n m\xc3\xa1gico", "Consigue el Bumer\xc3\xa1n m\xc3\xa1gico." },
    { "Boomerang Magique", "Obtiens le Boomerang Magique." },
    { "Zauber-Bumerang", "Erhalte den Zauber-Bumerang." } } },
  { "mirror", 2, kAch_Range, 0x353, 2, 0xFF, NULL, {
    { "Specchio Magico", "Ottieni lo Specchio Magico." },
    { "Magic Mirror", "Get the Magic Mirror." },
    { "Espejo m\xc3\xa1gico", "Consigue el Espejo m\xc3\xa1gico." },
    { "Miroir Magique", "Obtiens le Miroir Magique." },
    { "Zauberspiegel", "Erhalte den Zauberspiegel." } } },
  { "moon_pearl", 2, kAch_Range, 0x357, 1, 0xFF, NULL, {
    { "Perla Lunare", "Trova la Perla Lunare: niente pi\xc3\xb9 forma di coniglio." },
    { "Moon Pearl", "Find the Moon Pearl: no more bunny form." },
    { "Perla de la Luna", "Encuentra la Perla de la Luna: se acab\xc3\xb3 la forma de conejo." },
    { "Perle de Lune", "Trouve la Perle de Lune : fini la forme de lapin." },
    { "Mondperle", "Finde die Mondperle: Schluss mit der Hasengestalt." } } },
  { "hammer", 2, kAch_Range, 0x34B, 1, 0xFF, NULL, {
    { "Martello Magico", "Ottieni il Martello Magico." },
    { "Magic Hammer", "Get the Magic Hammer." },
    { "Martillo m\xc3\xa1gico", "Consigue el Martillo m\xc3\xa1gico." },
    { "Marteau Magique", "Obtiens le Marteau Magique." },
    { "Hammer", "Erhalte den Hammer." } } },
  { "half_magic", 2, kAch_Range, 0x37B, 1, 0xFF, NULL, {
    { "Met\xc3\xa0 magia", "Fatti dimezzare il consumo di magia." },
    { "Half Magic", "Have your magic use halved." },
    { "Mitad de magia", "Reduce a la mitad el consumo de magia." },
    { "Demi-magie", "Fais r\xc3\xa9" "duire de moiti\xc3\xa9 ta consommation de magie." },
    { "Halbe Magie", "Lass Deinen Magieverbrauch halbieren." } } },
  { "cape", 2, kAch_Range, 0x352, 1, 0xFF, NULL, {
    { "Mantello Magico", "Ottieni il Mantello Magico." },
    { "Magic Cape", "Get the Magic Cape." },
    { "Capa m\xc3\xa1gica", "Consigue la Capa m\xc3\xa1gica." },
    { "Cape Magique", "Obtiens la Cape Magique." },
    { "Magischer Umhang", "Erhalte den Magischen Umhang." } } },
  { "titans_mitt", 2, kAch_Range, 0x354, 2, 0xFF, NULL, {
    { "Bracciali del Titano", "Ottieni i Bracciali del Titano." },
    { "Titan's Mitt", "Get the Titan's Mitt." },
    { "Guante del Tit\xc3\xa1n", "Consigue el Guante del Tit\xc3\xa1n." },
    { "Moufle du Titan", "Obtiens la Moufle du Titan." },
    { "Titanenhandschuh", "Erhalte den Titanenhandschuh." } } },
  { "fire_rod", 2, kAch_Range, 0x345, 1, 0xFF, NULL, {
    { "Bacchetta del Fuoco", "Ottieni la Bacchetta del Fuoco." },
    { "Fire Rod", "Get the Fire Rod." },
    { "Cetro de fuego", "Consigue el Cetro de fuego." },
    { "Baguette de Feu", "Obtiens la Baguette de Feu." },
    { "Feuerstab", "Erhalte den Feuerstab." } } },
  { "somaria", 2, kAch_Range, 0x350, 1, 0xFF, NULL, {
    { "Bastone di Somaria", "Ottieni il Bastone di Somaria." },
    { "Cane of Somaria", "Get the Cane of Somaria." },
    { "Vara de Somaria", "Consigue la Vara de Somaria." },
    { "Canne de Somaria", "Obtiens la Canne de Somaria." },
    { "Somaria-Stab", "Erhalte den Somaria-Stab." } } },
  { "byrna", 2, kAch_Range, 0x351, 1, 0xFF, NULL, {
    { "Bastone di Byrna", "Ottieni il Bastone di Byrna." },
    { "Cane of Byrna", "Get the Cane of Byrna." },
    { "Vara de Byrna", "Consigue la Vara de Byrna." },
    { "Canne de Byrna", "Obtiens la Canne de Byrna." },
    { "Byrna-Stab", "Erhalte den Byrna-Stab." } } },
  { "ether", 2, kAch_Range, 0x348, 1, 0xFF, NULL, {
    { "Medaglione Etere", "Ottieni il medaglione Etere." },
    { "Ether Medallion", "Get the Ether Medallion." },
    { "Medall\xc3\xb3n de la Helada", "Consigue el Medall\xc3\xb3n de la Helada." },
    { "M\xc3\xa9" "daillon d'Ether", "Obtiens le M\xc3\xa9" "daillon d'Ether." },
    { "Luft-Medaillon", "Erhalte das Luft-Medaillon." } } },
  { "bombos", 2, kAch_Range, 0x347, 1, 0xFF, NULL, {
    { "Medaglione Fiamma", "Ottieni il medaglione Fiamma." },
    { "Bombos Medallion", "Get the Bombos Medallion." },
    { "Medall\xc3\xb3n de la Llamarada", "Consigue el Medall\xc3\xb3n de la Llamarada." },
    { "M\xc3\xa9" "daillon des Flammes", "Obtiens le M\xc3\xa9" "daillon des Flammes." },
    { "Feuer-Medaillon", "Erhalte das Feuer-Medaillon." } } },
  { "quake", 2, kAch_Range, 0x349, 1, 0xFF, NULL, {
    { "Medaglione Sisma", "Ottieni il medaglione Sisma." },
    { "Quake Medallion", "Get the Quake Medallion." },
    { "Medall\xc3\xb3n del Temblor", "Consigue el Medall\xc3\xb3n del Temblor." },
    { "M\xc3\xa9" "daillon des Secousses", "Obtiens le M\xc3\xa9" "daillon des Secousses." },
    { "Erde-Medaillon", "Erhalte das Erde-Medaillon." } } },
  { "flute", 2, kAch_Range, 0x34C, 3, 0xFF, NULL, {
    { "In volo", "Suona l'Ocarina al villaggio e chiama l'uccello." },
    { "Take Flight", "Play the Flute in the village to call the bird." },
    { "Alzar el vuelo", "Toca la Ocarina en la aldea para llamar al p\xc3\xa1jaro." },
    { "Envol", "Joue de la Fl\xc3\xbbte au village pour appeler l'oiseau." },
    { "Abflug", "Spiele im Dorf die Fl\xc3\xb6te, um den Vogel zu rufen." } } },
  { "silver_arrows", 2, kAch_Range, 0x340, 3, 0xFF, NULL, {
    { "Frecce d'argento", "Ottieni le Frecce d'argento." },
    { "Silver Arrows", "Get the Silver Arrows." },
    { "Flechas de plata", "Consigue las Flechas de plata." },
    { "Fl\xc3\xa8" "ches d'Argent", "Obtiens les Fl\xc3\xa8" "ches d'Argent." },
    { "Silberpfeile", "Erhalte die Silberpfeile." } } },
  { "tempered_sword", 2, kAch_Range, 0x359, 3, 0xFF, NULL, {
    { "Spada Temprata", "Fatti temprare la spada dai fabbri." },
    { "Tempered Sword", "Have the smiths temper your sword." },
    { "Espada templada", "Haz que los herreros templen tu espada." },
    { "\xc3\x89p\xc3\xa9" "e tremp\xc3\xa9" "e", "Fais tremper ton \xc3\xa9p\xc3\xa9" "e par les forgerons." },
    { "Geh\xc3\xa4rtetes Schwert", "Lass Dein Schwert von den Schmieden h\xc3\xa4rten." } } },
  { "golden_sword", 2, kAch_Range, 0x359, 4, 4, NULL, {
    { "Spada d'Oro", "Ottieni la Spada d'Oro dalla Grande Fata della piramide." },
    { "Golden Sword", "Get the Golden Sword from the Great Fairy of the pyramid." },
    { "Espada dorada", "Consigue la Espada dorada de la Gran Hada de la pir\xc3\xa1mide." },
    { "\xc3\x89p\xc3\xa9" "e d'or", "Obtiens l'\xc3\x89p\xc3\xa9" "e d'or de la Grande F\xc3\xa9" "e de la pyramide." },
    { "Goldenes Schwert", "Erhalte das Goldene Schwert von der Gro\xc3\x9f" "en Fee der Pyramide." } } },
  { "mirror_shield", 2, kAch_Range, 0x35A, 3, 0xFF, NULL, {
    { "Scudo Specchio", "Ottieni lo Scudo Specchio." },
    { "Mirror Shield", "Get the Mirror Shield." },
    { "Escudo espejo", "Consigue el Escudo espejo." },
    { "Bouclier Miroir", "Obtiens le Bouclier Miroir." },
    { "Spiegelschild", "Erhalte das Spiegelschild." } } },
  { "blue_mail", 2, kAch_Range, 0x35B, 1, 0xFF, NULL, {
    { "Corazza blu", "Ottieni la Corazza blu." },
    { "Blue Mail", "Get the Blue Mail." },
    { "Cota de malla azul", "Consigue la Cota de malla azul." },
    { "Cotte de Maille Bleue", "Obtiens la Cotte de Maille Bleue." },
    { "Blaue R\xc3\xbcstung", "Erhalte die Blaue R\xc3\xbcstung." } } },
  { "red_mail", 2, kAch_Range, 0x35B, 2, 0xFF, NULL, {
    { "Corazza rossa", "Ottieni la Corazza rossa." },
    { "Red Mail", "Get the Red Mail." },
    { "Cota de malla roja", "Consigue la Cota de malla roja." },
    { "Cotte de Maille Rouge", "Obtiens la Cotte de Maille Rouge." },
    { "Rote R\xc3\xbcstung", "Erhalte die Rote R\xc3\xbcstung." } } },
  { "four_bottles", 2, kAch_AllBottles, 0, 0, 0, NULL, {
    { "Quattro ampolle", "Possiedi tutte e quattro le Ampolle." },
    { "Four Bottles", "Own all four bottles." },
    { "Cuatro botellas", "Ten las cuatro botellas." },
    { "Quatre flacons", "Poss\xc3\xa8" "de les quatre Flacons." },
    { "Vier Flaschen", "Besitze alle vier Flaschen." } } },
  { "bottled_fairy", 2, kAch_AnyBottle, 6, 0, 0, NULL, {
    { "Fata in ampolla", "Cattura una fata in un'Ampolla." },
    { "Bottled Fairy", "Catch a fairy in a bottle." },
    { "Hada embotellada", "Atrapa un hada en una botella." },
    { "F\xc3\xa9" "e en flacon", "Attrape une f\xc3\xa9" "e dans un Flacon." },
    { "Fee in der Flasche", "Fange eine Fee in einer Flasche." } } },
  { "good_bee", 2, kAch_AnyBottle, 8, 0, 0, NULL, {
    { "Ape d'oro", "Cattura l'Ape d'oro." },
    { "Good Bee", "Catch the Good Bee." },
    { "Abeja dorada", "Atrapa la Abeja dorada." },
    { "Abeille d'or", "Attrape l'Abeille d'or." },
    { "Goldene Biene", "Fange die Goldene Biene." } } },
  { "gold_potion", 2, kAch_AnyBottle, 9, 0, 0, "GoldPotion", {
    { "Pozione d'oro", "Metti una Pozione d'oro in un'Ampolla." },
    { "Gold Medicine", "Put some Gold Medicine in a bottle." },
    { "Poci\xc3\xb3n dorada", "Pon una Poci\xc3\xb3n dorada en una botella." },
    { "Potion dor\xc3\xa9" "e", "Mets une Potion dor\xc3\xa9" "e dans un Flacon." },
    { "Goldelixier", "F\xc3\xbclle ein Goldelixier in eine Flasche." } } },
  { "fairy_upgrade", 2, kAch_EitherGe, 0x370, 1, 0, NULL, {
    { "Dono della fata", "Aumenta le bombe o le frecce che puoi portare." },
    { "Fairy's Gift", "Increase how many bombs or arrows you can carry." },
    { "Regalo del hada", "Aumenta cu\xc3\xa1ntas bombas o flechas puedes llevar." },
    { "Cadeau de la f\xc3\xa9" "e", "Augmente le nombre de bombes ou de fl\xc3\xa8" "ches que tu peux porter." },
    { "Geschenk der Fee", "Erh\xc3\xb6he die Zahl der Bomben oder Pfeile, die Du tragen kannst." } } },
  { "bombs_50", 2, kAch_Range, 0x370, 7, 0xFF, NULL, {
    { "Cinquanta bombe", "Porta fino a 50 bombe." },
    { "Fifty Bombs", "Carry up to 50 bombs." },
    { "Cincuenta bombas", "Lleva hasta 50 bombas." },
    { "Cinquante bombes", "Porte jusqu'\xc3\xa0 50 bombes." },
    { "F\xc3\xbcnfzig Bomben", "Trage bis zu 50 Bomben." } } },
  { "arrows_70", 2, kAch_Range, 0x371, 7, 0xFF, NULL, {
    { "Settanta frecce", "Porta fino a 70 frecce." },
    { "Seventy Arrows", "Carry up to 70 arrows." },
    { "Setenta flechas", "Lleva hasta 70 flechas." },
    { "Soixante-dix fl\xc3\xa8" "ches", "Porte jusqu'\xc3\xa0 70 fl\xc3\xa8" "ches." },
    { "Siebzig Pfeile", "Trage bis zu 70 Pfeile." } } },
  { "twenty_hearts", 2, kAch_Range, 0x36C, 0xA0, 0xFF, NULL, {
    { "Venti cuori", "Arriva a venti cuori." },
    { "Twenty Hearts", "Reach twenty hearts." },
    { "Veinte corazones", "Llega a veinte corazones." },
    { "Vingt coeurs", "Atteins vingt coeurs." },
    { "Zwanzig Herzen", "Erreiche zwanzig Herzen." } } },
  { "rupees", 2, kAch_WordGe, 0x360, 0x3E7, 0, NULL, {
    { "Gran tesoro", "Accumula 999 rupie." },
    { "Fortune", "Hold 999 rupees." },
    { "Gran fortuna", "Acumula 999 rupias." },
    { "Fortune", "Accumule 999 rubis." },
    { "Verm\xc3\xb6gen", "Sammle 999 Rubine." } } },
  { "all_items", 2, kAch_AllItems, 0, 0, 0, NULL, {
    { "Collezionista", "Ottieni tutti gli strumenti, il miglior equipaggiamento e i potenziamenti." },
    { "Collector", "Get every item, the best equipment and all upgrades." },
    { "Coleccionista", "Consigue todos los objetos, el mejor equipo y todas las mejoras." },
    { "Collectionneur", "Obtiens tous les objets, le meilleur \xc3\xa9quipement et toutes les am\xc3\xa9liorations." },
    { "Sammler", "Erhalte alle Gegenst\xc3\xa4nde, die beste Ausr\xc3\xbcstung und alle Verbesserungen." } } },
  { "chests_lightworld", 3, kAch_Chests, kCS_lightworld, 0, 0, NULL, {
    { "Esploratore della Luce", "Apri tutti i forzieri del Mondo della Luce fuori dai labirinti." },
    { "Light World Explorer", "Open every chest of the Light World outside the dungeons." },
    { "Explorador de la Luz", "Abre todos los cofres del Mundo de la Luz fuera de las mazmorras." },
    { "Explorateur de la Lumi\xc3\xa8re", "Ouvre tous les coffres du Monde de la Lumi\xc3\xa8re hors des donjons." },
    { "Entdecker der Lichtwelt", "\xc3\x96" "ffne alle Truhen der Lichtwelt au\xc3\x9f" "erhalb der Verliese." } } },
  { "chests_darkworld", 3, kAch_Chests, kCS_darkworld, 0, 0, NULL, {
    { "Esploratore delle Tenebre", "Apri tutti i forzieri del Mondo delle Tenebre fuori dai labirinti." },
    { "Dark World Explorer", "Open every chest of the Dark World outside the dungeons." },
    { "Explorador de las Tinieblas", "Abre todos los cofres del Mundo de las Tinieblas fuera de las mazmorras." },
    { "Explorateur des T\xc3\xa9n\xc3\xa8" "bres", "Ouvre tous les coffres du Monde des T\xc3\xa9n\xc3\xa8" "bres hors des donjons." },
    { "Entdecker der Schattenwelt", "\xc3\x96" "ffne alle Truhen der Schattenwelt au\xc3\x9f" "erhalb der Verliese." } } },
  { "hoarder_red", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Bottino rosso", "Fatti lasciare una rupia rossa da una delle creature che si nascondono sotto pietre e cespugli." },
    { "Red Loot", "Get a red rupee from one of the creatures hiding under rocks and bushes." },
    { "Bot\xc3\xadn rojo", "Consigue una rupia roja de una de las criaturas que se esconden bajo rocas y arbustos." },
    { "Butin rouge", "Obtiens un rubis rouge d'une des cr\xc3\xa9" "atures cach\xc3\xa9" "es sous les pierres et les buissons." },
    { "Rote Beute", "Erhalte einen roten Rubin von einem der Wesen, die sich unter Steinen und B\xc3\xbcschen verstecken." } } },
  { "portrait_rupees", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Ritratto generoso", "Fai cadere le rupie da un ritratto appeso in una casa." },
    { "Generous Portrait", "Make a portrait hanging in a house drop its rupees." },
    { "Retrato generoso", "Haz que un retrato colgado en una casa suelte sus rupias." },
    { "Portrait g\xc3\xa9n\xc3\xa9reux", "Fais tomber les rubis d'un portrait accroch\xc3\xa9 dans une maison." },
    { "Gro\xc3\x9fz\xc3\xbcgiges Portr\xc3\xa4t", "Lass die Rubine aus einem Portr\xc3\xa4t in einem Haus fallen." } } },
  { "cucco_frenzy", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Pollaio in rivolta", "Fai infuriare le galline." },
    { "Henhouse Riot", "Make the cuccos furious." },
    { "Gallinero en pie de guerra", "Enfurece a los cucos." },
    { "Basse-cour en r\xc3\xa9volte", "Mets les poules en col\xc3\xa8re." },
    { "H\xc3\xbchnerstall in Aufruhr", "Bringe die H\xc3\xbchner in Rage." } } },
  { "mute_man", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Il finto muto", "Scopri che l'uomo silenzioso vicino al deserto sa parlare." },
    { "Not So Mute", "Find out that the silent man near the desert can talk." },
    { "El falso mudo", "Descubre que el hombre callado cerca del desierto sabe hablar." },
    { "Pas si muet", "D\xc3\xa9" "couvre que l'homme silencieux pr\xc3\xa8s du d\xc3\xa9sert sait parler." },
    { "Gar nicht so stumm", "Finde heraus, dass der schweigsame Mann bei der W\xc3\xbcste sprechen kann." } } },
  { "grass_thief", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Ladruncolo nell'erba", "Fatti lasciare qualcosa dal ladruncolo che salta fuori dall'erba." },
    { "Thief in the Grass", "Make the little thief who jumps out of the grass drop something." },
    { "Ladronzuelo en la hierba", "Haz que el ladronzuelo que sale de la hierba suelte algo." },
    { "Voleur dans l'herbe", "Fais l\xc3\xa2" "cher quelque chose au petit voleur qui sort de l'herbe." },
    { "Dieb im Gras", "Bringe den kleinen Dieb, der aus dem Gras springt, dazu, etwas fallen zu lassen." } } },
  { "secret_tip", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Mancia segreta", "Ricevi delle rupie in segreto come ringraziamento." },
    { "Secret Tip", "Receive some rupees in secret as thanks." },
    { "Propina secreta", "Recibe unas rupias en secreto como agradecimiento." },
    { "Pourboire secret", "Re\xc3\xa7ois des rubis en secret pour te remercier." },
    { "Heimliches Trinkgeld", "Erhalte heimlich Rubine als Dank." } } },
  { "fish_trade", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Pesce fresco", "Scambia un pesce con un mercante." },
    { "Fresh Fish", "Trade a fish with a merchant." },
    { "Pescado fresco", "Cambia un pez con un mercader." },
    { "Poisson frais", "\xc3\x89" "change un poisson avec un marchand." },
    { "Frischer Fisch", "Tausche einen Fisch bei einem H\xc3\xa4ndler." } } },
  { "bee_sale", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Ape da collezione", "Vendi un insetto raro a un mercante." },
    { "Collector's Bee", "Sell a rare insect to a merchant." },
    { "Abeja de colecci\xc3\xb3n", "Vende un insecto raro a un mercader." },
    { "Abeille de collection", "Vends un insecte rare \xc3\xa0 un marchand." },
    { "Sammlerbiene", "Verkaufe einem H\xc3\xa4ndler ein seltenes Insekt." } } },
  { "granny_fairy", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Una nonna in ampolla", "Trasforma in fata la vecchina che spazza a Kakariko e mettila in un'Ampolla." },
    { "Granny in a Bottle", "Turn the old woman sweeping in Kakariko into a fairy and put her in a bottle." },
    { "Abuela embotellada", "Convierte en hada a la anciana que barre en Kakariko y m\xc3\xa9tela en una botella." },
    { "Une grand-m\xc3\xa8re en flacon", "Change en f\xc3\xa9" "e la vieille femme qui balaie \xc3\xa0 Cocorico et mets-la dans un Flacon." },
    { "Oma in der Flasche", "Verwandle die alte Frau, die in Kakariko fegt, in eine Fee und fange sie in einer Flasche." } } },
  { "talking_hen", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Gallina parlante", "Ridai per un momento la forma umana a una gallina e ascolta cosa ti dice." },
    { "Talking Hen", "Give a cucco back her human shape for a moment and hear what she says." },
    { "Gallina parlanchina", "Devuelve por un momento la forma humana a un cuco y escucha lo que dice." },
    { "Poule parlante", "Rends un instant sa forme humaine \xc3\xa0 une poule et \xc3\xa9" "coute ce qu'elle dit." },
    { "Sprechendes Huhn", "Gib einem Huhn kurz seine Menschengestalt zur\xc3\xbc" "ck und h\xc3\xb6re, was es sagt." } } },
  { "running_man", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Pi\xc3\xb9 veloce del vento", "Raggiungi l'uomo che scappa a Kakariko." },
    { "Faster Than the Wind", "Catch the man who runs away in Kakariko." },
    { "M\xc3\xa1s r\xc3\xa1pido que el viento", "Alcanza al hombre que huye en Kakariko." },
    { "Plus rapide que le vent", "Rattrape l'homme qui s'enfuit \xc3\xa0 Cocorico." },
    { "Schneller als der Wind", "Hole den Mann ein, der in Kakariko davonl\xc3\xa4uft." } } },
  { "woods_jackpot", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Colpo grosso", "Vinci le 300 rupie al gioco dei forzieri nel Bosco Perduto." },
    { "Jackpot", "Win the 300 rupees at the chest game in the Lost Woods." },
    { "Premio gordo", "Gana las 300 rupias en el juego de cofres del Bosque Perdido." },
    { "Gros lot", "Gagne les 300 rubis au jeu des coffres des Bois Perdus." },
    { "Hauptgewinn", "Gewinne die 300 Rubine beim Truhenspiel in den Verlorenen W\xc3\xa4ldern." } } },
  { "shield_upgrade", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Scudo in regalo", "Fai potenziare il tuo scudo senza comprarne uno nuovo." },
    { "Shield Upgrade", "Get your shield upgraded without buying a new one." },
    { "Escudo mejorado", "Mejora tu escudo sin comprar uno nuevo." },
    { "Bouclier offert", "Fais am\xc3\xa9liorer ton bouclier sans en acheter un nouveau." },
    { "Schild geschenkt", "Lass Dein Schild verbessern, ohne ein neues zu kaufen." } } },
  { "free_medicine", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Onest\xc3\xa0 premiata", "Ricevi gratis un'Ampolla di Pozione Magica." },
    { "Honesty Pays", "Get a bottle of green potion for free." },
    { "La honestidad paga", "Consigue gratis una botella de poci\xc3\xb3n verde." },
    { "L'honn\xc3\xaatet\xc3\xa9 paie", "Re\xc3\xa7ois gratuitement un Flacon d'Elixir de Magie." },
    { "Ehrlichkeit zahlt sich aus", "Erhalte gratis eine Flasche Zauberelixier." } } },
  { "statue_rupees", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Tesoro della statua", "Fai uscire le rupie da una statua di Agahnim." },
    { "Statue Treasure", "Make an Agahnim statue release its rupees." },
    { "Tesoro de la estatua", "Haz que una estatua de Agahnim suelte sus rupias." },
    { "Tr\xc3\xa9sor de la statue", "Fais sortir les rubis d'une statue d'Agahnim." },
    { "Schatz der Statue", "Bringe eine Agahnim-Statue dazu, ihre Rubine herzugeben." } } },
  { "kiki_mirror", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Scimmia testarda", "Prova a portare Kiki nel Mondo della Luce." },
    { "Stubborn Monkey", "Try to take Kiki to the Light World." },
    { "Mono testarudo", "Intenta llevar a Kiki al Mundo de la Luz." },
    { "Singe t\xc3\xaatu", "Essaie d'emmener Kiki dans le Monde de la Lumi\xc3\xa8re." },
    { "Sturer Affe", "Versuche, Kiki in die Lichtwelt mitzunehmen." } } },
  { "told_off", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Lavoro da professionisti", "Fatti rimproverare per aver fatto il lavoro di un altro." },
    { "Leave It to the Pros", "Get told off for doing someone else's job." },
    { "Cosa de profesionales", "Haz que te rega\xc3\xb1" "en por hacer el trabajo de otro." },
    { "Laisse faire les pros", "Fais-toi gronder pour avoir fait le travail d'un autre." },
    { "Arbeit f\xc3\xbcr Profis", "Lass Dich ausschimpfen, weil Du die Arbeit eines anderen gemacht hast." } } },
  { "early_cape", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Mantello in anticipo", "Ottieni il Mantello Magico prima dei Bracciali del Titano." },
    { "Early Cape", "Get the Magic Cape before the Titan's Mitt." },
    { "Capa temprana", "Consigue la Capa m\xc3\xa1gica antes del Guante del Tit\xc3\xa1n." },
    { "Cape en avance", "Obtiens la Cape Magique avant la Moufle du Titan." },
    { "Umhang vorab", "Erhalte den Magischen Umhang vor dem Titanenhandschuh." } } },
  { "dig_100", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Scavatore", "Guadagna almeno 100 rupie in una sola partita al gioco dello scavo." },
    { "Digger", "Earn at least 100 rupees in one round of the digging game." },
    { "Excavador", "Gana al menos 100 rupias en una partida del juego de excavar." },
    { "Creuseur", "Gagne au moins 100 rubis en une seule partie du jeu des fouilles." },
    { "Gr\xc3\xa4" "ber", "Verdiene mindestens 100 Rubine in einer einzigen Runde des Grabspiels." } } },
  { "archery", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Occhio di falco", "Fai centro con tutte le frecce al tiro a segno." },
    { "Hawkeye", "Hit with every arrow at the shooting gallery." },
    { "Ojo de halc\xc3\xb3n", "Acierta con todas las flechas en el tiro al blanco." },
    { "Oeil de lynx", "Touche la cible avec toutes tes fl\xc3\xa8" "ches au stand de tir." },
    { "Adlerauge", "Triff mit allen Pfeilen beim Bogenschie\xc3\x9f" "en." } } },
  { "flute_boy", 3, kAch_Bits, 0x3C9, 8, 0, NULL, {
    { "Riposo eterno", "Esaudisci l'ultimo desiderio del ragazzo dell'ocarina." },
    { "Eternal Rest", "Grant the flute boy's last wish." },
    { "Descanso eterno", "Cumple el \xc3\xbaltimo deseo del Ni\xc3\xb1o flautista." },
    { "Repos \xc3\xa9ternel", "Exauce le dernier souhait du Fl\xc3\xbbtiste." },
    { "Ewige Ruhe", "Erf\xc3\xbclle den letzten Wunsch des Fl\xc3\xb6tenjungen." } } },
  { "rock_rupees", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Tesoro della roccia", "Fai uscire le rupie dalla statua vicino alla Rocca Tartaruga." },
    { "Rock Treasure", "Make the statue near Turtle Rock release its rupees." },
    { "Tesoro de la roca", "Haz que la estatua cerca de la Roca de la Tortuga suelte sus rupias." },
    { "Tr\xc3\xa9sor du rocher", "Fais sortir les rubis de la statue pr\xc3\xa8s du Rocher de la Tortue." },
    { "Schatz des Felsens", "Bringe die Statue beim Schildkr\xc3\xb6ten-Felsen dazu, ihre Rubine herzugeben." } } },
  { "no_bottles", 3, kAch_NoBottlesEnd, 0, 0, 0, NULL, {
    { "Niente ampolle", "Sconfiggi Ganon senza aver mai preso un'Ampolla." },
    { "No Bottles", "Defeat Ganon without ever getting a bottle." },
    { "Sin botellas", "Derrota a Ganon sin haber conseguido nunca una botella." },
    { "Sans flacon", "Bats Ganon sans avoir jamais pris de Flacon." },
    { "Ohne Flaschen", "Besiege Ganon, ohne je eine Flasche genommen zu haben." } } },
  { "secret_room", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Stanza segreta", "Trova la stanza nascosta a cui non porta nessuna porta." },
    { "Secret Room", "Find the hidden room no door leads to." },
    { "Sala secreta", "Encuentra la sala oculta a la que no lleva ninguna puerta." },
    { "Salle secr\xc3\xa8te", "Trouve la salle cach\xc3\xa9" "e o\xc3\xb9 ne m\xc3\xa8ne aucune porte." },
    { "Geheimer Raum", "Finde den versteckten Raum, zu dem keine T\xc3\xbcr f\xc3\xbchrt." } } },
  { "gba_shop", 3, kAch_Range, 0x4F4, 1, 0xFF, "DarkWorldShopsGba", {
    { "Cliente di fiducia", "Mostra un'Ape d'oro al negoziante del Villaggio dei Reietti." },
    { "Trusted Customer", "Show a Good Bee to the shopkeeper in the Village of Outcasts." },
    { "Cliente de confianza", "Ense\xc3\xb1" "a una Abeja dorada al tendero de la Aldea de los Marginados." },
    { "Client de confiance", "Montre une Abeille d'or au marchand du village des Hors-La-Loi." },
    { "Stammkunde", "Zeige dem H\xc3\xa4ndler im Dorf der Verbannten eine Goldene Biene." } } },
  { "hurricane_spin", 3, kAch_Live, 0, 0, 0, "HurricaneSpin", {
    { "Giravolta Tornado", "Esegui la Giravolta Tornado." },
    { "Hurricane Spin", "Perform the Hurricane Spin." },
    { "Giro hurac\xc3\xa1n", "Haz el Giro hurac\xc3\xa1n." },
    { "Attaque cyclone", "Ex\xc3\xa9" "cute l'Attaque cyclone." },
    { "Hurrikan-Wirbel", "F\xc3\xbchre den Hurrikan-Wirbel aus." } } },
  { "fsa_boomerang", 3, kAch_Live, 0, 0, 0, "FsaItems", {
    { "Boomerang sospeso", "Colpisci un nemico col boomerang fermo a mezz'aria." },
    { "Hovering Boomerang", "Hit an enemy with the boomerang waiting in mid-air." },
    { "Bumer\xc3\xa1n suspendido", "Golpea a un enemigo con el bumer\xc3\xa1n detenido en el aire." },
    { "Boomerang suspendu", "Touche un ennemi avec le boomerang immobile en plein vol." },
    { "Schwebender Bumerang", "Triff einen Gegner mit dem in der Luft stehenden Bumerang." } } },
  { "fsa_arrow", 3, kAch_Live, 0, 0, 0, "FsaItems", {
    { "Freccia caricata", "Sconfiggi un nemico con una freccia caricata." },
    { "Charged Arrow", "Defeat an enemy with a charged arrow." },
    { "Flecha cargada", "Derrota a un enemigo con una flecha cargada." },
    { "Fl\xc3\xa8" "che charg\xc3\xa9" "e", "Bats un ennemi avec une fl\xc3\xa8" "che charg\xc3\xa9" "e." },
    { "Geladener Pfeil", "Besiege einen Gegner mit einem geladenen Pfeil." } } },
  { "fsa_stream", 3, kAch_Live, 0, 0, 0, "FsaItems", {
    { "Fiamma continua", "Sconfiggi 5 nemici con un solo getto della Bacchetta del Fuoco." },
    { "Endless Flame", "Defeat 5 enemies with a single stream of the Fire Rod." },
    { "Llama continua", "Derrota a 5 enemigos con un solo chorro del Cetro de fuego." },
    { "Flamme continue", "Bats 5 ennemis avec un seul jet de la Baguette de Feu." },
    { "Endlose Flamme", "Besiege 5 Gegner mit einem einzigen Strahl des Feuerstabs." } } },
  { "cucco_revenge", 3, kAch_Live, 0, 0, 0, NULL, {
    { "Vendetta pennuta", "Fatti sconfiggere dallo stormo di galline infuriate." },
    { "Feathered Revenge", "Be defeated by the flock of furious cuccos." },
    { "Venganza emplumada", "Deja que te derrote la bandada de cucos furiosos." },
    { "Vengeance \xc3\xa0 plumes", "Fais-toi battre par la nu\xc3\xa9" "e de poules furieuses." },
    { "Gefiederte Rache", "Lass Dich von der Schar w\xc3\xbctender H\xc3\xbchner besiegen." } } },
};

enum { kAchCount = sizeof(kAch) / sizeof(kAch[0]) };

static char g_date[kAchCount][20];  // "" = locked
static bool g_ready, g_silent_next, g_dirty;

static int Lang(void) {
  return HudIt_Active() ? 0 : HudEs_Active() ? 2 : HudFr_Active() ? 3 : HudDe_Active() ? 4 : 1;
}

static bool SaveValid(const uint8 *s) {
  return WORD(s[0x3E5]) == 0x55AA;
}

// The option an achievement needs: off, it is neither counted nor shown
static bool OptionOn(const char *r) {
  if (!r)
    return true;
  if (!strcmp(r, "GoldPotion"))
    return (g_config.features0 & kFeatures0_GoldPotion) != 0;
  if (!strcmp(r, "DarkWorldShopsGba"))
    return g_config.dark_world_shops_gba;
  if (!strcmp(r, "HurricaneSpin"))
    return g_config.hurricane_spin;
  if (!strcmp(r, "FsaItems"))
    return g_config.fsa_items;
  if (!strcmp(r, "FourSwordsPalace"))
    return g_config.four_swords_palace;
  return true;
}

static bool HasAllItems(const uint8 *s) {
  // bow with silver arrows .. moon pearl (0x340-0x357), with the best
  // version where there is more than one
  static const uint8 kMin[24] = {
    3, 2, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 3, 1, 1, 0, 1, 1, 1, 2, 2, 1, 1, 1,
  };
  for (int i = 0; i < 24; i++)
    if (s[0x340 + i] < kMin[i])
      return false;
  return s[0x359] == 4 && s[0x35A] == 3 && s[0x35B] == 2 &&
         s[0x35C] && s[0x35D] && s[0x35E] && s[0x35F] && s[0x37B] &&
         s[0x370] >= 7 && s[0x371] >= 7 && s[0x36C] >= 0xA0;
}

static bool Check(const Achievement *a, const uint8 *s) {
  switch (a->kind) {
  case kAch_Range: return s[a->off] >= a->a && s[a->off] <= a->b;
  case kAch_Bits: return (s[a->off] & a->a) == a->a;
  case kAch_WordGe: return WORD(s[a->off]) >= a->a;
  case kAch_AllBottles: return s[0x35C] && s[0x35D] && s[0x35E] && s[0x35F];
  case kAch_AnyBottleOwned: return s[0x35C] || s[0x35D] || s[0x35E] || s[0x35F];
  case kAch_AnyBottle:
    for (int i = 0; i < 4; i++)
      if (s[0x35C + i] == a->off)
        return true;
    return false;
  case kAch_EitherGe: return s[a->off] >= a->a || s[a->off + 1] >= a->a;
  case kAch_Chests:
    for (const AchBit *c = kChestSets[a->off]; c->off; c++)
      if (!(s[c->off] >> c->bit & 1))
        return false;
    return true;
  case kAch_Boss:
    return (s[a->off] & a->a) || (WORD(s[a->b * 2]) & 0x800);
  case kAch_Finished: return WORD(s[0x405]) != 0xFFFF;
  case kAch_NoBottlesEnd:
    return WORD(s[0x405]) != 0xFFFF && !(s[0x35C] | s[0x35D] | s[0x35E] | s[0x35F]);
  case kAch_AllItems: return HasAllItems(s);
  }
  return false;
}

static void WriteFile(void) {
  FILE *f = fopen(kAchFile, "wb");
  if (!f)
    return;
  fprintf(f, "; Zelda 3 achievements, written by the game and shown by the launcher\n");
  static const char *const kLang[5] = { "It", "En", "Es", "Fr", "De" };
  for (int i = 0; i < kAchCount; i++) {
    const Achievement *a = &kAch[i];
    fprintf(f, "\n[%s]\nGroup = %d\nUnlocked = %s\n", a->key, a->group, g_date[i]);
    if (a->requires)
      fprintf(f, "Requires = %s\n", a->requires);
    for (int l = 0; l < 5; l++)
      fprintf(f, "Name%s = %s\nText%s = %s\n", kLang[l], a->text[l][0], kLang[l], a->text[l][1]);
  }
  fclose(f);
  g_dirty = false;
}

static void ReadFile(void) {
  FILE *f = fopen(kAchFile, "rb");
  if (!f)
    return;
  char line[256];
  int cur = -1;
  while (fgets(line, sizeof(line), f)) {
    line[strcspn(line, "\r\n")] = 0;
    if (line[0] == '[') {
      char *e = strchr(line, ']');
      cur = -1;
      if (e) {
        *e = 0;
        for (int i = 0; i < kAchCount; i++)
          if (!strcmp(kAch[i].key, line + 1))
            cur = i;
      }
    } else if (cur >= 0 && !strncmp(line, "Unlocked", 8)) {
      const char *v = strchr(line, '=');
      if (v) {
        v++;
        while (*v == ' ')
          v++;
        snprintf(g_date[cur], sizeof(g_date[cur]), "%s", v);
      }
    }
  }
  fclose(f);
}

static void Unlock(int i, bool announce) {
  time_t t = time(NULL);
  strftime(g_date[i], sizeof(g_date[i]), "%Y-%m-%d %H:%M", localtime(&t));
  g_dirty = true;
  if (announce)
    HdMenu_ShowAchievement(kAch[i].text[Lang()][0]);
}

// An event seen while playing
static void Give(const char *key) {
  for (int i = 0; i < kAchCount; i++) {
    if (strcmp(kAch[i].key, key))
      continue;
    if (!g_date[i][0] && OptionOn(kAch[i].requires))
      Unlock(i, true);
    return;
  }
}

// Unlocks what the save data s has
static void Scan(const uint8 *s, bool announce) {
  for (int i = 0; i < kAchCount; i++)
    if (!g_date[i][0] && kAch[i].kind != kAch_Live &&
        OptionOn(kAch[i].requires) && Check(&kAch[i], s))
      Unlock(i, announce);
}

// ---- events while playing

// RAM of the previous frame: the first 0x2000 bytes and the save data
static uint8 g_prev[0x2000], g_prev_save[0x500];
static bool g_have_prev;

#define CUR8(a) (g_ram[a])
#define PRV8(a) (g_prev[a])
#define CUR16(a) WORD(g_ram[a])
#define PRV16(a) WORD(g_prev[a])
#define SAV8(o) (g_ram[0xF000 + (o)])
#define PSAV8(o) (g_prev_save[o])
#define SAV16(o) WORD(g_ram[0xF000 + (o)])
#define PSAV16(o) WORD(g_prev_save[o])

// sprite tables (16 slots)
enum {
  kSprAi = 0xD80, kSprB = 0xDA0, kSprC = 0xDB0, kSprState = 0xDD0,
  kSprType = 0xE20, kSprHeadDir = 0xEB0,
};

// Weapons: the damage class of the game (Sprite_Func15: 0 boomerang,
// 1 Cane of Somaria, 6 arrow, 8 bomb, 9 silver arrow, 11 Fire Rod, 12 Ice
// Rod...), kAchW_Sword, kAchW_Hammer or these
enum { kAchW_Bee = 0x42, kAchW_None = 0xFF };

// lethal: dmg reaches the health left; charged: a charged arrow; hover: the
// boomerang waiting in mid-air; stream: during the Fire Rod stream (FsaItems)
typedef struct AchHit { uint8 k, type, weapon, dmg, ai, c; bool lethal, charged, hover, stream; } AchHit;
static AchHit g_hits[16];
static int g_nhits;
static uint8 g_weapon = kAchW_None;
static bool g_bee_hit;

void HdAch_Weapon(int w) {
  g_weapon = g_bee_hit ? kAchW_Bee : (uint8)w;
}

void HdAch_BeeHit(bool on) {
  g_bee_hit = on;
}

void HdAch_Damage(int k, int dmg) {
  if (g_nhits < 16 && dmg > 0) {
    AchHit *h = &g_hits[g_nhits++];
    h->k = k, h->type = CUR8(kSprType + k), h->weapon = g_weapon, h->dmg = dmg;
    h->ai = CUR8(kSprAi + k), h->c = CUR8(kSprC + k);
    uint8 hp = g_ram[0xE50 + k];
    h->lethal = dmg < 249 && hp && dmg >= hp;
    // byte_7E0FB6: the ancilla that hits (Ancilla_CheckSpriteCollision_Single)
    h->charged = (g_weapon == 6 || g_weapon == 9) && Arrow_IsCharged(g_ram[0xFB6]);
    h->hover = g_weapon == 0 && Boomerang_Hovering();
    h->stream = g_weapon == 11 && Link_FireStreamOn();
  }
  g_weapon = kAchW_None;
}

static bool MsgClosed(uint16 id) {
  return PRV8(0x1CD8) && !CUR8(0x1CD8) && CUR16(0x1CF0) == id;
}

static bool Outdoors(bool dark, uint16 area) {
  return !CUR8(0x1B) && (CUR8(0xFFF) != 0) == dark && CUR16(0x8A) == area;
}

static bool Indoors(uint16 room) {
  return CUR8(0x1B) && CUR16(0xA0) == room;
}

static bool HurtThisFrame(void) {
  return SAV8(0x36D) < PSAV8(0x36D);
}

// Magic Cape on or a Cane of Byrna spark around Link
static bool Protected(void) {
  if (CUR8(0x55))
    return true;
  for (int i = 0; i < kAncilla_Slots; i++)
    if (ancilla_type[i] == 0x31)
      return true;
  return false;
}

static bool TypeIn(uint8 t, uint8 lo, uint8 hi) {
  return t >= lo && t <= hi;
}

// A sprite of type lo..hi alive this frame (cur) or the previous one
static bool AnyAlive(uint8 lo, uint8 hi, bool cur) {
  const uint8 *m = cur ? g_ram : g_prev;
  for (int k = 0; k < 16; k++)
    if (m[kSprState + k] == 9 && TypeIn(m[kSprType + k], lo, hi))
      return true;
  return false;
}

// The boss fights: armed when Link comes into the room, over when the boss
// dies (the heart container appears, SpriteExplode_SpawnEA)
typedef struct BossInfo {
  uint16 room;
  uint8 lo, hi;  // sprite types of the boss
  const char *story, *nohit;
} BossInfo;

static const BossInfo kBosses[] = {
  { 0xC8, 0x53, 0x53, "pendant_courage", "nohit_armos" },
  { 0x33, 0x54, 0x54, "pendant_power", "nohit_lanmolas" },
  { 0x07, 0x09, 0x09, "pendant_wisdom", "nohit_moldorm" },
  { 0x20, 0x7A, 0x7A, "agahnim", "nohit_agahnim" },
  { 0x5A, 0x92, 0x92, "crystal_pod", "nohit_helmasaur" },
  { 0x06, 0x8C, 0x8D, "crystal_swamp", "nohit_arrghus" },
  { 0x29, 0x88, 0x88, "crystal_skull", "nohit_mothula" },
  { 0xAC, 0xCE, 0xCE, "crystal_thieves", "nohit_blind" },
  { 0xDE, 0xA2, 0xA3, "crystal_ice", "nohit_kholdstare" },
  { 0x90, 0xBD, 0xBE, "crystal_mire", "nohit_vitreous" },
  { 0xA4, 0xCB, 0xCD, "crystal_turtle", "nohit_trinexx" },
  { 0x0D, 0x7A, 0x7A, "agahnim2", NULL },
  { 0x8A, 0x58, 0x58, "fs_final", "fs_nohit_links" },  // the four Links of the palace
};

static struct {
  int idx;  // kBosses, -1 = none
  bool seen, hurt, prot, fail, used;
  uint8 last_weapon;
  int t, t_seen, t_dead;
} g_boss = { -1 };

static struct {
  bool on, fail;
} g_tiles, g_gt;

static struct {
  bool on, hurt, prot;
  uint8 last_weapon;
} g_ganon;

static bool g_granny, g_dig, g_stream_was;
static int g_stream_kills;
static uint16 g_dig_start;
static uint8 g_trap_rooms;
static int g_spent_timer;

static void ResetTrackers(void) {
  g_boss.idx = -1;
  g_tiles.on = g_gt.on = g_ganon.on = false;
  g_granny = g_dig = g_stream_was = false;
  g_stream_kills = 0;
  g_trap_rooms = 0;
}

// The challenge of the boss fight: a damaging hit h breaks the rule?
static bool BreaksRule(uint16 room, const AchHit *h) {
  switch (room) {
  case 0x33: return h->type == 0x54 && h->weapon != 6 && h->weapon != 9;
  case 0x5A:  // the mask with the Hammer, then Silver Arrows
    if (h->type != 0x92)
      return false;
    return h->c < 3 ? h->weapon != kAchW_Hammer : h->weapon != 9;
  case 0x06: return h->type == 0x8C && h->ai >= 3 && h->weapon != 12;
  case 0xAC: return h->type == 0xCE && h->weapon != 1;
  case 0xDE: return TypeIn(h->type, 0xA2, 0xA3) && h->weapon != 11;
  case 0x90:
    return (h->type == 0xBE && h->weapon != 8) ||
           (h->type == 0xBD && h->weapon != 6 && h->weapon != 9);
  case 0xA4:
    return (h->type == 0xCC && h->weapon != 12) || (h->type == 0xCD && h->weapon != 11) ||
           (h->type == 0xCB && h->weapon != kAchW_Hammer);
  }
  return false;
}

static int CountAlive(uint8 type) {
  int n = 0;
  for (int k = 0; k < 16; k++)
    n += CUR8(kSprState + k) == 9 && CUR8(kSprType + k) == type;
  return n;
}

static void BossDefeated(void) {
  const BossInfo *b = &kBosses[g_boss.idx];
  Give(b->story);
  if (b->nohit && !g_boss.hurt && !g_boss.prot)
    Give(b->nohit);
  bool ok = !g_boss.fail;
  switch (b->room) {
  case 0xC8: if (ok && g_boss.used) Give("armos_boomerang"); break;
  case 0x33: if (ok) Give("lanmolas_arrows"); break;
  case 0x07:
    if (g_boss.t_dead >= 0 && g_boss.t_dead - g_boss.t_seen <= 20 * 60 && SAV8(0x359) == 1 && !SAV8(0x34B))
      Give("moldorm_fast");
    break;
  case 0x20: if (ok) Give("agahnim_nosword"); break;
  case 0x5A: if (ok) Give("helmasaur_hammer"); break;
  case 0x06: if (ok) Give("arrghus_ice"); break;
  case 0x29: if (g_boss.last_weapon == kAchW_Bee && !g_boss.prot) Give("mothula_bees"); break;
  case 0xAC: if (ok) Give("blind_somaria"); break;
  case 0xDE: if (ok) Give("kholdstare_fire"); break;
  case 0x90: if (ok) Give("vitreous_bombs"); break;
  case 0xA4: if (ok) Give("trinexx_elements"); break;
  case 0x0D:
    if (ok) Give("agahnim2_nosword");
    if (g_gt.on && !g_gt.fail)
      Give("gt_swordless");
    g_gt.on = false;
    break;
  }
  g_boss.idx = -1;
}

static void BossFrame(void) {
  uint16 room = CUR16(0xA0);
  bool indoors = CUR8(0x1B) != 0;
  if (g_boss.idx >= 0) {
    const BossInfo *b = &kBosses[g_boss.idx];
    // Agahnim in the castle: he dies and Link leaves the room in one frame
    if (b->room == 0x20 && PSAV8(0x3C5) < 3 && SAV8(0x3C5) >= 3) {
      BossDefeated();
      return;
    }
    if (!indoors || room != b->room || CUR8(0x10) == 0x12) {
      g_boss.idx = -1;
    } else {
      g_boss.t++;
      if (!g_boss.seen && AnyAlive(b->lo, b->hi, true))
        g_boss.seen = true, g_boss.t_seen = g_boss.t;
      g_boss.hurt |= HurtThisFrame();
      g_boss.prot |= Protected();
      for (int i = 0; i < g_nhits; i++) {
        const AchHit *h = &g_hits[i];
        if (!TypeIn(h->type, b->lo, b->hi))
          continue;
        g_boss.last_weapon = h->weapon;
        if (b->room == 0xC8) {
          // only the last knight, the red one, counts
          if (CountAlive(0x53) <= 1) {
            if (h->weapon != 0)
              g_boss.fail = true;
            else
              g_boss.used = true;
          }
        } else if (BreaksRule(b->room, h)) {
          g_boss.fail = true;
        }
      }
      // no sword in Agahnim's fights (B swings it), no Bug-Catching Net in
      // the second one
      if ((b->room == 0x20 || b->room == 0x0D) && g_boss.seen && !CUR8(0x1CD8) &&
          (CUR8(0xF4) & 0x80))
        g_boss.fail = true;
      if (b->room == 0x0D && CUR8(0x303) == 7 && CUR8(0x300))
        g_boss.fail = true;
      if (b->room == 0x07 && g_boss.t_dead < 0) {
        for (int k = 0; k < 16; k++)
          if (CUR8(kSprType + k) == 0x09 && PRV8(kSprState + k) == 9 && CUR8(kSprState + k) != 9)
            g_boss.t_dead = g_boss.t;
      }
      bool dead = false;
      if (b->room == 0x0D) {
        dead = !(PRV16(0x402) & 0x8000) && (CUR16(0x402) & 0x8000);
      } else if (b->room == 0x8A) {
        // the last Link copy beaten turns into the swords of the end (ai
        // state 16, kCpFinale in hd_fspalace.c)
        for (int k = 0; k < 16; k++)
          if (CUR8(kSprType + k) == 0x58 && CUR8(kSprState + k) && CUR8(kSprAi + k) == 16 &&
              !(PRV8(kSprType + k) == 0x58 && PRV8(kSprState + k) && PRV8(kSprAi + k) == 16))
            dead = true;
      } else if (g_boss.seen) {
        for (int k = 0; k < 16; k++)
          if (CUR8(kSprType + k) == 0xEA && CUR8(kSprState + k) &&
              !(PRV8(kSprType + k) == 0xEA && PRV8(kSprState + k)))
            dead = true;
      }
      if (dead)
        BossDefeated();
      return;
    }
  }
  // Link comes into a boss room
  if (indoors && (PRV16(0xA0) != room || !PRV8(0x1B))) {
    for (int i = 0; i < (int)(sizeof(kBosses) / sizeof(kBosses[0])); i++) {
      if (kBosses[i].room != room)
        continue;
      memset(&g_boss, 0, sizeof(g_boss));
      g_boss.idx = i;
      g_boss.last_weapon = kAchW_None;
      g_boss.t_dead = -1;
    }
  }
}

// Ganon: from when he appears to his death
static void GanonFrame(void) {
  bool now = AnyAlive(0xD6, 0xD7, true);
  if (!g_ganon.on) {
    if (now && !AnyAlive(0xD6, 0xD7, false)) {
      memset(&g_ganon, 0, sizeof(g_ganon));
      g_ganon.on = true;
      g_ganon.last_weapon = kAchW_None;
    }
  }
  bool died = false;
  for (int k = 0; k < 16; k++)
    if (TypeIn(CUR8(kSprType + k), 0xD6, 0xD7) && PRV8(kSprState + k) == 9 &&
        CUR8(kSprState + k) != 9 && CUR8(kSprState + k) != 0)
      died = true;
  for (int i = 0; i < g_nhits; i++)
    if (TypeIn(g_hits[i].type, 0xD6, 0xD7))
      g_ganon.last_weapon = g_hits[i].weapon;
  if (g_ganon.on) {
    g_ganon.hurt |= HurtThisFrame();
    g_ganon.prot |= Protected();
    if (CUR8(0x10) == 0x12)
      g_ganon.on = false;
  }
  if (died) {
    Give("ganon");
    if (g_ganon.on && !g_ganon.hurt && !g_ganon.prot)
      Give("nohit_ganon");
    if (g_ganon.last_weapon == 9 && !(SAV8(0x35C) | SAV8(0x35D) | SAV8(0x35E) | SAV8(0x35F)))
      Give("no_bottles");
    g_ganon.on = false;
  }
}

// The room of the flying tiles (overlord 0x14 throws 22 of them);
// is_standing_in_doorway (0x6C) tells when Link stands in a door
static void TilesFrame(void) {
  bool overlord = false, tiles = false;
  for (int i = 0; i < 8; i++)
    overlord |= CUR8(0xB00 + i) == 0x14;
  for (int k = 0; k < 16; k++)
    tiles |= CUR8(kSprType + k) == 0x94 && CUR8(kSprState + k) != 0;
  if (!g_tiles.on) {
    bool before = false;
    for (int i = 0; i < 8; i++)
      before |= PRV8(0xB00 + i) == 0x14;
    if (overlord && !before && CUR8(0x1B))
      g_tiles.on = true, g_tiles.fail = false;
    return;
  }
  if (PRV16(0xA0) != CUR16(0xA0) || !CUR8(0x1B) || CUR8(0x10) == 0x12) {
    g_tiles.on = false;
    return;
  }
  // hurt, Magic Cape or Cane of Byrna, or sheltered in a doorway
  g_tiles.fail |= HurtThisFrame() || Protected() || CUR8(0x6C);
  if (!overlord && !tiles) {
    if (!g_tiles.fail)
      Give("tiles_dodge");
    g_tiles.on = false;
  }
}

// Ganon's Tower without the sword (left with the smiths), in one go
static void GanonsTowerFrame(void) {
  if (!g_gt.on) {
    if (PRV16(0x40C) != 26 && CUR16(0x40C) == 26 && SAV8(0x359) == 0xFF)
      g_gt.on = true, g_gt.fail = false;
    return;
  }
  if (CUR16(0x40C) != 26 || CUR8(0x10) == 0x12 || SAV8(0x359) != 0xFF)
    g_gt.on = false;
}

static void Events(void) {
  BossFrame();
  GanonFrame();
  TilesFrame();
  GanonsTowerFrame();

  // a red rupee from a hoarder: the seventh rupee it drops (head_dir 6 -> 7)
  for (int k = 0; k < 16; k++) {
    uint8 t = CUR8(kSprType + k);
    if ((t == 0x17 || t == 0x3E) && PRV8(kSprHeadDir + k) == 6 && CUR8(kSprHeadDir + k) == 7)
      Give("hoarder_red");
    if (t == 0x0B && PRV8(kSprB + k) < 35 && CUR8(kSprB + k) >= 35)
      Give("cucco_frenzy");
    if (t == 0x33 && Indoors(0x101) && PRV8(kSprState + k) == 9 && !CUR8(kSprState + k))
      Give("portrait_rupees");
  }

  // messages of the game (number of the dialogue that closes)
  if (MsgClosed(264) && Outdoors(false, 0x3A)) Give("mute_man");
  if (MsgClosed(372) && !CUR8(0x1B) && !CUR8(0xFFF)) Give("grass_thief");
  if (MsgClosed(374) && !CUR8(0x1B) && !CUR8(0xFFF)) Give("secret_tip");
  if (MsgClosed(214)) Give("fish_trade");
  if (MsgClosed(213)) Give("bee_sale");
  if (MsgClosed(381)) Give("talking_hen");
  if (MsgClosed(166)) Give("running_man");
  if (MsgClosed(228) && Indoors(0x121)) Give("told_off");
  if (MsgClosed(289) && CUR8(0xFFF)) Give("kiki_mirror");
  if (MsgClosed(412) && FsPalace_LinkInside()) Give("fs_guardian");  // the guardian lets Link in
  // the maiden of Thieves' Town stops in three rooms
  if (CUR16(0x40C) != 22) {
    g_trap_rooms = 0;
  } else if (PRV8(0x1CD8) && !CUR8(0x1CD8) && CUR16(0x1CF0) >= 290 && CUR16(0x1CF0) <= 292) {
    uint16 r = CUR16(0xA0);
    g_trap_rooms |= (r == 0x45) | (r == 0xAB) << 1 | (r == 0xDB) << 2;
    if (g_trap_rooms == 7)
      Give("trap_maiden");
  }

  // the old woman of Kakariko turned into a fairy (Magic Powder), bottled
  if (!Outdoors(false, 0x18)) {
    g_granny = false;
  } else {
    for (int k = 0; k < 16; k++)
      if (PRV8(kSprType + k) == 0x2A && CUR8(kSprType + k) == 0xE3)
        g_granny = true;
    for (int i = 0; i < 4; i++)
      if (g_granny && PSAV8(0x35C + i) == 2 && SAV8(0x35C + i) == 6)
        Give("granny_fairy");
  }

  // 300 rupees from a chest of the Lost Woods game
  if (Indoors(0x100) && !PRV8(0x2E9) && CUR8(0x2E9) && CUR8(0x2D8) == 0x46)
    Give("woods_jackpot");
  // the shield upgraded without paying: no rupees went in the last 2 s
  if (SAV16(0x360) < PSAV16(0x360))
    g_spent_timer = 120;
  else if (g_spent_timer)
    g_spent_timer--;
  if (PSAV8(0x35A) == 1 && SAV8(0x35A) == 2 && !g_spent_timer)
    Give("shield_upgrade");
  // a free green potion in the rooms of the potion shop
  if (CUR8(0x1B) && (CUR16(0xA0) == 0x114 || CUR16(0xA0) == 0x116))
    for (int i = 0; i < 4; i++)
      if ((PSAV8(0x35C + i) == 0 || PSAV8(0x35C + i) == 2) && SAV8(0x35C + i) == 4)
        Give("free_medicine");
  // the rupees in the statues (they fall when num_sprites_killed is reset)
  if (PRV8(0xCFB) && !CUR8(0xCFB) && PRV8(0xCF8) == 0x22) {
    if (Outdoors(true, 0x5B) && CUR8(0x21) == 8 && CUR8(0x23) == 7)
      Give("statue_rupees");
    if (Outdoors(true, 0x47) && CUR8(0x21) == 1 && CUR8(0x23) == 15)
      Give("rock_rupees");
  }
  if (!PSAV8(0x352) && SAV8(0x352) && SAV8(0x354) != 2)
    Give("early_cape");
  // the digging game: 100 rupees in one round
  if (!Outdoors(true, 0x68)) {
    g_dig = false;
  } else {
    if (PRV8(0x4B4) == 0xFF && CUR8(0x4B4) != 0xFF)
      g_dig = true, g_dig_start = SAV16(0x360);
    if (g_dig && SAV16(0x360) >= g_dig_start + 100)
      Give("dig_100");
  }
  if (Indoors(0x111) && PRV8(0xB88) == 4 && CUR8(0xB88) == 5)
    Give("archery");
  // the room no door leads to (Overworld_GetPitDestination, entrance 130)
  if (CUR8(0x1B) && CUR8(0x10) == 7 && CUR8(0x10E) == 130)
    Give("secret_room");
  if (g_hurricane_spin & 1)
    Give("hurricane_spin");

  // Items as in FSA: the boomerang in mid-air, the charged arrow, five
  // enemies defeated by one stream of the Fire Rod
  bool stream = Link_FireStreamOn();
  if (stream && !g_stream_was)
    g_stream_kills = 0;  // a new stream
  g_stream_was = stream;
  for (int i = 0; i < g_nhits; i++) {
    const AchHit *h = &g_hits[i];
    if (h->hover)
      Give("fsa_boomerang");
    if (h->charged && h->lethal)
      Give("fsa_arrow");
    if (h->stream && h->lethal && ++g_stream_kills >= 5)
      Give("fsa_stream");
  }

  // Link defeated while the cuccos take their revenge (Cucco_SummonAvenger)
  if (PRV8(0x10) != 0x12 && CUR8(0x10) == 0x12) {
    for (int k = 0; k < 16; k++)
      if (PRV8(kSprType + k) == 0x0B && PRV8(kSprState + k) == 9 && PRV8(kSprC + k))
        Give("cucco_revenge");
  }
}

void HdAch_Init(void) {
  if (!g_config.achievements)
    return;  // off: nothing checked, shown or written
  ReadFile();
  for (int k = 0; k < 3; k++) {
    const uint8 *s = g_zenv.sram + 0x500 * k;
    if (SaveValid(s))
      Scan(s, false);
  }
  // always written: the launcher shows the list also before any unlock
  WriteFile();
  g_ready = true;
}

void HdAch_SetOn(bool on) {
  g_config.achievements = on;
  if (!on) {
    g_ready = false;  // nothing checked or written until turned on again
    return;
  }
  // as at the start; what the game being played already has unlocks
  // without notices (it was done while they were off)
  g_have_prev = false;
  g_silent_next = true;
  if (!g_ready)
    HdAch_Init();
}

int HdAch_Count(void) {
  return kAchCount;
}

bool HdAch_Get(int i, int *group, const char **name, const char **text, const char **date) {
  if (i < 0 || i >= kAchCount || !OptionOn(kAch[i].requires))
    return false;
  const Achievement *a = &kAch[i];
  *group = a->group;
  *name = a->text[Lang()][0];
  *text = a->text[Lang()][1];
  *date = g_date[i];
  return true;
}

void HdAch_LoadedState(void) {
  g_silent_next = true;
  // a quick save brings its own SRAM: its game files, chosen later on the
  // file select, must not announce what they already had
  if (g_ready) {
    for (int k = 0; k < 3; k++) {
      const uint8 *s = g_zenv.sram + 0x500 * k;
      if (SaveValid(s))
        Scan(s, false);
    }
  }
}

void HdAch_Frame(void) {
  if (!g_ready)
    return;
  const uint8 *s = g_ram + 0xF000;
  if (!HdFx_GameLoaded() || !SaveValid(s)) {
    g_have_prev = false;
    ResetTrackers();
  } else {
    bool silent = g_silent_next;
    g_silent_next = false;
    Scan(s, !silent);
    uint8 step = frame_counter - g_prev[0x1A];
    if (!g_have_prev || silent || step > 1)
      ResetTrackers();  // a quick save loaded, rewind...: nothing to compare
    else if (step == 1)
      Events();
    memcpy(g_prev, g_ram, sizeof(g_prev));
    memcpy(g_prev_save, s, sizeof(g_prev_save));
    g_have_prev = true;
  }
  g_nhits = 0;
  g_weapon = kAchW_None;
  if (g_dirty)
    WriteFile();
}
