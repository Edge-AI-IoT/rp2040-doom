//
// PC speaker sound effects on the EP-0172's buzzer (GP13).
//
// SPDX-License-Identifier: GPL-2.0-or-later
//

#ifndef _I_PCSPEAKER_H
#define _I_PCSPEAKER_H

#include <stdbool.h>

void pcspeaker_init(void);
// Play the effect with this Doom sound name (e.g. "pistol"), replacing whatever
// is playing. Volume is Doom's 0..127 sound effects volume.
void pcspeaker_start(const char *name, int volume);
void pcspeaker_stop(void);
bool pcspeaker_playing(void);
void pcspeaker_set_volume(int volume);

#endif
