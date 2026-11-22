// qbpad.h -- the controls: the ColecoVision controller's joystick and
// keypad, or a USB pad's d-pad or left stick, as Q*bert's diagonal stick.
// Portable, header-only.
//
// Q*bert's stick is mounted turned 45 degrees, so each of its four ways is a
// diagonal on the screen (MAME's IN4: 0x01 down-right, 0x02 up-left, 0x04
// up-right, 0x08 down-left). Here the stick held on a diagonal hops that
// way on the screen: up and right together, up-right, and so on.
//
// A lone up, down, left or right:
//   - after a diagonal that has it in it (up after up-right or up-left),
//     that diagonal goes on, so a thumb rolling from one diagonal to the
//     next through the way between them never loses or swaps the hop;
//   - from the middle, or after a diagonal without it, nothing: a stick a
//     little off its diagonal never sends Q*bert off the pyramid.
// Both of a pair at once (up and down) count as neither.
//
// The keypad: * or # coin, 1 one player, 2 two players (the arcade plugins'
// keys). A USB pad: - coin, + one player. One coin a press, however long it
// is held.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "../sdk/gamepad.h"

// the ColecoVision keypad's codes, as the kernel reports them
enum { QBKEY_0 = 0xA, QBKEY_1 = 0xD, QBKEY_2 = 0x7, QBKEY_3 = 0xC, QBKEY_STAR = 0x9, QBKEY_HASH = 0x6, QBKEY_NONE = 0xF };

enum { QB_DOWN_RIGHT = 0x01, QB_UP_LEFT = 0x02, QB_UP_RIGHT = 0x04, QB_DOWN_LEFT = 0x08 };

// the cart's direction bits (the kernel's joystick nibble, sdk/cvpad.h's GP_ ones)
enum { QBDIR_UP = 1, QBDIR_DOWN = 2, QBDIR_LEFT = 4, QBDIR_RIGHT = 8 };

typedef struct {
    uint8_t diag;               // the last diagonal held (an IN4 bit), 0 since the middle
    uint8_t coin_left;          // frames of the coin pulse still to give the game
    uint8_t coin_wait;          // frames the coin key must still be up before a press counts
} qbpad_t;

// A coin is a pulse of QBPAD_COIN frames from the press, however long the
// key is held; another needs the key up for QBPAD_COIN_UP frames (one coin
// for a key that bounces). The game took 6 frames in the tests against MAME.
#define QBPAD_COIN    6
#define QBPAD_COIN_UP 3

// directions (QBDIR_*) to IN4
static inline uint8_t qbpad_stick(qbpad_t *s, unsigned dirs) {
    if ((dirs & (QBDIR_UP | QBDIR_DOWN)) == (QBDIR_UP | QBDIR_DOWN)) dirs &= ~(unsigned)(QBDIR_UP | QBDIR_DOWN);
    if ((dirs & (QBDIR_LEFT | QBDIR_RIGHT)) == (QBDIR_LEFT | QBDIR_RIGHT)) dirs &= ~(unsigned)(QBDIR_LEFT | QBDIR_RIGHT);
    bool up = dirs & QBDIR_UP, down = dirs & QBDIR_DOWN, left = dirs & QBDIR_LEFT, right = dirs & QBDIR_RIGHT;
    uint8_t d = up && right ? QB_UP_RIGHT : up && left ? QB_UP_LEFT : down && right ? QB_DOWN_RIGHT : down && left ? QB_DOWN_LEFT : 0;
    if (d) return s->diag = d;
    if (!dirs) return s->diag = 0;
    static const uint8_t has[4] = {QB_UP_RIGHT | QB_UP_LEFT, QB_DOWN_RIGHT | QB_DOWN_LEFT, QB_UP_LEFT | QB_DOWN_LEFT,
                                   QB_UP_RIGHT | QB_DOWN_RIGHT};     // the diagonals with up, down, left, right
    unsigned way = up ? 0 : down ? 1 : left ? 2 : 3;
    return (s->diag & has[way]) ? s->diag : 0;
}

// The console's joystick nibble (low = held: bit 0 up, 1 right, 2 down, 3 left) as QBDIR_ bits
static inline unsigned qbpad_joy_dirs(uint8_t joy) {
    return (!(joy & 1) ? QBDIR_UP : 0) | (!(joy & 2) ? QBDIR_RIGHT : 0) | (!(joy & 4) ? QBDIR_DOWN : 0) |
           (!(joy & 8) ? QBDIR_LEFT : 0);
}

// sdk/cvpad.h's cvpad_dirs() (GP_UP ...) as QBDIR_ bits
static inline unsigned qbpad_gp_dirs(uint32_t gp) {
    return (gp & GP_UP ? QBDIR_UP : 0) | (gp & GP_DOWN ? QBDIR_DOWN : 0) | (gp & GP_LEFT ? QBDIR_LEFT : 0) |
           (gp & GP_RIGHT ? QBDIR_RIGHT : 0);
}

// One TV frame's inputs. joy, key: the console's controller as cvf_input()
// gives them. pad_dirs: cvpad_dirs() of a USB pad (0: none), pad_buttons its
// buttons. Sets in1 (start and coin) and in4 (the stick).
static inline void qbpad_frame(qbpad_t *s, uint8_t joy, uint8_t key, uint32_t pad_dirs, uint32_t pad_buttons,
                               uint8_t *in1, uint8_t *in4) {
    *in4 = qbpad_stick(s, qbpad_joy_dirs(joy) | qbpad_gp_dirs(pad_dirs));
    bool coin = key == QBKEY_STAR || key == QBKEY_HASH || (pad_buttons & GP_MINUS);
    uint8_t v = 0x40;           // the service switch, open
    if (key == QBKEY_1 || (pad_buttons & GP_PLUS)) v |= 0x01;
    if (key == QBKEY_2) v |= 0x02;
    if (coin && !s->coin_wait) s->coin_left = QBPAD_COIN;
    if (coin) s->coin_wait = QBPAD_COIN_UP;
    else if (s->coin_wait) s->coin_wait--;
    if (s->coin_left) { v |= 0x04; s->coin_left--; }
    *in1 = v;
}
