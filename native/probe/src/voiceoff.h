// SPDX-License-Identifier: AGPL-3.0-or-later
// The player's voice switch in the game, between the Voice page and the voice worker: off counts at once (within
// 10 ms), and as long as the settings file does not say so itself (a save that fails), until it is switched on again. Kept in online/voicedev.c.
#ifndef MKWMP_VOICEOFF_H
#define MKWMP_VOICEOFF_H
void voice_player_off(int off);
void voice_player_off_saved(void);   // the file says it now
int voice_player_is_off(void);
unsigned voice_player_serial(void);  // changes with every use of the switch: read the settings again
#endif
