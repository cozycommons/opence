/*
BOTS_OBJECTIVE.C (test)

Where a bot goes for a flag or a ball, and when it gives a place up
(port/linux/game/bots.c). With both flags taken a team splits: half go with
the friend who has the enemy's flag, half to where the enemy must bring
theirs. The nearest ball counts, a friend's last. A ball's carrier goes away
from the enemies. A bot stuck again where it backed out counts on.
test_bots_objective.py takes the code (under_test.inc).
*/

#include "harness.h"

#include <math.h>

#define REAL_MAX 3.4e38f
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define TICKS_PER_SECOND 30

enum { _object_mask_weapon = 4 };
enum { _netgame_flag_ctf_flag = 1 };
enum { _unit_control_jump_bit = 1 };
enum { _bots_goal_none, _bots_goal_objective, _bots_goal_item };

struct object_iterator { long next, index; };
struct data_iterator { long next; };
struct player_datum
{
	long unit_index, team_index;
	struct { long machine_index; } network_player_data;
};
struct unit_datum { struct { real_point3d position; long parent_object_index; } object; long held; };
#define object_datum unit_datum
struct scenario_netgame_flag { real_point3d position; short type, team_index; };
struct tag_block { long count; struct scenario_netgame_flag *address; };
struct scenario { struct tag_block netgame_flags; };
struct game_variant { struct { struct { boolean assault; } ctf; } game_engine_variant; };
struct bots_bot
{
	long item_index;
	short goal_kind, stuck_count;
	long stuck_tick, unstick_until_tick, strafe_until_tick;
	real_point3d stuck_position;
	real unstick_direction, strafe_sign;
	struct { boolean valid; } path;
	unsigned long random;
	long link_until_tick;
};
struct bots_tick
{
	long now;
	boolean moving, fighting;
	real_point3d position;
	real move_direction;
	unsigned long flags;
	struct object_datum *object;
};

#define TAG_BLOCK_GET_ELEMENT(block, at, type) ((type *)&(block)->address[at])

static struct player_datum players[4];
static struct unit_datum units[4];
static real_point3d balls[2];
static long ball_count;
static struct { boolean in_use; real_point3d position; } goals[4];
static struct scenario_netgame_flag stands[2];
static struct scenario the_scenario = { { 2, stands } };
static struct game_variant variant;
static boolean teams;
static long *player_data;
static struct
{
	long roam_point_count;
	real_point3d roam_points[4];
	long stuck_events, stuck_giveups, skill;
} bots_globals;
static long picks, unreachable;

#define game_engine_get_goal_in_use(index) (goals[index].in_use)
#define game_engine_get_goal_position(point, index) (*(point) = goals[index].position)
#define global_scenario_get() (&the_scenario)
#define game_engine_get_variant() (&variant)
#define game_engine_has_teams() teams
#define unit_get(index) (&units[index])
#define object_get(index) (&units[index])
#define object_iterator_new(iterator, mask, flags) ((iterator)->next = 0)
#define data_iterator_new(iterator, data) ((iterator)->next = 0)
#define weapon_is_flag(index) TRUE
#define item_get_position_even_if_in_inventory(index, point) (*(point) = balls[index])
#define bots_current_weapon(unit) ((unit)->held)
#define bots_random(bot) ((bot)->random++)
#define bots_random_real(bot) 0.0f
#define bots_combat_unstick_offset(count, random) 1.0f
#define bots_combat_strafe_ticks(skill, random) 10
#define bots_item_set_unreachable(bot, item) (unreachable++)
#define bots_pick_roam_goal(bot, position) (picks++)
#define bots_link_end(bot, arrived) ((bot)->link_until_tick = 0)

static boolean object_iterator_next(struct object_iterator *iterator)
{
	iterator->index = iterator->next++;
	return iterator->index < ball_count;
}

static void *data_iterator_next(struct data_iterator *iterator)
{
	return iterator->next < 4 ? &players[iterator->next++] : NULL;
}

static real_point3d at(real x)
{
	real_point3d point = { x, 0.0f, 0.0f };

	return point;
}

#include "under_test.inc"

/* a goal as the game sets it: 0.63 up, and a capture's half a unit across */
static void goal(short index, real x)
{
	goals[index].in_use = TRUE;
	goals[index].position = at(x);
	goals[index].position.z = 0.63f;
	if (index >= 2)
		goals[index].position.y = 0.5f;
}

static void begin(void)
{
	long index;

	memset(goals, 0, sizeof(goals));
	memset(&bots_globals, 0, sizeof(bots_globals));
	for (index = 0; index < 4; index++)
	{
		players[index].unit_index = index;
		players[index].team_index = index & 1;
		players[index].network_player_data.machine_index = 112 + index;
		units[index].held = NONE;
		units[index].object.position = at(0.0f);
		units[index].object.parent_object_index = NONE;
	}
	/* (red's stand at 10, blue's at 90) */
	for (index = 0; index < 2; index++)
	{
		stands[index].type = _netgame_flag_ctf_flag;
		stands[index].team_index = (short)index;
		stands[index].position = at(index ? 90.0f : 10.0f);
	}
	teams = TRUE;
	ball_count = 0;
	picks = unreachable = 0;
}

static boolean near(real_point3d const *point, real x)
{
	return fabs(point->x - x) < 0.01f && fabs(point->y) < 0.01f && fabs(point->z) < 0.01f;
}

/* a bot walking towards x, and off from it while it backs out, at a run's 0.07 units a tick */
static void walk_seconds(struct bots_bot *bot, struct bots_tick *tick, long seconds, real x)
{
	for (seconds *= TICKS_PER_SECOND; seconds > 0; seconds--)
	{
		tick->now++;
		tick->moving = TRUE;
		if (tick->now < bot->unstick_until_tick)
			tick->position.x -= 0.07f;
		else
			tick->position.x = MIN(tick->position.x + 0.07f, x);
		bots_bot_unstick(bot, tick);
	}
}

int main(int argc, char **argv)
{
	const char *case_name = argc > 1 ? argv[1] : "";
	real_point3d point;

	CASE("both-flags-taken")
	{
		begin();
		goal(0, 50.0f);
		goal(1, 40.0f);
		/* (blue carries red's flag to 90, red carries blue's to 10) */
		goal(2, 90.0f);
		goal(3, 10.0f);
		CHECK(bots_ctf_flag_point(&players[0], &point) && near(&point, 40.0f), "red 1 is not with its carrier (%.1f)", point.x);
		CHECK(bots_ctf_flag_point(&players[2], &point) && near(&point, 90.0f),
			"red 2 does not go where red's flag is taken (%.1f)", point.x);
		CHECK(bots_ctf_flag_point(&players[1], &point) && near(&point, 50.0f), "blue 1 is not with its carrier (%.1f)", point.x);
		CHECK(bots_ctf_flag_point(&players[3], &point) && near(&point, 10.0f),
			"blue 2 does not go where blue's flag is taken (%.1f)", point.x);
		return 0;
	}
	CASE("one-flag-taken")
	{
		/* (only the enemy's: every bot to it; only its own: to the enemy's, where its own is brought) */
		begin();
		goal(0, 10.0f);
		goal(1, 40.0f);
		goal(3, 10.0f);
		CHECK(bots_ctf_flag_point(&players[0], &point) && near(&point, 40.0f), "red 1 leaves its carrier");
		CHECK(bots_ctf_flag_point(&players[2], &point) && near(&point, 40.0f), "red 2 leaves its carrier");
		CHECK(bots_ctf_flag_point(&players[1], &point) && near(&point, 10.0f), "blue 1 leaves red's flag");
		CHECK(bots_ctf_flag_point(&players[3], &point) && near(&point, 10.0f), "blue 2 leaves red's flag");
		return 0;
	}
	CASE("single-flag")
	{
		begin();
		goal(0, 10.0f);
		CHECK(bots_ctf_flag_point(&players[0], &point) && near(&point, 10.0f), "red does not guard its stand");
		CHECK(bots_ctf_flag_point(&players[1], &point) && near(&point, 10.0f), "blue does not go for the flag");
		goal(0, 50.0f);
		goal(2, 90.0f);
		CHECK(bots_ctf_flag_point(&players[0], &point) && near(&point, 90.0f), "red 1 guards an empty stand (%.1f)", point.x);
		CHECK(bots_ctf_flag_point(&players[2], &point) && near(&point, 90.0f), "red 2 guards an empty stand (%.1f)", point.x);
		return 0;
	}
	CASE("nearest-ball")
	{
		begin();
		CHECK(!bots_oddball_point(&players[0], &point), "a ball where there is none");
		ball_count = 2;
		balls[0] = at(30.0f);
		balls[1] = at(8.0f);
		CHECK(bots_oddball_point(&players[0], &point) && near(&point, 8.0f), "not the nearest ball");
		units[2].held = 1;
		CHECK(bots_oddball_point(&players[0], &point) && near(&point, 30.0f), "it goes for a friend's ball");
		CHECK(bots_oddball_point(&players[1], &point) && near(&point, 8.0f), "it leaves an enemy's ball");
		units[0].held = 0;
		CHECK(bots_oddball_point(&players[2], &point), "no ball when friends hold them all");
		teams = FALSE;
		units[0].held = NONE;
		CHECK(bots_oddball_point(&players[0], &point) && near(&point, 8.0f), "no friends without teams");
		return 0;
	}
	CASE("away-with-the-ball")
	{
		struct bots_bot bot;

		begin();
		memset(&bot, 0, sizeof(bot));
		bots_globals.roam_point_count = 4;
		bots_globals.roam_points[0] = at(2.0f);
		bots_globals.roam_points[1] = at(40.0f);
		bots_globals.roam_points[2] = at(-30.0f);
		bots_globals.roam_points[3] = at(20.0f);
		units[1].object.position = at(35.0f);
		units[3].object.position = at(25.0f);
		CHECK(bots_roam_away(&bot, &players[0], &units[0].object.position) == 2, "not the place far from the enemies");
		bots_globals.roam_point_count = 1;
		CHECK(bots_roam_away(&bot, &players[0], &units[0].object.position) == NONE, "it goes where it is");
		return 0;
	}
	CASE("stuck-again")
	{
		struct bots_bot bot;
		struct bots_tick tick;

		begin();
		memset(&bot, 0, sizeof(bot));
		memset(&tick, 0, sizeof(tick));
		tick.object = &units[0];
		tick.now = bot.stuck_tick = 1000;
		bot.goal_kind = _bots_goal_item;
		/* (a wall at 5, which it walks back to each time) */
		tick.position = bot.stuck_position = at(5.0f);
		walk_seconds(&bot, &tick, 12, 5.0f);
		CHECK(bots_globals.stuck_giveups >= 1 && picks >= 1 && unreachable >= 1,
			"it walks into the same wall for good (%ld times stuck, %ld given up)", bots_globals.stuck_events,
			bots_globals.stuck_giveups);
		return 0;
	}
	CASE("stuck-long-ago")
	{
		struct bots_bot bot;
		struct bots_tick tick;
		long index;

		begin();
		memset(&bot, 0, sizeof(bot));
		memset(&tick, 0, sizeof(tick));
		tick.object = &units[0];
		tick.now = bot.stuck_tick = 1000;
		tick.position = bot.stuck_position = at(0.0f);
		for (index = 1; index <= 6; index++)
		{
			/* (stuck once, then ten seconds of walking on) */
			walk_seconds(&bot, &tick, 1, tick.position.x);
			walk_seconds(&bot, &tick, 10, tick.position.x + 100.0f);
		}
		CHECK(bots_globals.stuck_events >= 5, "the case does not get it stuck (%ld)", bots_globals.stuck_events);
		CHECK(bots_globals.stuck_giveups == 0, "places far apart count as one (%ld given up)", bots_globals.stuck_giveups);
		return 0;
	}
	fprintf(stderr, "no case %s\n", case_name);
	return 2;
}
