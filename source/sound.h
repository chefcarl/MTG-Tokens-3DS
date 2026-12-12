#pragma once
// Sound effects: WAV files from romfs:/sfx/, played with the 3DS's DSP (ndsp).
// Needs sdmc:/3ds/dspfirm.cdc (made by the DSP1 app); without it the app is silent.
#include <stdbool.h>

typedef enum {
    SFX_ADD,        // a copy is added or untapped: one of the numbered card sounds
    SFX_TAP,        // tapping: one of the two attack sounds
    SFX_DEATH,      // a copy is removed or sacrificed
    SFX_CTR_UP,     // +1/+1 counter added: token_enter or token_enter_higher
    SFX_CTR_DOWN,   // +1/+1 counter removed (or a d6 leaves): token_exit
} SfxKind;

bool sound_init(void);
void sound_exit(void);
void sound_play(SfxKind kind);
