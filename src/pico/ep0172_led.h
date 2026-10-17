//
// The EP-0172's RGB LED (a WS2812 on GP12) as game feedback.
//
// SPDX-License-Identifier: GPL-2.0-or-later
//

#ifndef _EP0172_LED_H
#define _EP0172_LED_H

// Claim a PIO state machine and set the LED up. Call once, at startup.
void ep0172_led_init(void);

// Look at the local player and update the LED. Cheap, and it skips the write if
// nothing changed. Call once per tic, or a few times a frame.
void ep0172_led_update(void);

#endif
