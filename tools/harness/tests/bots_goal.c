/*
BOTS_GOAL.C (test)

How long a bot keeps its goal (port/linux/game/bots.c: bots_choose_goal,
bots_set_goal). The choice to go for a flag, a ball or a hill is by chance: it
is made when the bot arrives, when there is nothing to go for or after a
minute, not every few seconds and never every tick, or a bot soon leaves it.
The place it goes to follows a flag that moves. test_bots_goal.py takes the
code (under_test.inc); the choice itself is counted here.
*/

#include "harness.h"

#include <math.h>

#define TICKS_PER_SECOND 30

enum { game_engine_none, game_engine_ctf, game_engine_slayer, game_engine_oddball, game_engine_king };
enum { _game_mode_none, _game_mode_headhunter };
enum { _object_mask_weapon = 4, _object_type_equipment = 3 };

struct game_engine { long type; };
struct player_datum { long unit_index; };
struct unit_datum { long unused; };
struct item_datum { struct { real_point3d position; long parent_object_index; } object; };
#define object_datum item_datum
struct bots_bot
{
	short goal_kind;
	real_point3d goal_point;
	long goal_surface_index, goal_tick, objective_tick;
	boolean hunting;
	long item_index, item_first_press_tick, item_check_tick;
	struct { boolean valid; } path;
	long path_failures, climb_until_tick;
	boolean path_short;
	long target_player_index, target_last_surface_index, target_seen_tick;
	real_point3d target_last_position;
	struct { struct { int active; } retreat; } combat;
};

static struct game_engine engine, *game_engine = &engine;
static struct player_datum the_player;
static struct unit_datum the_unit;
static struct item_datum the_item;
static struct bots_bot bot;
static real_point3d here, the_objective;
static long now_tick, picks;
static real item_radius;
static boolean objective_exists, objective_chosen, carrying;

#define game_time_get() now_tick
#define game_modes_mode() _game_mode_none
static boolean on_the_hill;
#define game_engine_king_player_on_hill(player_index) on_the_hill
#define player_get(player_index) (&the_player)
#define unit_get(unit_index) (&the_unit)
#define object_get(object_index) (&the_item)
#define object_try_and_get_and_verify_type(object_index, mask) ((object_index) == NONE ? NULL : &the_item)
#define bots_unit_carrying_flag(player) carrying
#define bots_ctf_capture_point(player, point) (*(point) = the_objective, TRUE)
#define bots_king_active_hill(position, point) (*(point) = the_objective, objective_exists)
#define bots_objective_point(player, mode, point) (*(point) = the_objective, objective_exists)
#define bots_item_set_unreachable(the_bot, item) ((void)0)
#define bots_find_item(the_bot, unit, position, radius) (item_radius = (radius), NONE)

/* (each floor, 4 units high, a surface) */
static long bots_surface_below(real_point3d const *point, real_point3d *ground)
{
	*ground = *point;
	return (long)(point->z / 4.0f);
}

static void bots_pick_roam_goal(struct bots_bot *the_bot, real_point3d const *position);

#include "under_test.inc"

static void bots_pick_roam_goal(struct bots_bot *the_bot, real_point3d const *position)
{
	real_point3d elsewhere = { -50.0f, -50.0f, 0.0f };

	picks++;
	if (objective_exists && objective_chosen)
	{
		bots_set_objective_point(the_bot, &the_objective);
		return;
	}
	the_bot->hunting = FALSE;
	bots_set_goal(the_bot, _bots_goal_roam, &elsewhere, 99);
}

static void begin(long mode)
{
	memset(&bot, 0, sizeof(bot));
	bot.target_player_index = bot.target_last_surface_index = bot.goal_surface_index = bot.item_index = NONE;
	engine.type = mode;
	the_player.unit_index = 0;
	the_item.object.parent_object_index = NONE;
	here.x = here.y = here.z = 0.0f;
	the_objective.x = 100.0f;
	the_objective.y = the_objective.z = 0.0f;
	objective_exists = objective_chosen = TRUE;
	carrying = on_the_hill = FALSE;
	now_tick = 1000;
	picks = 0;
}

static void ticks(long count)
{
	while (count-- > 0)
	{
		now_tick++;
		bots_choose_goal(&bot, 0, &here, FALSE);
	}
}

int main(int argc, char **argv)
{
	const char *case_name = argc > 1 ? argv[1] : "";
	static long const modes[] = { game_engine_ctf, game_engine_oddball, game_engine_king };
	long index;

	CASE("kept")
	{
		for (index = 0; index < 3; index++)
		{
			begin(modes[index]);
			ticks(1);
			CHECK(picks == 1 && bot.goal_kind == _bots_goal_objective, "it does not go for the objective");
			/* (from here on the choice would be to go elsewhere) */
			objective_chosen = FALSE;
			ticks(50 * TICKS_PER_SECOND);
			CHECK(picks == 1 && bot.goal_kind == _bots_goal_objective,
				"mode %ld: the objective is left before it is there (%ld choices)", modes[index], picks);
		}
		return 0;
	}
	CASE("past-its-time")
	{
		/* (one it does not reach: a choice a minute, the same one or not) */
		for (index = 0; index < 3; index++)
		{
			begin(modes[index]);
			ticks(200 * TICKS_PER_SECOND);
			CHECK(picks == 4, "mode %ld: %ld choices in 200 s", modes[index], picks);
			objective_chosen = FALSE;
			ticks(61 * TICKS_PER_SECOND);
			CHECK(bot.goal_kind == _bots_goal_roam, "mode %ld: an objective it does not reach is never left", modes[index]);
		}
		return 0;
	}
	CASE("moves")
	{
		begin(game_engine_ctf);
		ticks(1);
		the_objective.y = 30.0f;
		ticks(4 * TICKS_PER_SECOND);
		CHECK(picks == 1 && bot.goal_point.y == 30.0f, "it does not follow a flag that moved");
		objective_exists = FALSE;
		ticks(4 * TICKS_PER_SECOND);
		CHECK(picks == 2 && bot.goal_kind == _bots_goal_roam, "it goes on to a flag that is gone");
		return 0;
	}
	CASE("floors")
	{
		begin(game_engine_king);
		the_objective.z = 4.0f;
		ticks(1);
		here = the_objective;
		here.z = 0.0f;
		ticks(10);
		CHECK(picks == 1, "below the hill counts as there");
		here.z = 4.1f;
		ticks(1);
		CHECK(picks == 2, "on the hill does not count as there");
		return 0;
	}
	CASE("carrier")
	{
		/* (a ball taken on the way to a weapon) */
		begin(game_engine_oddball);
		bot.goal_kind = _bots_goal_item;
		bot.item_index = 1;
		bot.goal_tick = now_tick;
		ticks(1);
		CHECK(bot.goal_kind == _bots_goal_item, "it leaves a weapon it goes for");
		carrying = TRUE;
		ticks(1);
		CHECK(bot.goal_kind != _bots_goal_item, "with the ball, it goes on to the weapon");
		return 0;
	}
	/* an enemy just seen is followed, but not off the way to an objective;
	nor is a weapon far off */
	CASE("enemy-seen")
	{
		for (index = 0; index < 4; index++)
		{
			long mode = index < 3 ? modes[index] : game_engine_slayer;

			begin(mode);
			objective_exists = index < 3;
			ticks(1);
			bot.target_player_index = 1;
			bot.target_last_surface_index = 0;
			bot.target_last_position.x = 5.0f;
			bot.target_seen_tick = now_tick;
			ticks(2 * TICKS_PER_SECOND);
			if (index < 3)
			{
				CHECK(bot.goal_kind == _bots_goal_objective, "mode %ld: it leaves its way for an enemy", mode);
				CHECK(item_radius <= 5.0f, "mode %ld: it leaves its way for a weapon %.0f off", mode, item_radius);
			}
			else
				CHECK(bot.goal_kind != _bots_goal_roam, "an enemy just seen is not followed");
		}
		return 0;
	}
	/* with an objective, no weapon is looked for in a fight, nor gone for long */
	CASE("weapons")
	{
		begin(game_engine_ctf);
		ticks(1);
		item_radius = 0.0f;
		for (index = 0; index < 3 * TICKS_PER_SECOND; index++)
		{
			now_tick++;
			bots_choose_goal(&bot, 0, &here, TRUE);
		}
		CHECK(item_radius == 0.0f, "a weapon looked for in a fight");
		ticks(2 * TICKS_PER_SECOND);
		CHECK(item_radius > 0.0f, "none looked for after it");
		bot.goal_kind = _bots_goal_item;
		bot.item_index = 1;
		bot.goal_tick = now_tick;
		ticks(4 * TICKS_PER_SECOND);
		CHECK(bot.goal_kind == _bots_goal_item, "a weapon near is left at once");
		ticks(2 * TICKS_PER_SECOND);
		CHECK(bot.goal_kind != _bots_goal_item, "a weapon it does not get is gone for a long while");
		return 0;
	}
	/* on the hill it stays there: no weapon is worth a step off it */
	CASE("holding")
	{
		begin(game_engine_king);
		here = the_objective;
		on_the_hill = TRUE;
		ticks(2 * TICKS_PER_SECOND);
		CHECK(item_radius > 0.0f && item_radius <= 1.0f, "on the hill, it goes for a weapon %.0f off", item_radius);
		bot.goal_kind = _bots_goal_item;
		bot.item_index = 1;
		bot.goal_tick = now_tick;
		bot.goal_point.x = here.x + 3.0f;
		ticks(1);
		CHECK(bot.goal_kind != _bots_goal_item, "on the hill, it goes on to a weapon off it");
		return 0;
	}
	fprintf(stderr, "no case %s\n", case_name);
	return 2;
}
