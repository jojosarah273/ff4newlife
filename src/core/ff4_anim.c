#include "ff4/core/ff4_anim.h"

uint8_t ff4_anim_tick(uint8_t *counter)
{
    return (*counter)++;
}

int ff4_anim_walk_phase(unsigned move_px)
{
    return (int)((move_px >> 2) & 3);
}

int ff4_anim_bg_phase(uint8_t counter)
{
    return (counter >> 3) & 3;
}
