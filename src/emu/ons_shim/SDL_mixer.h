#ifndef ONS_SHIM_SDL_MIXER_H
#define ONS_SHIM_SDL_MIXER_H

#include "SDL.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SDL_MIXER_MAJOR_VERSION 1
#define SDL_MIXER_MINOR_VERSION 2
#define SDL_MIXER_PATCHLEVEL 12

#define MIX_MAX_VOLUME 128
#define MIX_CHANNELS 8
#define MIX_DEFAULT_FREQUENCY 22050
#define MIX_DEFAULT_FORMAT AUDIO_S16SYS
#define MIX_DEFAULT_CHANNELS 2

typedef struct Mix_Chunk Mix_Chunk;
typedef struct Mix_Music Mix_Music;

int Mix_OpenAudio(int frequency, Uint16 format, int channels, int chunksize);
void Mix_CloseAudio(void);
int Mix_QuerySpec(int *frequency, Uint16 *format, int *channels);
int Mix_AllocateChannels(int numchans);
void Mix_ChannelFinished(void (*channel_finished)(int channel));
void Mix_HookMusic(void (*mix_func)(void *udata, Uint8 *stream, int len), void *arg);
void Mix_HookMusicFinished(void (*music_finished)(void));
int Mix_PlayChannel(int channel, Mix_Chunk *chunk, int loops);
void Mix_Pause(int channel);
int Mix_Volume(int channel, int volume);
Mix_Chunk *Mix_LoadWAV_RW(SDL_RWops *src, int freesrc);
void Mix_FreeChunk(Mix_Chunk *chunk);
Mix_Music *Mix_LoadMUS(const char *file);
Mix_Music *Mix_LoadMUS_RW(SDL_RWops *rw);
void Mix_FreeMusic(Mix_Music *music);
int Mix_PlayMusic(Mix_Music *music, int loops);
int Mix_PlayingMusic(void);
int Mix_PauseMusic(void);
int Mix_ResumeMusic(void);
int Mix_HaltMusic(void);
int Mix_VolumeMusic(int volume);
int Mix_SetMusicPosition(double position);
int Mix_SetMusicCMD(const char *command);

#ifdef __cplusplus
}
#endif

#endif
