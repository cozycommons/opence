/*
TICK_CATCH_UP.C

A network game's clock goes on through a stall (a hitch, a tab in the
background): the frame after it runs every tick the stall took, up to a
second's, 30, before it draws (game_time.c, game_time_update). That frame is
then late itself, by thirty ticks' work.

With network.smooth_catch_up on, those ticks are owed instead, and run a few a
frame. None is dropped, and none runs before it would have: only later, by a
few frames. What bounds it:

- the ticks owed are divided over the frames left of CATCH_UP_FRAMES, which
  count down from the first frame that owes and never start again before all
  have run: whatever comes in the meantime, nothing is owed after that many
  frames (but for a frame that owes more than a second's, which no frame runs
  today either: the rest are the next one's);
- a frame always runs one more than each of the last two frames brought, so a
  machine whose every frame brings several ticks (a slow one) runs them as
  they come and never owes.

A host whose game is not being played owes nothing (game_time_update, and
network_game_server_all_machines_have_loaded): it runs no tick while the
others load, nor after the game, and what it owed would run once a game does.

The game's own clock (game_time_get) is behind by what is owed: whoever
compares it with another machine's adds tick_catch_up_owed. (Not in the game
state, whose layout the saved games share.)
*/

#include "cseries.h"
#include "tick_catch_up.h"

enum
{
	/* the frames a stall's ticks are run within: a second's are 4 a frame */
	CATCH_UP_FRAMES = 8,
	/* a frame runs this many at least (30 frames a second bring 1 each) */
	MINIMUM_TICKS_A_FRAME = 2,
	/* and no more than this, game_time_update's own limit for a network
	game (and what the host's queue of updates holds) */
	MAXIMUM_TICKS_A_FRAME = 30,
};

static struct
{
	boolean spread;
	long owed;
	/* the frames the owed ticks are still to be run within */
	long frames_left;
	/* the ticks the last frame brought */
	long last_due;
} tick_catch_up;

void tick_catch_up_reset(
	void)
{
	tick_catch_up.owed = 0;
	tick_catch_up.frames_left = 0;
	tick_catch_up.last_due = 0;
}

void tick_catch_up_begin(
	boolean spread)
{
	tick_catch_up_reset();
	tick_catch_up.spread = spread;
}

long tick_catch_up_owed(
	void)
{
	return tick_catch_up.owed;
}

void tick_catch_up_owe(
	long ticks)
{
	if (ticks > 0)
	{
		tick_catch_up.owed += ticks;
		if (tick_catch_up.frames_left < 1)
			tick_catch_up.frames_left = CATCH_UP_FRAMES;
	}
}

long tick_catch_up_frame(
	long due,
	boolean spread)
{
	long owed;
	long run;

	if (!tick_catch_up.spread)
		return due;
	owed = tick_catch_up.owed + due;
	run = owed;
	if (spread)
	{
		/* what comes every frame runs every frame, and one more */
		long least = MAX(MINIMUM_TICKS_A_FRAME, MIN(due, tick_catch_up.last_due) + 1);

		if (tick_catch_up.owed <= 0)
			tick_catch_up.frames_left = CATCH_UP_FRAMES;
		run = MAX(least, (owed + tick_catch_up.frames_left - 1) / tick_catch_up.frames_left);
		run = MIN(run, owed);
		run = MIN(run, MAXIMUM_TICKS_A_FRAME);
		if (tick_catch_up.frames_left > 1)
			tick_catch_up.frames_left--;
	}
	tick_catch_up.last_due = due;
	tick_catch_up.owed = owed - run;

	return run;
}
