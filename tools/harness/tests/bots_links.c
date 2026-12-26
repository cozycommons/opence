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
#define NUMBEROF(array) (sizeof(array) / sizeof((array)[0]))

typedef struct { real i, j; } real_vector2d;

enum { _collision_test_structure_bit, _collision_test_front_facing_surfaces_bit, _collision_test_back_facing_surfaces_bit };
enum { _collision_test_for_bipeds_dead_flags = 0xC0A0 };
enum { _collision_result_none, _collision_result_structure };

struct tag_block { long count; void *address; };
struct collision_result { short type; real t; real_point3d point; long surface_index; };
typedef struct { real_vector3d n; real d; } real_plane3d;
struct collision_plane { real_plane3d plane; long object_index; long surface_index; };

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
	collision->t = 1.0f;
	for (step = 0; step <= 200; step++)
	{
		real t = (real)step / 200.0f;
		real x = point->x + vector->i * t, y = point->y + vector->j * t, z = point->z + vector->k * t;

		for (index = 0; index < wall_count; index++)
		{
			struct wall const *w = &walls[index];

			if (x > w->x0 && x < w->x1 && y > w->y0 && y < w->y1 && z > w->z0 && z < w->z1)
			{
				collision->t = t;
				return TRUE;
			}
		}
	}
	if (vector->k < 0.0f && vector->i == 0.0f && vector->j == 0.0f &&
		(index = floor_below(point->x, point->y, point->z, -vector->k)) != NONE)
	{
		collision->type = _collision_result_structure;
		collision->t = (point->z - floors[index].z) / -vector->k;
		collision->point.x = point->x;
		collision->point.y = point->y;
		collision->point.z = floors[index].z;
		collision->surface_index = index;
		return TRUE;
	}
	return FALSE;
}

/* a player's body, its base that radius over the feet: against walls, the
sides of floors higher than the feet, and floors come down on */
static boolean body_in(real x, real y, real feet, real radius, real height)
{
	long index;

	for (index = 0; index < wall_count; index++)
	{
		struct wall const *w = &walls[index];

		if (x > w->x0 - radius && x < w->x1 + radius && y > w->y0 - radius && y < w->y1 + radius &&
			feet + 2.0f * radius + height > w->z0 && feet < w->z1)
		{
			return TRUE;
		}
	}
	for (index = 0; index < floor_count; index++)
	{
		struct floor const *f = &floors[index];

		if (x > f->x0 - radius && x < f->x1 + radius && y > f->y0 - radius && y < f->y1 + radius &&
			feet + 2.0f * radius + height > f->z - 0.1f && feet < f->z - 0.02f)
		{
			return TRUE;
		}
	}
	return FALSE;
}

static short collision_move_pill(unsigned long flags, real_point3d const *position, real_vector3d const *velocity,
	real height, real radius, long ignore_object_index, real_point3d *moved, real_vector3d *clipped,
	short maximum_count, struct collision_plane *planes)
{
	real feet = position->z - radius;
	long below;

	*moved = *position;
	*clipped = *velocity;
	if (body_in(position->x + velocity->i, position->y, feet, radius, height))
		clipped->i = 0.0f;
	moved->x += clipped->i;
	if (body_in(moved->x, position->y + velocity->j, feet, radius, height))
		clipped->j = 0.0f;
	moved->y += clipped->j;
	below = velocity->k < 0.0f ? floor_below(moved->x, moved->y, feet + 0.001f, 0.001f - velocity->k) : NONE;
	if (below == NONE)
	{
		if (velocity->k > 0.0f && body_in(moved->x, moved->y, feet + velocity->k, radius, height))
			clipped->k = 0.0f;
		moved->z += clipped->k;
		return 0;
	}
	moved->z = floors[below].z + radius;
	clipped->k = 0.0f;
	memset(planes, 0, sizeof(*planes));
	planes->plane.n.k = 1.0f;
	planes->object_index = NONE;
	planes->surface_index = below;
	return 1;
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

static struct bots_route way;
static long route_tick;

static boolean go(long from, long to, boolean far)
{
	real_point3d start = at((floors[from].x0 + floors[from].x1) / 2, (floors[from].y0 + floors[from].y1) / 2,
		floors[from].z);
	real_point3d goal = at((floors[to].x0 + floors[to].x1) / 2, (floors[to].y0 + floors[to].y1) / 2, floors[to].z);

	route_tick += 1000;
	return bots_links_route(from, &start, to, &goal, far, route_tick, &way);
}

static struct bots_link *route(long from, long to)
{
	return go(from, to, FALSE) ? bots_links_get(way.link_index) : NULL;
}

/* ---------- a bot over a link */

enum { _bots_goal_none, _bots_goal_objective };

#define BOTS_MAXIMUM 2
struct bots_bot
{
	long player_index, unit_index, link_index, link_until_tick, link_jump_tick, path_tick, goal_surface_index;
	boolean link_back;
	short link_backs;
	struct { boolean valid; } path;
	real yaw, pitch;
	boolean hunting;
	real_point3d goal_point, last_position;
};

static struct { long links_taken, links_missed; struct bots_bot bots[BOTS_MAXIMUM]; } bots_globals;
#define bot bots_globals.bots[0]
static long now_tick, support;
static struct { struct { real_vector3d translational_velocity; } object; } unit;

#define object_get(unit_index) (&unit)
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

#undef bot
#include "bots.inc"
#define bot bots_globals.bots[0]

/* the bot from the link's run on, as a player runs, jumps and falls (the
jump pressed goes up the tick after; 0.0104 faster a tick on the ground,
0.0013 in the air); the floor it comes down on */
static real_point3d last_at;
static long go_over_at(struct bots_link *link, real speed)
{
	real_vector3d *velocity = &unit.object.translational_velocity;
	real_point3d position = link->run;
	real direction;
	boolean pressed = FALSE;
	long ticks;

	memset(&bot, 0, sizeof(bot));
	memset(velocity, 0, sizeof(*velocity));
	velocity->i = speed;
	bot.link_index = (long)(link - bots_links_get(0));
	bot.link_until_tick = now_tick + BOTS_LINK_TICKS;
	support = floor_below(position.x, position.y, position.z + 0.01f, 0.1f);
	for (ticks = 0; ticks < 400; ticks++, now_tick++)
	{
		struct collision_plane plane;
		real_point3d base = position, moved;
		real_vector3d clipped;
		real x, y, change, most = support != NONE ? 0.0104f : 0.0013f;

		last_at = position;
		if (!bots_follow_link(&bot, &position, &direction))
			return support;
		x = 0.075f * link->pace * (real)cos(direction) - velocity->i;
		y = 0.075f * link->pace * (real)sin(direction) - velocity->j;
		change = (real)sqrt(x * x + y * y);
		if (change > most)
		{
			x *= most / change;
			y *= most / change;
		}
		velocity->i += x;
		velocity->j += y;
		velocity->k -= 0.00357f;
		if (pressed && support != NONE)
			velocity->k = 0.07f;
		pressed = bot.link_jump_tick == now_tick;
		base.z += 0.2f;
		support = collision_move_pill(0, &base, velocity, 0.3f, 0.2f, NONE, &moved, &clipped, 1, &plane) ?
			plane.surface_index : NONE;
		position = moved;
		position.z -= 0.2f;
		*velocity = clipped;
	}
	CHECK(FALSE, "the bot is at the link for ever");
	return NONE;
}

static long go_over(struct bots_link *link)
{
	return go_over_at(link, 0.0f);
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
		add_floor(11.7f, 0, 14, 4, 0, 0);
		find_links();
		link = link_between(0, 1);
		CHECK(link && link->kind == _bots_link_jump, "a jump of 1.7 is not taken");
		CHECK(link->run.x < 3.2f && link->run_surface_index == 0, "a run from %.2f", link->run.x);
		CHECK(link_between(1, 0) != NULL, "not back again");
		CHECK(!link_between(1, 2) && !link_between(2, 1), "a jump of 2.7 is taken");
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
		CHECK(!go(0, 0, FALSE), "a way to where it is");
		CHECK(!go(0, 6, FALSE), "a way to where none leads");
		link = link_between(1, 2);
		CHECK(bots_links_reached((long)(link - bots_links_get(0)), 2, &link->to) &&
			!bots_links_reached((long)(link - bots_links_get(0)), 1, &link->to) &&
			!bots_links_reached((long)(link - bots_links_get(0)), NONE, &link->to), "the far side not told from the near");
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
		CHECK(bots_links_count() > 2, "one way only");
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
		CHECK(!go(1, 0, FALSE), "back through it");
		CHECK((link->run.x - 3) * (link->run.x - 3) + (link->run.y - 3) * (link->run.y - 3) > 1.1f,
			"a run from %.2f %.2f: one just come out there is not taken again", link->run.x, link->run.y);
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
		static struct { real gap, rise; } const over[] = { { 0.5f, 0 }, { 1.0f, 0 }, { 1.5f, 0 }, { 1.9f, 0 },
			{ 1.6f, 0.45f }, { 1.9f, -1.0f }, { 0.05f, 0.5f }, { 0.05f, 0.3f }, { 1.2f, -2.0f } };
		long index;

		for (index = 0; index < (long)(sizeof(over) / sizeof(over[0])); index++)
		{
			struct bots_link *link;
			long landed;

			bots_links_dispose();
			floor_count = 0;
			add_floor(0, 0, 4, 4, 0, 0);
			add_floor(4 + over[index].gap, 0, 9, 4, over[index].rise, 0);
			find_links();
			link = link_between(0, 1);
			CHECK(link != NULL, "no way over %.2f, up %.2f", over[index].gap, over[index].rise);
			landed = go_over(link);
			CHECK(landed == 1 && link->failures == 0, "over %.2f, up %.2f: came down on %ld at %.2f, %.2f", over[index].gap,
				over[index].rise, landed, last_at.x, last_at.z);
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

		unit.object.translational_velocity.i = 0.075f;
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
	/* too slow at the edge (pushed there): back to the run's start, and over */
	CASE("another-run")
	{
		struct bots_link *link;
		real_point3d edge;
		real direction;

		add_floor(0, 0, 4, 4, 0, 0);
		add_floor(5.7f, 0, 9, 4, 0, 0);
		find_links();
		link = link_between(0, 1);
		bot.link_index = (long)(link - bots_links_get(0));
		bot.link_until_tick = BOTS_LINK_TICKS;
		support = 0;
		now_tick = 1;
		edge = at(3.95f, link->from.y, 0);
		bots_follow_link(&bot, &edge, &direction);
		CHECK(!bot.link_jump_tick && cos(direction) < -0.9f, "a jump from a stand, to %.2f", direction);
		CHECK(go_over_at(link, -0.05f) == 1, "not over from a run it began backwards");
		return 0;
	}
	/* a low wall is jumped, from as far before it as gets the feet over it; a
	higher not; nor a way through that is narrower than the body */
	CASE("low-wall")
	{
		static real const heights[] = { 0.2f, 0.35f, 0.5f };
		struct bots_link *link;
		long index;

		for (index = 0; index < 3; index++)
		{
			bots_links_dispose();
			floor_count = wall_count = 0;
			add_floor(0, 0, 4, 4, 0, 0);
			add_floor(4.2f, 0, 9, 4, 0, 0);
			add_wall(4.05f, -1, -1, 4.15f, 5, heights[index]);
			find_links();
			link = link_between(0, 1);
			CHECK(link && link->kind == _bots_link_jump, "a wall of %.2f is not jumped", heights[index]);
			CHECK(go_over(link) == 1 && link->failures == 0, "not over a wall of %.2f", heights[index]);
		}
		bots_links_dispose();
		walls[0].z1 = 0.8f;
		find_links();
		CHECK(bots_links_count() == 0, "a wall of 0.8 is jumped");
		bots_links_dispose();
		walls[0].z1 = 3;
		walls[0].y1 = 1.9f;
		add_wall(4.05f, 2.2f, -1, 4.15f, 5, 3);
		find_links();
		CHECK(bots_links_count() == 0, "a slit of 0.3 is gone through");
		bots_links_dispose();
		walls[0].y1 = 1.5f;
		walls[1].y0 = 2.5f;
		find_links();
		CHECK(link_between(0, 1) != NULL, "a gate of 1.0 is not gone through");
		return 0;
	}
	/* no way that ends under a roof lower than the body */
	CASE("head-room")
	{
		add_floor(0, 0, 4, 4, 0, 0);
		add_floor(4.2f, 0, 9, 4, 0, 0);
		add_wall(4.25f, -1, 0.5f, 10, 5, 3);
		find_links();
		CHECK(bots_links_count() == 0, "%ld ways in under the roof", bots_links_count());
		return 0;
	}
	/* no jump whose run something is in the way of, lower than the bot looks */
	CASE("run-up")
	{
		long index;

		add_floor(0, 0, 4, 4, 0, 0);
		add_floor(5.5f, 0, 9, 4, 0, 0);
		add_wall(3.3f, -1, -1, 3.4f, 5, 0.35f);
		find_links();
		for (index = 0; index < bots_links_count(); index++)
		{
			struct bots_link const *link = bots_links_get(index);

			CHECK(link->from.x < 3.3f || link->from.x > 5.0f || link->run.x > 3.3f, "a run into a low wall");
		}
		CHECK(link_between(1, 0) != NULL, "no jump from the other side");
		return 0;
	}
	/* down off a ledge to a floor below, at a pace it lands on it; and a way
	down on the same piece, but none for a low step */
	CASE("drop")
	{
		struct bots_link *link;
		long index, down = 0;

		add_floor(0, 0, 4, 4, 2, 0);
		add_floor(3, 0, 5.2f, 4, 0, 0);
		find_links();
		link = link_between(0, 1);
		CHECK(link && link->to.x > 4.3f, "no way down to the floor below");
		CHECK(link->pace < 1.0f, "off it at a full run");
		CHECK(go_over(link) == 1 && link->failures == 0, "not down on it");
		CHECK(!link_between(1, 0), "up 2.0");
		/* (a stair round from the one to the other) */
		bots_links_dispose();
		make_level();
		walkable[0] = walkable[1] = (byte)FLAG(6);
		edges[0].surface_indices[1] = 1;
		edges[0].edge_indices[1] = 4;
		edges[4].surface_indices[0] = NONE;
		while (!bots_links_find(&level, walkable, floor_count))
			;
		for (index = 0; index < bots_links_count(); index++)
		{
			link = bots_links_get(index);
			CHECK(link->from_piece == link->to_piece && link->from.z > link->to.z + 1.0f, "a short cut up");
			CHECK(!bots_links_reached(index, 0, &link->from) && bots_links_reached(index, 1, &link->to),
				"down before it is");
			down++;
		}
		CHECK(down > 0, "no short cut down on the same piece");
		return 0;
	}
	/* nothing landed on that a jump goes past, or beside */
	CASE("landing")
	{
		add_floor(0, 0, 4, 4, 0, 0);
		add_floor(6.35f, 0, 6.75f, 4, 0, 0);
		add_floor(0, 10, 4, 14, 0, 0);
		add_floor(5.5f, 10, 7.5f, 14, 0, 0);
		find_links();
		CHECK(!link_between(0, 1), "a jump to a rail 0.4 wide");
		CHECK(link_between(2, 3) != NULL, "no jump to a floor 2 wide");
		return 0;
	}
	/* a way too long for one search is gone a part at a time, by the shortest
	way to the goal and not towards it */
	CASE("a-part-of-the-way")
	{
		long index;

		for (index = 0; index < 30; index++)
			add_floor((real)index * 4, 0, (real)index * 4 + 4, 4, 0, index > 0);
		find_links();
		CHECK(go(0, 29, FALSE) && way.link_index == NONE, "no part of the way");
		CHECK(way.point.x > 14.0f && way.point.x < 24.0f && way.surface_index >= 3 && way.surface_index <= 6,
			"a part to %.2f, floor %ld", way.point.x, way.surface_index);
		CHECK(!go(0, 2, FALSE), "a part of a way that is near");
		CHECK(go(0, 29, TRUE) && !go(29, 29, TRUE), "a way far to where it is");
		return 0;
	}
	/* a ladder up to a floor beyond its top, or to a side of it; one bot at a
	time at its foot */
	CASE("ladder")
	{
		static real const tops[][4] = { { 4.3f, 0, 8, 4 }, { 3.3f, 2.5f, 4.5f, 4 } };
		long index;

		for (index = 0; index < 2; index++)
		{
			struct bots_link *link = NULL;
			real_point3d foot, high;
			real direction, up = index ? 1.0f : 0.0f;
			long at_link;

			bots_links_dispose();
			memset(&bots_globals, 0, sizeof(bots_globals));
			floor_count = 0;
			add_floor(0, 0, 4, 4, 0, 0);
			add_floor(tops[index][0], tops[index][1], tops[index][2], tops[index][3], 2, 0);
			make_level();
			/* (its face looks back over the floor: x 4.1, y 1.7 to 2.3) */
			surfaces[2].flags = (byte)FLAG(2);
			surfaces[2].first_edge_index = 8;
			vertices[8].point = at(4.1f, 1.7f, 0.1f);
			vertices[9].point = at(4.1f, 1.7f, 2.0f);
			vertices[10].point = at(4.1f, 2.3f, 2.0f);
			vertices[11].point = at(4.1f, 2.3f, 0.1f);
			for (at_link = 0; at_link < 4; at_link++)
			{
				struct collision_edge *edge = &edges[8 + at_link];

				edge->vertex_indices[0] = 8 + at_link;
				edge->vertex_indices[1] = 8 + (at_link + 1) % 4;
				edge->edge_indices[0] = 8 + (at_link + 1) % 4;
				edge->edge_indices[1] = NONE;
				edge->surface_indices[0] = 2;
				edge->surface_indices[1] = NONE;
			}
			walkable[2] = 0;
			level.surfaces.count = 3;
			level.edges.count = level.vertices.count = 12;
			while (!bots_links_find(&level, walkable, 3))
				;
			for (at_link = 0; at_link < bots_links_count(); at_link++)
			{
				if (bots_links_get(at_link)->kind == _bots_link_ladder)
					link = bots_links_get(at_link);
			}
			CHECK(link && link->to_surface_index == 1 && link->run_surface_index == 0, "%ld: no way up it", index);
			CHECK(fabs(link->facing) < 0.01f, "%ld: faced at %.2f", index, link->facing);
			bot.link_index = (long)(link - bots_links_get(0));
			bot.link_until_tick = now_tick + 300;
			support = NONE;
			foot = link->from;
			bot.yaw = 0.0f;
			foot.z += 0.8f;
			CHECK(bots_follow_link(&bot, &foot, &direction) && bot.pitch > 0.5f && fabs(direction) < 0.01f,
				"%ld: not into it looking up", index);
			high = foot;
			high.z = link->to.z - 0.2f;
			bots_follow_link(&bot, &high, &direction);
			CHECK((real)sin(direction) * up >= up * 0.5f && (index || fabs(direction) < 0.01f), "%ld: off it to %.2f", index,
				direction);
			/* (another come to its foot) */
			bots_globals.bots[1].link_index = bot.link_index;
			bot.last_position = foot;
			CHECK(bots_link_taken(&bots_globals.bots[1]), "%ld: two at its foot", index);
			bot.last_position.z = link->from.z + 1.2f;
			CHECK(!bots_link_taken(&bots_globals.bots[1]), "%ld: one at a time all the way up", index);
			bot.link_until_tick = 0;
			bot.last_position = foot;
			CHECK(!bots_link_taken(&bots_globals.bots[1]), "%ld: none on it", index);
		}
		return 0;
	}
	/* a floor is covered by what is over most of it, not over its middle */
	CASE("covered-floor")
	{
		real_point3d const corners[4] = { { 0, 0, 0 }, { 6, 0, 0 }, { 6, 4, 0 }, { 0, 4, 0 } }, middle = { 3, 2, 0 };

		CHECK(!bots_surface_covered(corners, 4, &middle), "covered by nothing");
		add_wall(1.4f, 0.9f, -1, 4.6f, 3.1f, 3);
		CHECK(!bots_surface_covered(corners, 4, &middle), "covered by a wall over 0.3 of it");
		add_wall(-1, -1, -1, 4, 5, 3);
		CHECK(bots_surface_covered(corners, 4, &middle), "open with a wall over 0.7 of it");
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
