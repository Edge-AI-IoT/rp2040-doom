//
// Copyright(C) 1993-1996 Id Software, Inc.
// Copyright(C) 2005-2014 Simon Howard
// Copyright(C) 2008 David Flater
// Copyright(C) 2021-2022 Graham Sanderson
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// DESCRIPTION:
//	System interface for sound.

#ifndef __I_PICO_SOUND__
#define __I_PICO_SOUND__

#include "pico.h"
typedef struct audio_buffer audio_buffer_t;

#if USE_EMU8950_OPL
#define PICO_SOUND_SAMPLE_FREQ 49716
#else
#define PICO_SOUND_SAMPLE_FREQ 44100
#endif

#ifndef NUM_SOUND_CHANNELS
// this is the defaul tin game not 16
#define NUM_SOUND_CHANNELS 8
#endif

// How sound is produced on the EP-0172:
//   0 = none at all
//   1 = Doom's PC speaker effects on the GP13 buzzer (default). One tone at a
//       time, which is all a passive buzzer can do, so no music.
//   2 = sampled audio (effects and optionally OPL music) through the PWM
//       output. Needs the RC filter on the output pin and a real speaker,
//       because a buzzer cannot reproduce it.
#ifndef PICODOOM_SOUND
#define PICODOOM_SOUND 0   // silent by default; see the note in i_sound.c
#endif

void I_PicoSoundSetMusicGenerator(void (*generator)(audio_buffer_t *buffer));
bool I_PicoSoundIsInitialized(void);
void I_PicoSoundFade(bool in);
bool I_PicoSoundFading(void);
#endif
