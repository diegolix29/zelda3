#pragma once


bool Intro_CheckCksum(const uint8 *s);
uint16 *SelectFile_Func1();
void SelectFile_Func5_DrawOams(int k);
void SelectFile_Func6_DrawOams2(int k);
void SelectFile_Func17(int k);
void SelectFile_Func16();
void Module_NamePlayer_1();
void Module_NamePlayer_2();
void Intro_FixCksum(uint8 *s);
void LoadFileSelectGraphics();
void Intro_ValidateSram();
void Module01_FileSelect();
void Module_SelectFile_0();
void FileSelect_ReInitSaveFlagsAndEraseTriforce();
void FileSelect_EraseTriforce();
void Module_EraseFile_1();
void FileSelect_TriggerStripesAndAdvance();
void FileSelect_TriggerNameStripesAndAdvance();
void FileSelect_Main();
void Module02_CopyFile();
void Module_CopyFile_2();
void CopyFile_ChooseSelection();
void CopyFile_ChooseTarget();
void CopyFile_ConfirmSelection();
void FilePicker_DeleteHeaderStripe();
void CopyFile_SelectionAndBlinker();
void ReturnToFileSelect();
void CopyFile_TargetSelectionAndBlink();
void CopyFile_HandleConfirmation();
void Module03_KILLFile();
void KILLFile_SetUp();
void KILLFile_HandleSelection();
void KILLFile_HandleConfirmation();
void KILLFile_ChooseTarget();
void FileSelect_DrawFairy(uint8 x, uint8 y);
void Module04_NameFile();
void NameFile_EraseSave();
void NameFile_DoTheNaming();
void NameFile_CheckForScrollInputX();
void NameFile_CheckForScrollInputY();
void NameFile_DrawSelectedCharacter(int k, uint16 chr);
// Typing Link's name on the keyboard: only with a pad connected, otherwise
// the keyboard keeps working as the pad
enum { kNameKey_Back = 1, kNameKey_Delete, kNameKey_Left, kNameKey_Right, kNameKey_Enter };
bool NameFile_TypingActive(void);
bool NameFile_TypeChar(int c);
void NameFile_TypeKey(int key);
// The accented letters of the French and German naming screens, stored in
// the name as tiles past the font (drawn by screens_it.c while the PPU draws):
// a, u, i circumflex, e acute, grave, circumflex, a, o, u diaeresis, a, u
// grave, c cedilla, o circumflex and the capital I with serifs of those
// versions (shown in every language, plain I in the dialogues)
enum { kNameAccentTop = 0x1e0, kNameAccentBottom = 0x1f0, kNameAccentCount = 14 };
bool NameFile_OfficialLayout(void);
uint8 NameFile_DialogueChar(uint16 chr);
const uint8 *NameFile_KeysFrDe(void);
