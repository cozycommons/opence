/*
TICK_CATCH_UP.H

A network game's ticks after a stall, spread over the next frames
(tick_catch_up.c; network.smooth_catch_up, off by default).
*/

#ifndef __TICK_CATCH_UP_H
#define __TICK_CATCH_UP_H
#pragma once

/* a new map: nothing is owed, and whether this game's ticks are spread */
void tick_catch_up_begin(boolean spread);

/* the clock is set, the game over, or a host's not being played: nothing is
owed */
void tick_catch_up_reset(void);

/* the ticks that are due and have not run: the clock as it would be without
the spreading is this much ahead of game_time_get() */
long tick_catch_up_owed(void);

/* ticks put back after the clock was set to where it was (co-op's revert) */
void tick_catch_up_owe(long ticks);

/* a frame's ticks: due, the ones its time makes (0 or more); how many of
them, and of those owed, to run now. spread FALSE (a game of this machine
alone): all of them */
long tick_catch_up_frame(long due, boolean spread);

#endif // __TICK_CATCH_UP_H
