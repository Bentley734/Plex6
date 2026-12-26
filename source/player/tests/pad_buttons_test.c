// SPDX-License-Identifier: GPL-3.0-or-later
#include "pad_buttons.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    XINPUT_GAMEPAD p={0};
    for (int playing=0;playing<=1;playing++) {
        for (int r=31;r<=255;r++) {
            p.bRightTrigger=(BYTE)r;
            p.wButtons=0;
            assert(sample_buttons(&p,playing,1)==TRIGGER_HELD);
            p.wButtons=XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_DPAD_UP|XINPUT_GAMEPAD_Y;
            assert(sample_buttons(&p,playing,1)==TRIGGER_HELD);
        }
        p.bRightTrigger=0;
        p.wButtons=XINPUT_GAMEPAD_A|XINPUT_GAMEPAD_DPAD_UP;
        assert(sample_buttons(&p,playing,1)==(OK|UP));
        p.wButtons=XINPUT_GAMEPAD_BACK|XINPUT_GAMEPAD_START|XINPUT_GAMEPAD_RIGHT_THUMB|
            XINPUT_GAMEPAD_LEFT_THUMB|XINPUT_GAMEPAD_RIGHT_SHOULDER;
        assert(sample_buttons(&p,playing,0)==0);
        p.wButtons=XINPUT_GAMEPAD_LEFT_SHOULDER|XINPUT_GAMEPAD_X|XINPUT_GAMEPAD_Y;
        assert(sample_buttons(&p,playing,0)==(playing?0:(EXTRA|RELOAD|SERVERS)));
        p.wButtons=XINPUT_GAMEPAD_Y;
        assert(pad_action(sample_buttons(&p,playing,1),1)==TV_SETTINGS);
        assert(pad_action(sample_buttons(&p,playing,0),0)==(playing?0:RELOAD));
        p.wButtons=XINPUT_GAMEPAD_RIGHT_SHOULDER;
        assert(pad_action(sample_buttons(&p,playing,1),1)==(playing?0:RELOAD));
        assert(sample_buttons(&p,playing,0)==0);
    }
    puts("Plex6 controller tests passed, including R2 with and without Select.");
    return 0;
}
