/*
TICK_CATCH_UP.C (test)

The game's real clock (game_time.c's game_time_update) with and without
network.smooth_catch_up (port/linux/game/tick_catch_up.c), a network game's
host and client and a game of one machine, over frames of made-up lengths:
each frame's ticks, how long until every tick a stall took has run, and the
world they leave. test_tick_catch_up.py takes the code (under_test.inc) from
the sources.
*/

#include "harness.h"
#include <math.h>
#include <limits.h>

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define PIN(n, low, high) ((n) < (low) ? (low) : (n) > (high) ? (high) : (n))
#define match_malloc(file, line, size) malloc(size)
#define frame_count(count, amount)
#define frame_cost_scope(cost, statement) statement
#define profile_scope(section, statement) statement
enum { TICKS_PER_SECOND = 30, SOME_LARGE_NUMBER_OF_TICKS = 1000 };
enum { _game_connection_local, _game_connection_network_client, _game_connection_network_server,
	_game_connection_film_playback };

static short connection;
static boolean smooth, held, fixed_step;
static short game_connection(void) { return connection; }
static int config_boolean(char const *name)
{
	CHECK(!strcmp(name, "network.smooth_catch_up"), "%s", name);
	return smooth;
}
static boolean network_game_distributed_client(void) { return connection == _game_connection_network_client; }
static boolean game_time_held(void) { return held && connection == _game_connection_network_client; }
static boolean game_time_menu_scene(void) { return FALSE; }
static real mcc_game_speed_client(real speed) { return 1.f; }
static void mcc_game_speed_frame(void) {}
static boolean halo_fixed_step(void) { return fixed_step; }
static real game_time_get_speed(void) { return 1.f; }

/* the world: what each tick makes of the one before it, in order */
static unsigned long world;
static long ticks_run, frame_ticks, distributed_ticks;
/* the host's queue of updates (MAXIMUM_SERVER_UPDATES) */
static long updates_queued, updates_sent;
/* (the host's game: whether it is played, and the frames after it) */
struct network_game_server { boolean playing; long engine_updates; };
static struct network_game_server host = { TRUE };
#define global_network_game_server_get() (&host)
static boolean network_game_server_playing(struct network_game_server *server) { return server->playing; }
static void network_game_server_update_ticks(struct network_game_server *server, short ticks)
{
	/* (the lobby's and the postgame's: no tick is queued) */
	if (!server->playing)
	{
		server->engine_updates++;
		return;
	}
	CHECK(ticks > 0 && updates_queued + ticks <= 32, "%d updates on %ld queued", ticks, updates_queued);
	updates_queued += ticks;
	updates_sent += ticks;
}
static void update_client_local_ticks(long ticks) { updates_queued += ticks; }
static long update_client_get_maximum_possible_server_time(void);
static void game_tick(void);
static void render_interpolation_tick(void) {}
static void render_interpolation_frame_begin(void) {}
static void render_interpolation_frame_end(void) {}
static void game_frame(real seconds) {}
static void network_distributed_tick(void) { distributed_ticks++; }

#include "under_test.inc"

static struct game_time_globals_struct globals;

static long update_client_get_maximum_possible_server_time(void)
{
	return globals.server_time + updates_queued;
}
static void game_tick(void)
{
	/* (the tick's own time, which every tick of a burst has too) */
	world = (world ^ (unsigned long)globals.local_time) * 16777619UL + 1;
	ticks_run++;
	frame_ticks++;
	if (updates_queued)
		updates_queued--;
}

static void begin(short new_connection, boolean spread)
{
	connection = new_connection;
	smooth = spread;
	memset(&globals, 0, sizeof(globals));
	game_time_globals = &globals;
	game_time_initialize_for_new_map();
	globals.active = TRUE;
	globals.speed = 1.f;
	world = 2166136261UL;
	ticks_run = distributed_ticks = updates_queued = updates_sent = 0;
}

/* frames of these milliseconds: each frame's ticks */
enum { MAXIMUM_FRAMES = 4000 };
static short frame_milliseconds[MAXIMUM_FRAMES];
static int frame_total;
static long ticks[2][MAXIMUM_FRAMES], clocks[2][MAXIMUM_FRAMES];
static unsigned long worlds[2];
/* (a client: the host's time, told once a second from the frame it is) */
static real host_ahead;

static void play(short new_connection, boolean spread)
{
	double host_clock = 0.0;
	int frame;

	begin(new_connection, spread);
	for (frame = 0; frame < frame_total; frame++)
	{
		/* main.c's limits */
		real seconds = PIN((real)frame_milliseconds[frame] / 1000.f, 0.f, 1.f);

		if (connection == _game_connection_local)
			seconds = MIN(seconds, 0.06666667f);
		host_clock += frame_milliseconds[frame] / 1000.0 * 30.0;
		if (connection == _game_connection_network_client && host_ahead > 0.f && frame % 60 == 59)
			game_time_synchronize_distributed((long)(host_clock + host_ahead));
		frame_ticks = 0;
		game_time_update(seconds);
		ticks[spread][frame] = frame_ticks;
		clocks[spread][frame] = globals.local_time;
		CHECK(globals.last_local_time_elapsed == frame_ticks, "frame %d ran %ld ticks and says %d", frame, frame_ticks,
			globals.last_local_time_elapsed);
		CHECK(globals.local_time == globals.server_time && ticks_run == globals.local_time &&
			distributed_ticks == ticks_run, "the clocks came apart");
		CHECK(connection != _game_connection_network_server || (updates_sent == ticks_run && !updates_queued),
			"the host sent %ld updates of %ld ticks", updates_sent, ticks_run);
	}
	worlds[spread] = world;
}

/* both ways; checks what holds whatever the frames are; the most ticks a
frame ran in each, and the most frames in a row the smooth one was behind */
static struct { long most[2]; long longest_behind; long most_behind; } found;
static void compare(short new_connection)
{
	long behind_frames = 0;
	int frame, way;

	memset(&found, 0, sizeof(found));
	play(new_connection, FALSE);
	play(new_connection, TRUE);
	for (frame = 0; frame < frame_total; frame++)
	{
		long behind = clocks[0][frame] - clocks[1][frame];

		for (way = 0; way < 2; way++)
			found.most[way] = MAX(found.most[way], ticks[way][frame]);
		CHECK(behind >= 0, "frame %d: %ld ticks ahead of the clock", frame, -behind);
		behind_frames = behind ? behind_frames + 1 : 0;
		found.longest_behind = MAX(found.longest_behind, behind_frames);
		found.most_behind = MAX(found.most_behind, behind);
	}
}
static void frames(int count, int milliseconds)
{
	while (count--)
	{
		CHECK(frame_total < MAXIMUM_FRAMES, "too many frames");
		frame_milliseconds[frame_total++] = (short)milliseconds;
	}
}
/* the same ticks in the same order, all of them run */
static void check_same_end(char const *what)
{
	CHECK(clocks[0][frame_total - 1] == clocks[1][frame_total - 1] && worlds[0] == worlds[1],
		"%s: %ld ticks as before, %ld smooth", what, clocks[0][frame_total - 1], clocks[1][frame_total - 1]);
}

/* one stall in a game drawn at a rate, on the host and on a client: a table
for the summary */
static void one_stall(int frame_time, int stall, boolean print)
{
	int machine, frame;

	for (machine = _game_connection_network_client; machine <= _game_connection_network_server; machine++)
	{
		int stalled;

		frame_total = 0;
		frames(100, frame_time);
		stalled = frame_total;
		frames(1, stall);
		frames(100, frame_time);
		compare((short)machine);
		check_same_end("one stall");
		CHECK(found.longest_behind < CATCH_UP_FRAMES, "behind for %ld frames", found.longest_behind);
		CHECK(ticks[1][stalled] <= MAX(2, (ticks[0][stalled] + CATCH_UP_FRAMES - 1) / CATCH_UP_FRAMES + 1),
			"the stall's frame ran %ld of its %ld ticks", ticks[1][stalled], ticks[0][stalled]);
		if (print && machine == _game_connection_network_server)
		{
			printf("%3d ms frames, a stall of %4d ms: now %2ld ticks in one frame; smooth", frame_time, stall,
				ticks[0][stalled]);
			for (frame = stalled; frame < stalled + CATCH_UP_FRAMES; frame++)
				printf(" %ld", ticks[1][frame]);
			printf(", caught up after %ld frames\n", found.longest_behind + 1);
		}
	}
}

static unsigned long seed = 7;
static int random_below(int limit)
{
	seed = seed * 1103515245UL + 12345UL;
	return (int)((seed >> 16 & 0x7FFF) % (unsigned long)limit);
}

static int const frame_times[] = { 4, 7, 16, 17, 33, 40, 50, 66 };
static int const stalls[] = { 70, 100, 150, 250, 400, 500, 800, 1000, 3000 };
#define COUNT(array) ((int)(sizeof(array) / sizeof((array)[0])))

int main(int argc, char **argv)
{
	char const *name = argc > 1 ? argv[1] : "";
	int index, other, frame;

	if (!strcmp(name, "one-stall") || !strcmp(name, "table"))
	{
		for (index = 0; index < COUNT(frame_times); index++)
			for (other = 0; other < COUNT(stalls); other++)
				one_stall(frame_times[index], stalls[other], !strcmp(name, "table"));
		return 0;
	}
	if (!strcmp(name, "no-stall"))
	{
		/* an even game, fast or slow: tick for tick what it was */
		for (index = 4; index <= 1000; index += index < 70 ? 1 : 31)
		{
			frame_total = 0;
			frames(200, index);
			compare(_game_connection_network_server);
			if (index <= 500)
				check_same_end("no stall");
			/* (the first frame of a slow game may owe, having none before
			it to tell it from a stall; two frames a second leave room for
			that under a frame's 30 ticks, slower ones take longer over it) */
			for (frame = index < 70 ? 0 : CATCH_UP_FRAMES; frame < frame_total; frame++)
				CHECK(index > 500 || ticks[0][frame] == ticks[1][frame], "%d ms frames, frame %d: %ld ticks, smooth %ld",
					index, frame, ticks[0][frame], ticks[1][frame]);
		}
		return 0;
	}
	if (!strcmp(name, "stalls-in-a-row"))
	{
		/* one before the last is caught up, at every distance */
		for (index = 1; index <= 12; index++)
			for (other = 0; other < COUNT(stalls); other++)
			{
				int repeat;

				frame_total = 0;
				for (repeat = 0; repeat < 30; repeat++)
				{
					frames(1, stalls[other]);
					frames(index, 16);
				}
				frames(CATCH_UP_FRAMES + 4, 16);
				compare(_game_connection_network_server);
				check_same_end("stalls in a row");
				/* never more behind than one second and what a stall brings */
				CHECK(found.most_behind <= 60, "%ld ticks behind", found.most_behind);
				CHECK(found.most[1] <= 30, "%ld ticks in a frame", found.most[1]);
			}
		return 0;
	}
	if (!strcmp(name, "bounded"))
	{
		/* any frames at all: caught up within CATCH_UP_FRAMES of owing (all
		that came fitting a frame), and never far behind */
		for (index = 0; index < 300; index++)
		{
			frame_total = 0;
			for (frame = 0; frame < 600; frame++)
				frames(1, random_below(12) ? 5 + random_below(60) : random_below(1500));
			frames(40, 16);
			compare(index & 1 ? _game_connection_network_client : _game_connection_network_server);
			check_same_end("any frames");
			CHECK(found.most_behind <= 60, "%ld ticks behind", found.most_behind);
		}
		return 0;
	}
	if (!strcmp(name, "very-slow"))
	{
		/* a second a frame for a long time: no further and further behind */
		frame_total = 0;
		frames(3000, 1000);
		compare(_game_connection_network_server);
		CHECK(found.most_behind <= 30, "%ld ticks behind", found.most_behind);
		frames(CATCH_UP_FRAMES + 30, 16);
		compare(_game_connection_network_server);
		check_same_end("very slow");
		return 0;
	}
	if (!strcmp(name, "client-behind-its-host"))
	{
		/* the ticks a client adds to get to the host's time are the same */
		for (index = 0; index < COUNT(frame_times); index++)
			for (other = 0; other < COUNT(stalls); other++)
			{
				host_ahead = 9.f;
				frame_total = 0;
				frames(150, frame_times[index]);
				frames(1, stalls[other]);
				frames(400, frame_times[index]);
				compare(_game_connection_network_client);
				check_same_end("a client behind");
				CHECK(found.most_behind <= 60, "%ld ticks behind", found.most_behind);
			}
		return 0;
	}
	if (!strcmp(name, "local"))
	{
		/* a game of this machine alone: as it was, and with fixed_step */
		for (fixed_step = 0; fixed_step < 2; fixed_step++)
		{
			frame_total = 0;
			for (frame = 0; frame < 2000; frame++)
				frames(1, random_below(12) ? 5 + random_below(60) : random_below(1500));
			compare(_game_connection_local);
			CHECK(!memcmp(ticks[0], ticks[1], sizeof(ticks[0])) && worlds[0] == worlds[1] && found.most[0] <= 2,
				"a local game's ticks changed");
		}
		return 0;
	}
	if (!strcmp(name, "clock-set"))
	{
		/* a jump to the host's time takes the ticks owed with it; a co-op
		revert keeps them */
		begin(_game_connection_network_client, TRUE);
		game_time_update(0.5f);
		CHECK(tick_catch_up_owed() > 0, "none owed");
		game_time_set_distributed(500);
		CHECK(!tick_catch_up_owed(), "%ld owed", tick_catch_up_owed());
		game_time_update(0.034f);
		CHECK(globals.local_time == 501, "%ld", globals.local_time);
		game_time_set_distributed(600);
		tick_catch_up_owe(7);
		for (frame = 0; frame < CATCH_UP_FRAMES; frame++)
			game_time_update(0.f);
		CHECK(globals.local_time == 607 && !tick_catch_up_owed(), "%ld", globals.local_time);
		/* a map's end */
		game_time_update(0.5f);
		game_time_dispose_from_old_map();
		CHECK(!tick_catch_up_owed(), "%ld owed after the map", tick_catch_up_owed());
		return 0;
	}
	if (!strcmp(name, "held"))
	{
		/* a client that waits for its host's first update owes nothing */
		begin(_game_connection_network_client, TRUE);
		held = TRUE;
		for (frame = 0; frame < 50; frame++)
		{
			game_time_update(0.5f);
			CHECK(!globals.local_time && !tick_catch_up_owed() && !globals.last_local_time_elapsed, "%ld, %ld owed",
				globals.local_time, tick_catch_up_owed());
		}
		return 0;
	}
	if (!strcmp(name, "host-loading"))
	{
		/* slow frames while the host waits for the others to load: the game
		starts with its own frames' ticks, as without the spreading */
		for (index = 0; index < COUNT(frame_times); index++)
			for (other = 0; other < COUNT(stalls); other++)
			{
				int way;

				for (way = 0; way < 2; way++)
				{
					begin(_game_connection_network_server, (boolean)way);
					host.playing = FALSE;
					for (frame = 0; frame < 20; frame++)
					{
						game_time_update(MIN((real)stalls[other] / 1000.f, 1.f));
						CHECK(!globals.local_time && !tick_catch_up_owed(), "%ld ticks and %ld owed while loading",
							globals.local_time, tick_catch_up_owed());
					}
					globals.leftover_dt = 0.f;
					host.playing = TRUE;
					for (frame = 0; frame < 60; frame++)
					{
						game_time_update((real)frame_times[index] / 1000.f);
						ticks[way][frame] = globals.local_time;
					}
				}
				CHECK(!memcmp(ticks[0], ticks[1], 60 * sizeof(ticks[0][0])),
					"%d ms frames after %d ms ones: %ld ticks at first, %ld smooth", frame_times[index], stalls[other],
					ticks[0][0], ticks[1][0]);
			}
		return 0;
	}
	if (!strcmp(name, "host-after-the-game"))
	{
		/* the game ends with ticks owed: none runs after it, nor in the
		next one, and the postgame is updated as often as without */
		long updates[2];
		int way;

		for (way = 0; way < 2; way++)
		{
			long ended;

			begin(_game_connection_network_server, (boolean)way);
			game_time_update(0.5f);
			CHECK((tick_catch_up_owed() > 0) == way, "%ld owed", tick_catch_up_owed());
			ended = globals.local_time;
			host.playing = FALSE;
			host.engine_updates = 0;
			for (frame = 0; frame < 100; frame++)
				game_time_update(frame % 10 == 9 ? 0.5f : 0.007f);
			updates[way] = host.engine_updates;
			CHECK(globals.local_time == ended && !tick_catch_up_owed(), "%ld ticks after the game, %ld owed",
				globals.local_time - ended, tick_catch_up_owed());
			globals.leftover_dt = 0.f;
			host.playing = TRUE;
			game_time_update(0.034f);
			CHECK(globals.local_time == ended + 1, "%ld ticks in the next game's first frame", globals.local_time - ended);
		}
		CHECK(updates[0] == updates[1], "%ld updates after the game, %ld smooth", updates[0], updates[1]);
		return 0;
	}
	fprintf(stderr, "no such case: %s\n", name);
	return 2;
}
