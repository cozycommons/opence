/*
BOTS_LINKS.C (test)

The ways between the pieces of a level's floor (port/linux/game/bots_links.c)
and a bot's way over one (bots.c). The floors here are flat rectangles, each
a walkable surface, some joined along an edge; a wall is a box. Pieces a
player's jump or step reaches are linked, others not; the way to a goal is
the shortest, and one gone wrong is left for another. A bot that runs and
jumps as the game's players do lands on the far side. test_bots_links.py
takes the code (types.inc, under_test.inc, bots.inc).
*/

#include "harness.h"

#include <math.h>

#define REAL_MAX 3.4e38f
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define PIN(value, low, high) MIN(MAX(value, low), high)
#define TICKS_PER_SECOND 30

enum { _collision_test_structure_bit, _collision_test_front_facing_surfaces_bit, _collision_test_back_facing_surfaces_bit };
enum { _collision_result_none, _collision_result_structure };

struct tag_block { long count; void *address; };
struct collision_result { short type; real_point3d point; long surface_index; };

#define TAG_BLOCK_GET_ELEMENT(block, at, type) (&((type *)(block)->address)[at])

#include "types.inc"

struct collision_bsp { struct tag_block surfaces, edges, vertices; };

/* a floor, its near and far corners; one joined to the last along its low x */
struct floor { real x0, y0, x1, y1, z; int joined; };
struct wall { real x0, y0, z0, x1, y1, z1; };

#define MAXIMUM_FLOORS 64

static struct floor floors[MAXIMUM_FLOORS];
static struct wall walls[4];
static long floor_count, wall_count;
static struct collision_surface surfaces[MAXIMUM_FLOORS];
static struct collision_edge edges[MAXIMUM_FLOORS * 4];
static struct collision_vertex vertices[MAXIMUM_FLOORS * 4];
static byte walkable[MAXIMUM_FLOORS];
static struct collision_bsp level = { { 0, surfaces }, { 0, edges }, { 0, vertices } };

static long floor_below(real x, real y, real z, real reach)
{
	long index, best = NONE;

	for (index = 0; index < floor_count; index++)
	{
		struct floor const *f = &floors[index];

		if (x >= f->x0 && x <= f->x1 && y >= f->y0 && y <= f->y1 && f->z <= z && f->z >= z - reach &&
			(best == NONE || f->z > floors[best].z))
		{
			best = index;
		}
	}
	return best;
}

static boolean collision_test_vector(unsigned long flags, real_point3d const *point, real_vector3d const *vector,
	long ignore_object_index, struct collision_result *collision)
{
	long index, step;

	collision->type = _collision_result_none;
	for (step = 0; step <= 200; step++)
	{
		real t = (real)step / 200.0f;
		real x = point->x + vector->i * t, y = point->y + vector->j * t, z = point->z + vector->k * t;

		for (index = 0; index < wall_count; index++)
		{
			struct wall const *w = &walls[index];

			if (x > w->x0 && x < w->x1 && y > w->y0 && y < w->y1 && z > w->z0 && z < w->z1)
				return TRUE;
		}
	}
	if (vector->k < 0.0f && vector->i == 0.0f && vector->j == 0.0f &&
		(index = floor_below(point->x, point->y, point->z, -vector->k)) != NONE)
	{
		collision->type = _collision_result_structure;
		collision->point.x = point->x;
		collision->point.y = point->y;
		collision->point.z = floors[index].z;
		collision->surface_index = index;
		return TRUE;
	}
	return FALSE;
}

#include "under_test.inc"

static long add_floor(real x0, real y0, real x1, real y1, real z, int joined)
{
	struct floor f = { x0, y0, x1, y1, z, joined };

	floors[floor_count] = f;
	return floor_count++;
}

static void add_wall(real x0, real y0, real z0, real x1, real y1, real z1)
{
	struct wall w = { x0, y0, z0, x1, y1, z1 };

	walls[wall_count++] = w;
}

/* each floor's ring: south, east, north, west; the floor on their left */
static void make_level(void)
{
	long index, side;

	for (index = 0; index < floor_count; index++)
	{
		struct floor const *f = &floors[index];
		real_point3d corners[4] = { { f->x0, f->y0, f->z }, { f->x1, f->y0, f->z }, { f->x1, f->y1, f->z },
			{ f->x0, f->y1, f->z } };

		walkable[index] = (byte)FLAG(6);
		surfaces[index].first_edge_index = index * 4;
		for (side = 0; side < 4; side++)
		{
			struct collision_edge *edge = &edges[index * 4 + side];

			vertices[index * 4 + side].point = corners[side];
			edge->vertex_indices[0] = index * 4 + side;
			edge->vertex_indices[1] = index * 4 + (side + 1) % 4;
			edge->edge_indices[0] = index * 4 + (side + 1) % 4;
			edge->edge_indices[1] = NONE;
			edge->surface_indices[0] = index;
			edge->surface_indices[1] = NONE;
		}
		if (f->joined)
		{
			/* (the last one's east edge for this one's west) */
			struct collision_edge *shared = &edges[(index - 1) * 4 + 1];

			shared->surface_indices[1] = index;
			shared->edge_indices[1] = index * 4;
			edges[index * 4 + 2].edge_indices[0] = (index - 1) * 4 + 1;
			edges[index * 4 + 3].surface_indices[0] = NONE;
		}
	}
	level.surfaces.count = floor_count;
	level.edges.count = level.vertices.count = floor_count * 4;
}

static long find_links(void)
{
	long calls = 1;

	make_level();
	while (!bots_links_find(&level, walkable, floor_count))
	{
		calls++;
		CHECK(calls < 10000, "the links are never all found");
	}
	return calls;
}

static real_point3d at(real x, real y, real z)
{
	real_point3d point = { x, y, z };

	return point;
}

static struct bots_link *link_between(long from, long to)
{
	long index;

	for (index = 0; index < bots_links_count(); index++)
	{
		struct bots_link *link = bots_links_get(index);

		if (link->from_piece == bots_links.pieces[from] && link->to_piece == bots_links.pieces[to])
			return link;
	}
	return NULL;
}

static struct bots_link *route(long from, long to)
{
	real_point3d start = at((floors[from].x0 + floors[from].x1) / 2, (floors[from].y0 + floors[from].y1) / 2,
		floors[from].z);
	real_point3d goal = at((floors[to].x0 + floors[to].x1) / 2, (floors[to].y0 + floors[to].y1) / 2, floors[to].z);

	return bots_links_get(bots_links_route(from, &start, to, &goal));
}

/* ---------- a bot over a link */

enum { _bots_goal_none, _bots_goal_objective };

struct bots_bot
{
	long unit_index, link_index, link_until_tick, link_jump_tick, path_tick, goal_surface_index;
	struct { boolean valid; } path;
	real yaw;
	boolean hunting;
	real_point3d goal_point;
};

static struct { long links_taken, links_missed; } bots_globals;
static struct bots_bot bot;
static long now_tick, support;

#define game_time_get() now_tick
#define bots_unit_support_surface(unit_index) support
#define bots_set_goal(the_bot, kind, point, surface) \
	((the_bot)->goal_point = *(point), (the_bot)->goal_surface_index = (surface))

static long bots_surface_below(real_point3d const *point, real_point3d *ground)
{
	long index = floor_below(point->x, point->y, point->z + 0.1f, 10.0f);

	*ground = *point;
	if (index != NONE)
		ground->z = floors[index].z;
	return index;
}

#include "bots.inc"

/* the bot from the link's run on, as a player runs, jumps and falls (the
jump pressed goes up the tick after); the floor it comes down on */
static long go_over(struct bots_link *link)
{
	real_point3d position = link->run;
	real up = 0.0f, direction;
	boolean pressed = FALSE;
	long ticks;

	memset(&bot, 0, sizeof(bot));
	bot.link_index = (long)(link - bots_links_get(0));
	bot.link_until_tick = now_tick + BOTS_LINK_TICKS;
	support = floor_below(position.x, position.y, position.z + 0.01f, 0.1f);
	for (ticks = 0; ticks < 200; ticks++, now_tick++)
	{
		long below;

		if (!bots_follow_link(&bot, &position, &direction))
			return support;
		if (pressed && support != NONE)
		{
			up = 0.07f;
			support = NONE;
		}
		pressed = bot.link_jump_tick == now_tick;
		position.x += 0.075f * (real)cos(direction);
		position.y += 0.075f * (real)sin(direction);
		if (support != NONE)
		{
			support = floor_below(position.x, position.y, position.z + 0.01f, 0.1f);
			up = 0.0f;
			continue;
		}
		up -= 0.00357f;
		below = up < 0.0f ? floor_below(position.x, position.y, position.z, -up) : NONE;
		position.z += up;
		if (below != NONE)
		{
			position.z = floors[below].z;
			support = below;
		}
	}
	CHECK(FALSE, "the bot is at the link for ever");
	return NONE;
}

int main(int argc, char **argv)
{
	char const *case_name = argc > 1 ? argv[1] : "";

	/* floors joined by an edge are one piece: walked, by no link */
	CASE("joined")
	{
		add_floor(0, 0, 4, 4, 0, 0);
		add_floor(4, 0, 8, 4, 0, 1);
		find_links();
		CHECK(bots_links_count() == 0, "%ld links on one floor", bots_links_count());
		CHECK(!route(0, 1), "a link on the way over one floor");
		return 0;
	}
	/* a gap a player jumps is jumped, both ways, with a run; a wider not */
	CASE("gap")
	{
		struct bots_link *link;

		add_floor(0, 0, 4, 4, 0, 0);
		add_floor(5.7f, 0, 9, 4, 0, 0);
		add_floor(11.4f, 0, 14, 4, 0, 0);
		find_links();
		link = link_between(0, 1);
		CHECK(link && link->kind == _bots_link_jump, "a jump of 1.7 is not taken");
		CHECK(link->run.x < 3.2f && link->run_surface_index == 0, "a run from %.2f", link->run.x);
		CHECK(link_between(1, 0) != NULL, "not back again");
		CHECK(!link_between(1, 2) && !link_between(2, 1), "a jump of 2.4 is taken");
		return 0;
	}
	/* up as high as a player jumps, and down further */
	CASE("height")
	{
		struct bots_link *link;

		add_floor(0, 0, 4, 4, 0, 0);
		add_floor(4.1f, 0, 8, 4, 0.5f, 0);
		add_floor(8.1f, 0, 12, 4, 1.5f, 0);
		add_floor(12.1f, 0, 16, 4, -2.5f, 0);
		find_links();
		link = link_between(0, 1);
		CHECK(link && link->kind == _bots_link_jump, "a step of 0.5 is not jumped");
		link = link_between(1, 0);
		CHECK(link && link->kind == _bots_link_walk, "a step down is not walked");
		CHECK(!link_between(1, 2), "a wall of 1.0 is jumped");
		CHECK(link_between(2, 1) != NULL, "a drop of 1.0 is not taken");
		CHECK(!link_between(2, 3), "a drop of 4.0 is taken");
		return 0;
	}
	/* nothing through a wall */
	CASE("wall")
	{
		add_floor(0, 0, 4, 4, 0, 0);
		add_floor(5, 0, 9, 4, 0, 0);
		add_wall(4.4f, -1, -1, 4.6f, 5, 3);
		find_links();
		CHECK(bots_links_count() == 0, "%ld links through a wall", bots_links_count());
		return 0;
	}
	/* over several pieces, the first link of the shortest way */
	CASE("route")
	{
		struct bots_link *link;

		add_floor(0, 0, 4, 4, 0, 0);
		add_floor(5, 0, 9, 4, 0, 0);
		add_floor(10, 0, 14, 4, 0, 0);
		/* (a longer way round) */
		add_floor(0, 5, 4, 30, 0, 0);
		add_floor(5, 26, 14, 30, 0, 0);
		add_floor(10, 5, 14, 25, 0, 0);
		add_floor(60, 0, 64, 4, 0, 0);
		find_links();
		link = route(0, 2);
		CHECK(link && link->from_piece == bots_links.pieces[0] && link->to_piece == bots_links.pieces[1],
			"not by the short way");
		link = route(1, 2);
		CHECK(link && link->to_piece == bots_links.pieces[2], "not straight there");
		CHECK(!route(0, 0), "a link to where it is");
		CHECK(!route(0, 6), "a way to where none leads");
		CHECK(bots_links_reached((long)(link - bots_links_get(0)), 2) &&
			!bots_links_reached((long)(link - bots_links_get(0)), 1) &&
			!bots_links_reached((long)(link - bots_links_get(0)), NONE), "the far side not told from the near");
		return 0;
	}
	/* a way gone wrong is left for another, until it goes right */
	CASE("failures")
	{
		struct bots_link *first, *second;
		long tries;

		add_floor(0, 0, 4, 20, 0, 0);
		add_floor(5, 0, 9, 20, 0, 0);
		find_links();
		first = route(0, 1);
		CHECK(first != NULL, "no way");
		bots_links_done((long)(first - bots_links_get(0)), FALSE);
		second = route(0, 1);
		CHECK(second && second != first, "the way gone wrong again at once");
		bots_links_done((long)(first - bots_links_get(0)), TRUE);
		CHECK(route(0, 1) == first, "a way gone right is not taken again");
		for (tries = 0; tries < 100; tries++)
			bots_links_done((long)(first - bots_links_get(0)), FALSE);
		CHECK(first->failures <= 6, "%d failures counted", (int)first->failures);
		return 0;
	}
	/* a teleporter, from a stand that is a floor too small to go by */
	CASE("teleporter")
	{
		real_point3d from = at(3, 3, 0.05f), to = at(41, 1, 0);
		struct bots_link *link;

		add_floor(0, 0, 4, 4, 0, 0);
		add_floor(40, 0, 44, 4, 0, 0);
		find_links();
		CHECK(!route(0, 1), "a way before the teleporter");
		bots_links_add_teleporter(&from, 0, &to, 1);
		link = route(0, 1);
		CHECK(link && link->kind == _bots_link_teleporter, "the teleporter is not taken");
		CHECK(!route(1, 0), "back through it");
		bots_links_add_teleporter(&from, NONE, &to, 1);
		CHECK(bots_links_count() == 1, "a teleporter with no floor");
		return 0;
	}
	/* a big level's links are found a part at a call, all of them */
	CASE("a-part-at-a-call")
	{
		long index, calls;

		for (index = 0; index < 40; index++)
			add_floor((real)index * 5, 0, (real)index * 5 + 4, 12, 0, 0);
		calls = find_links();
		CHECK(calls >= 10, "all in %ld calls", calls);
		for (index = 0; index + 1 < 40; index++)
			CHECK(link_between(index, index + 1) && link_between(index + 1, index), "floor %ld is not linked", index);
		return 0;
	}
	/* a new level has none of the last one's */
	CASE("another-level")
	{
		add_floor(0, 0, 4, 4, 0, 0);
		add_floor(5, 0, 9, 4, 0, 0);
		find_links();
		CHECK(bots_links_count() > 0, "no links");
		bots_links_dispose();
		CHECK(bots_links_count() == 0 && !route(0, 1), "the last level's links are left");
		floor_count = 1;
		find_links();
		CHECK(bots_links_count() == 0, "links on one floor");
		return 0;
	}
	/* a player's run and jump over the widest gaps, up steps and down drops */
	CASE("over")
	{
		static struct { real gap, rise; } const ways[] = { { 0.5f, 0 }, { 1.0f, 0 }, { 1.5f, 0 }, { 1.9f, 0 },
			{ 1.6f, 0.45f }, { 1.9f, -1.0f }, { 0.05f, 0.5f }, { 0.05f, -2.0f } };
		long index;

		for (index = 0; index < (long)(sizeof(ways) / sizeof(ways[0])); index++)
		{
			struct bots_link *link;
			long landed;

			bots_links_dispose();
			floor_count = 0;
			add_floor(0, 0, 4, 4, 0, 0);
			add_floor(4 + ways[index].gap, 0, 9, 4, ways[index].rise, 0);
			find_links();
			link = link_between(0, 1);
			CHECK(link != NULL, "no way over %.2f, up %.2f", ways[index].gap, ways[index].rise);
			/* (a step's side stops the bot in the game, not here) */
			if (ways[index].gap < 0.3f && ways[index].rise > 0.0f)
				continue;
			landed = go_over(link);
			CHECK(landed == 1 && link->failures == 0, "over %.2f, up %.2f: came down on %ld", ways[index].gap,
				ways[index].rise, landed);
			CHECK(!bot.link_until_tick && !bot.path.valid, "still at the link");
		}
		CHECK(bots_globals.links_missed == 0, "%ld missed", bots_globals.links_missed);
		return 0;
	}
	/* a bot in the air as it comes to the edge does not press the jump */
	CASE("in-the-air")
	{
		real direction;
		real_point3d edge = at(4.0f, 2, 0.3f);

		add_floor(0, 0, 4, 4, 0, 0);
		add_floor(5.5f, 0, 9, 4, 0, 0);
		find_links();
		bot.link_index = (long)(link_between(0, 1) - bots_links_get(0));
		bot.link_until_tick = BOTS_LINK_TICKS;
		support = NONE;
		now_tick = 1;
		bots_follow_link(&bot, &edge, &direction);
		CHECK(!bot.link_jump_tick, "a jump from the air");
		support = 0;
		bots_follow_link(&bot, &edge, &direction);
		CHECK(bot.link_jump_tick == 1, "no jump from the edge");
		return 0;
	}
	/* a goal over a hole is the floor about it */
	CASE("a-hole-at-the-goal")
	{
		real_point3d middle = at(2, 2, 0);

		add_floor(2.6f, 0, 9, 4, 0, 0);
		CHECK(bots_set_objective_point(&bot, &middle), "nowhere to go");
		CHECK(bot.goal_surface_index == 0 && bot.goal_point.x > 2.6f && bot.goal_point.x < 3.2f, "to %.2f",
			bot.goal_point.x);
		middle.x = -5.0f;
		CHECK(!bots_set_objective_point(&bot, &middle), "a floor far off");
		return 0;
	}
	fprintf(stderr, "no case %s\n", case_name);
	return 2;
}
