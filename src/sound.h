/* Insert Coin - Switch Edition: sound (ui/sound.py), synthesized here: no
 * audio files, nothing borrowed from any game. One switch, SETUP › SOUND.
 *
 *   fanfare    the title's PRESS A: a chiptune treasure fanfare, two square
 *              voices and a triangle bass with noise hats
 *   secret     the title's secret code: a climbing arpeggio with an echo
 *   ui_move    one short boop for moving, A and B in the app's menus (the
 *              signer's screens, the title and the game stay quiet)
 *   game_shot, game_boom, game_hit   COIN INVADERS
 *
 * The Switch plays them through audout, mixed on a thread of their own;
 * the simulator prints "SND name" for the tests. */
#ifndef IC_SOUND_H
#define IC_SOUND_H
#include <stdint.h>
#include <stddef.h>

#define SOUND_RATE 48000

void sound_init(void);                 /* make every sound now */
void sound_play(const char *name);     /* if SOUND is on */
void sound_menu(void);                 /* the boop, at most one every 40 ms */
/* the samples (mono, 48 kHz), for tools and tests */
const int16_t *sound_pcm(const char *name, size_t *n);

#endif
