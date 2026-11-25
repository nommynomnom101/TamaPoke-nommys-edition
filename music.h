// Generated original geometric preview assets; MIT.
#pragma once
#include <stdint.h>
struct MusicNote { uint16_t freq; uint8_t duty; uint8_t vol; int8_t envDir; uint8_t envPeriod; uint16_t ms; };
struct MusicTrack { const MusicNote *ch1; uint16_t n1; const MusicNote *ch2; uint16_t n2; const char *name; };
#define MUSIC_TRACKS 4
static const MusicNote PREVIEW_TONE_0[] = {{ 1200,2,6,-1,2,180 },{0,2,0,0,0,220}};
static const MusicNote PREVIEW_TONE_1[] = {{ 1270,2,6,-1,2,180 },{0,2,0,0,0,220}};
static const MusicNote PREVIEW_TONE_2[] = {{ 1340,2,6,-1,2,180 },{0,2,0,0,0,220}};
static const MusicNote PREVIEW_TONE_3[] = {{ 1410,2,6,-1,2,180 },{0,2,0,0,0,220}};
static const MusicTrack MUSIC_TBL[4] = {{PREVIEW_TONE_0,2,PREVIEW_TONE_0,2,"preview-tone-1"},{PREVIEW_TONE_1,2,PREVIEW_TONE_1,2,"preview-tone-2"},{PREVIEW_TONE_2,2,PREVIEW_TONE_2,2,"preview-tone-3"},{PREVIEW_TONE_3,2,PREVIEW_TONE_3,2,"preview-tone-4"}};
