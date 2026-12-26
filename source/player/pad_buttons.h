// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <xinput.h>

enum key { UP=1, DOWN=2, LEFT=4, RIGHT=8, OK=16, BACK=32, EXTRA=64, RELOAD=128, EXIT_APP=256, SERVERS=512,
           PAD_REFRESH=1024, TV_SETTINGS=2048 };
enum { TRIGGER_HELD=1u<<16 };
static unsigned sample_buttons(const XINPUT_GAMEPAD *p, int playing, int remote)
{
    if (p->bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD ||
        p->bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD) return TRIGGER_HELD;
    // Keep Y on the same physical bit until after edge detection, so holding
    // it through Search or sign-in cannot open settings on the next screen.
    unsigned b=p->wButtons;
    unsigned actions=(b&15)|((b&0xf000)>>8);
    if (playing) return actions & (UP|DOWN|LEFT|RIGHT|OK|BACK|(remote?RELOAD:0));
    if (b&XINPUT_GAMEPAD_LEFT_SHOULDER) actions|=SERVERS;
    if (remote && (b&XINPUT_GAMEPAD_RIGHT_SHOULDER)) actions|=PAD_REFRESH;
    return actions;
}
static unsigned pad_action(unsigned press, int remote)
{
    if (remote && press==RELOAD) return TV_SETTINGS; // Triangle / Y
    if (press==PAD_REFRESH) return remote?RELOAD:0;
    return press;
}
