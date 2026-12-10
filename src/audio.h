#ifndef ZELDA3_AUDIO_H_
#define ZELDA3_AUDIO_H_

#include "types.h"

// Things for msu
bool ZeldaIsPlayingMusicTrack(uint8 track);
bool ZeldaIsPlayingMusicTrackWithBug(uint8 track);
void ZeldaPlayMsuAudioTrack(uint8 track);
bool ZeldaMsuHasTrack(uint8 track);
bool ZeldaMsuHasTrackFile(uint8 track);
int ZeldaMsuTrackPosMs(uint8 track);
void ZeldaMsuSetStart(uint8 track, uint32 ms);
void ZeldaSpcSkipFrames(int n);
bool ZeldaIsMusicPlaying();

void ZeldaEnableMsu(uint8 enable);
// From the options menu, at once: MSU on/off or another version (kMsuEnabled_*)
void ZeldaMsuSwitch(uint8 enable);

void ZeldaRenderAudio(int16 *audio_buffer, int samples, int channels);
void ZeldaDiscardUnusedAudioFrames();
void ZeldaRestoreMusicAfterLoad_Locked(bool is_reset);
void ZeldaSaveMusicStateToRam_Locked();
void ZeldaPushApuState();

// Music as in A Link Between Worlds (AlbwMusic): points the song list of the
// loaded bank at the longer songs or back at the original ones
void Audio_ApplyAlbwMusic(void);
void Audio_ApplyAlbwMusic_Locked(void);

#endif  // ZELDA3_AUDIO_H_
