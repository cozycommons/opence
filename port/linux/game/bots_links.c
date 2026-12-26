/*
BOTS_LINKS.C

The ways between the pieces of a level's floor, for the bots (bots.c). The
path searches (source/ai/path.c) go from a surface to the next across the
edge they share, and a level made for players is in pieces that share none:
Wizard's floor, its four side platforms and the middle one are reached by a
jump, and Derelict's two floors by its teleporters. A bot whose goal was on
another piece walked to below it and jumped at the wall.

The pieces are the walkable surfaces joined by their edges. A link leads
from the edge of one to the edge of another that a player's jump reaches, or
down onto a floor below, with nothing between; up a ladder; or through a
teleporter. The way to a goal is the shortest over the surfaces and the
links, found from the goal back to every surface, once for all the bots that
go there. A bot searches its path to the first link on it, or to a place
some way along it (a path search holds 1024 surfaces: half of those from base
to base on Blood Gulch ran out), and from there again.
*/

#include "cseries.h"
#include "physics/collision_bsp_definitions.h"
#include "physics/collision_features.h"
#include "physics/collisions.h"
#include "tag_files/tag_groups.h"

#include "bots_links.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* a player's jump: how high it gets with a little to spare; up at 0.07 units
a tick, falling 0.00357 faster each, a run of 0.075 forward (39 ticks in the
air over level ground); what it goes less than that, between the edges */
#define LINK_MAXIMUM_RISE 0.58f
#define LINK_MAXIMUM_OVER 0.63f
#define LINK_JUMP_UP 0.07f
#define LINK_JUMP_FALL 0.00357f
#define LINK_JUMP_RUN 0.075f
#define LINK_JUMP_QUICKENS 0.0104f
#define LINK_JUMP_SPARE 0.4f
#define LINK_MAXIMUM_GAP 3.0f
#define LINK_MAXIMUM_DROP 3.5f
/* a drop on the same piece: a short cut, from this height */
#define LINK_SHORT_CUT_DROP 1.0f
/* a floor this far down is come to by its middle, not by its edge below the
other's (a wall, or a ladder that catches it) */
#define LINK_DROP_CLEAR 0.6f
#define LINK_DROP_GAP 1.0f
/* a gap from this wide wants this much floor past where it is landed on */
#define LINK_LANDED_GAP 0.5f
#define LINK_LANDING 0.35f
/* the least a run is slowed */
#define LINK_LEAST_PACE 0.35f
/* a gap or a step walked over */
#define LINK_WALKED_GAP 0.3f
#define LINK_WALKED_RISE 0.15f
/* the run before a jump */
#define LINK_RUN 1.0f
#define LINK_RUN_UP 0.7f
/* the pieces too small to go by (the tops of posts), or too narrow (of
rails) */
#define LINK_MINIMUM_AREA 0.3f
#define LINK_MINIMUM_WIDTH 0.2f
/* the links kept from a piece to another, and how far apart */
#define LINKS_A_PAIR 4
#define LINK_SPACING 3.0f
#define MAXIMUM_LINKS 768
/* the places along a piece's edges looked from: how far apart, and the most
of an edge */
#define LINK_SAMPLE_SPACING 0.3f
#define LINK_EDGE_SAMPLES 48
/* how much is done at a call: so many lines tried in the level (about two
milliseconds of them), a tick of a flight counted as some of them */
#define LINK_WORK_A_CALL 3000
#define LINK_FLIGHT_TICK_WORK 3
/* a place's part done at once: a cell of those about it, or the way down */
#define LINK_SAMPLE_PARTS 10
/* how far inside its edge a place to stand on is */
#define LINK_INSIDE 0.15f
/* a player's body; how far before the edge the last of a jump's run is */
#define LINK_BODY_RADIUS 0.2f
#define LINK_BODY_HEIGHT 0.3f
#define LINK_FLIGHT_TICKS 120
#define LINK_LEAST_LEAP 0.2f
#define LINK_CELL LINK_MAXIMUM_GAP
#define LINK_CELLS 1024
/* a link gone wrong is taken for longer each time, up to this many */
#define LINK_MAXIMUM_FAILURES 6
#define LINK_FAILURE_COST 12.0f
/* a teleporter takes a player again only once they have been a unit from it
(game_engine_update_teleporter): the run to one is from past that */
#define LINK_TELEPORTER_RUN 1.4f
/* a ladder's surface leans no more than this from upright, and is this tall */
#define LINK_LADDER_LEAN 0.3f
#define LINK_SURFACE_CLIMBABLE_BIT 2
#define LINK_LADDER_HEIGHT 0.6f
#define MAXIMUM_LADDER_SURFACES 256
/* the ways kept (a goal each), how long one stands after a link or a
surface on it changed, and how far along it a bot searches its path */
#define MAXIMUM_WAYS 12
#define WAY_STALE_TICKS 150
#define WAY_PART 18.0f
#define WAY_PART_SURFACES 80
/* a goal this near on the same piece is searched for straight */
#define WAY_NEAR 14.0f
#define WAY_NEAR_HEIGHT 1.5f
/* how near a long edge's end the way goes over it */
#define WAY_EDGE_MARGIN 0.4f

struct bots_link_sample
{
	real_point3d point;
	/* a little inside the piece, to stand on */
	real_point3d inside;
	/* the way off the edge */
	real_vector2d out;
	long piece;
	long surface_index;
	long next;
};

struct bots_way_step
{
	real length;
	long surface_index;
};

/* a goal's way from every surface */
struct bots_way
{
	long goal_surface_index;
	/* the changes known when it was made, and when that was; when last used */
	long changes;
	long made_tick;
	long used_tick;
	/* a surface's length of the way from where it leaves it (REAL_MAX: none),
	that place, and the surface next (or the link: NONE - 1 - its index) */
	real *lengths;
	real_point3d *exits;
	long *nexts;
};

static struct
{
	boolean ready;
	struct collision_bsp const *bsp;
	byte const *walkable;
	/* each surface's piece (the first of its surfaces), NONE for one not
	walkable */
	long *pieces;
	long surface_count;
	struct bots_link_sample *samples;
	long sample_count;
	long sample_index;
	long sample_part;
	/* the next place to look at in that part; NONE at its start */
	long sample_to;
	/* done at this call */
	long work;
	long cells[LINK_CELLS];
	struct bots_link links[MAXIMUM_LINKS];
	long link_count;
	/* each surface's first link to it */
	long *links_to;
	/* the links' failures and the surfaces closed, counted */
	long changes;
	struct bots_way ways[MAXIMUM_WAYS];
	long way_count;
	/* the surfaces still to go on from, the shortest way first */
	struct bots_way_step *heap;
	long heap_count;
	long heap_size;
} bots_links;

static real link_distance(real_point3d const *a, real_point3d const *b)
{
	real x = a->x - b->x, y = a->y - b->y, z = a->z - b->z;

	return (real)sqrt(x * x + y * y + z * z);
}

static real link_distance2d(real_point3d const *a, real_point3d const *b)
{
	real x = a->x - b->x, y = a->y - b->y;

	return (real)sqrt(x * x + y * y);
}

static long link_cell(long x, long y)
{
	return (long)(((unsigned long)x * 73856093UL ^ (unsigned long)y * 19349663UL) % LINK_CELLS);
}

static long link_cell_coordinate(real value)
{
	return (long)floor(value / LINK_CELL);
}

static long link_piece_of(long *pieces, long surface_index)
{
	while (pieces[surface_index] != surface_index)
	{
		pieces[surface_index] = pieces[pieces[surface_index]];
		surface_index = pieces[surface_index];
	}
	return surface_index;
}

void bots_links_dispose(void)
{
	long index;

	for (index = 0; index < bots_links.way_count; index++)
	{
		free(bots_links.ways[index].lengths);
		free(bots_links.ways[index].exits);
		free(bots_links.ways[index].nexts);
	}
	free(bots_links.heap);
	free(bots_links.links_to);
	free(bots_links.pieces);
	free(bots_links.samples);
	memset(&bots_links, 0, sizeof(bots_links));
}

/* the surface's middle and area, from its ring of edges */
static real link_surface_area(struct collision_bsp const *bsp, long surface_index, real_point3d *middle)
{
	struct collision_surface const *surface = TAG_BLOCK_GET_ELEMENT(&bsp->surfaces, surface_index,
		struct collision_surface);
	real_point3d first = { 0.0f, 0.0f, 0.0f }, previous = { 0.0f, 0.0f, 0.0f };
	real_point3d normal = { 0.0f, 0.0f, 0.0f };
	long edge_index = surface->first_edge_index, count = 0;

	middle->x = middle->y = middle->z = 0.0f;
	do
	{
		struct collision_edge const *edge;
		struct collision_vertex const *vertex;
		boolean right;

		if (edge_index < 0 || edge_index >= bsp->edges.count)
			break;
		edge = TAG_BLOCK_GET_ELEMENT(&bsp->edges, edge_index, struct collision_edge);
		right = edge->surface_indices[1] == surface_index;
		if (edge->vertex_indices[right] < 0 || edge->vertex_indices[right] >= bsp->vertices.count)
			break;
		vertex = TAG_BLOCK_GET_ELEMENT(&bsp->vertices, edge->vertex_indices[right], struct collision_vertex);
		middle->x += vertex->point.x;
		middle->y += vertex->point.y;
		middle->z += vertex->point.z;
		if (!count)
			first = vertex->point;
		else
		{
			real ax = previous.x - first.x, ay = previous.y - first.y, az = previous.z - first.z;
			real bx = vertex->point.x - first.x, by = vertex->point.y - first.y, bz = vertex->point.z - first.z;

			normal.x += ay * bz - az * by;
			normal.y += az * bx - ax * bz;
			normal.z += ax * by - ay * bx;
		}
		previous = vertex->point;
		count++;
		edge_index = edge->edge_indices[right];
	} while (edge_index != surface->first_edge_index && count < 64);
	if (count < 3)
		return 0.0f;
	middle->x /= (real)count;
	middle->y /= (real)count;
	middle->z /= (real)count;
	return 0.5f * (real)sqrt(normal.x * normal.x + normal.y * normal.y + normal.z * normal.z);
}

/* the level way off an edge, away from the surface's middle */
static void link_edge_out(real_point3d const *a, real_point3d const *b, real_point3d const *middle, real_vector2d *out)
{
	real x = b->y - a->y, y = a->x - b->x;
	real length = (real)sqrt(x * x + y * y);

	if (x * (middle->x - a->x) + y * (middle->y - a->y) > 0.0f)
		length = -length;
	out->i = length ? x / length : 0.0f;
	out->j = length ? y / length : 0.0f;
}

/* the walkable surface on one side alone of the edge, NONE for an edge
inside a piece or between walls */
static long link_border_surface(struct collision_edge const *edge, byte const *walkable, long surface_count)
{
	long side, found = NONE;

	for (side = 0; side < 2; side++)
	{
		long surface_index = edge->surface_indices[side];

		if (surface_index < 0 || surface_index >= surface_count || !TEST_FLAG(walkable[surface_index], 6))
			continue;
		if (found != NONE)
			return NONE;
		found = surface_index;
	}
	return found;
}

/* the pieces, and the places along their edges; FALSE without memory */
static boolean links_prepare(struct collision_bsp const *bsp, byte const *walkable, long walkable_count)
{
	real *areas, *borders;
	real_point3d middle;
	long index, pass;

	bots_links.bsp = bsp;
	bots_links.walkable = walkable;
	bots_links.surface_count = MIN(bsp->surfaces.count, walkable_count);
	bots_links.pieces = (long *)malloc((size_t)(bots_links.surface_count + 1) * sizeof(long));
	bots_links.links_to = (long *)malloc((size_t)(bots_links.surface_count + 1) * sizeof(long));
	areas = (real *)calloc((size_t)(bots_links.surface_count + 1) * 2, sizeof(real));
	borders = areas + bots_links.surface_count + 1;
	if (!bots_links.pieces || !bots_links.links_to || !areas)
	{
		free(areas);
		return FALSE;
	}
	for (index = 0; index < bots_links.surface_count; index++)
	{
		bots_links.pieces[index] = index;
		bots_links.links_to[index] = NONE;
	}
	for (index = 0; index < bsp->edges.count; index++)
	{
		struct collision_edge const *edge = TAG_BLOCK_GET_ELEMENT(&bsp->edges, index, struct collision_edge);
		long a = edge->surface_indices[0], b = edge->surface_indices[1];

		if (a >= 0 && a < bots_links.surface_count && b >= 0 && b < bots_links.surface_count &&
			TEST_FLAG(walkable[a], 6) && TEST_FLAG(walkable[b], 6))
		{
			bots_links.pieces[link_piece_of(bots_links.pieces, a)] = link_piece_of(bots_links.pieces, b);
		}
	}
	for (index = 0; index < bots_links.surface_count; index++)
	{
		if (TEST_FLAG(walkable[index], 6))
		{
			bots_links.pieces[index] = link_piece_of(bots_links.pieces, index);
			areas[bots_links.pieces[index]] += link_surface_area(bsp, index, &middle);
		}
	}
	for (index = 0; index < bsp->edges.count; index++)
	{
		struct collision_edge const *edge = TAG_BLOCK_GET_ELEMENT(&bsp->edges, index, struct collision_edge);
		long surface_index = link_border_surface(edge, walkable, bots_links.surface_count);

		if (surface_index != NONE && edge->vertex_indices[0] >= 0 && edge->vertex_indices[0] < bsp->vertices.count &&
			edge->vertex_indices[1] >= 0 && edge->vertex_indices[1] < bsp->vertices.count)
		{
			borders[bots_links.pieces[surface_index]] += link_distance(
				&TAG_BLOCK_GET_ELEMENT(&bsp->vertices, edge->vertex_indices[0], struct collision_vertex)->point,
				&TAG_BLOCK_GET_ELEMENT(&bsp->vertices, edge->vertex_indices[1], struct collision_vertex)->point);
		}
	}
	/* (a piece's width: twice its area for the length round it) */
	for (index = 0; index < bots_links.surface_count; index++)
	{
		if (2.0f * areas[index] < LINK_MINIMUM_WIDTH * borders[index])
			areas[index] = 0.0f;
	}
	/* (counted, then made) */
	for (pass = 0; pass < 2; pass++)
	{
		long count = 0;

		for (index = 0; index < bsp->edges.count; index++)
		{
			struct collision_edge const *edge = TAG_BLOCK_GET_ELEMENT(&bsp->edges, index, struct collision_edge);
			long surface_index = link_border_surface(edge, walkable, bots_links.surface_count);
			real_point3d const *a, *b;
			long steps, step;

			if (surface_index == NONE || areas[bots_links.pieces[surface_index]] < LINK_MINIMUM_AREA ||
				edge->vertex_indices[0] < 0 || edge->vertex_indices[0] >= bsp->vertices.count ||
				edge->vertex_indices[1] < 0 || edge->vertex_indices[1] >= bsp->vertices.count)
			{
				continue;
			}
			a = &TAG_BLOCK_GET_ELEMENT(&bsp->vertices, edge->vertex_indices[0], struct collision_vertex)->point;
			b = &TAG_BLOCK_GET_ELEMENT(&bsp->vertices, edge->vertex_indices[1], struct collision_vertex)->point;
			steps = (long)(link_distance(a, b) / LINK_SAMPLE_SPACING) + 1;
			steps = MIN(steps, LINK_EDGE_SAMPLES);
			if (pass)
				link_surface_area(bsp, surface_index, &middle);
			for (step = 0; step < steps; step++, count++)
			{
				real along = ((real)step + 0.5f) / (real)steps, in;
				struct bots_link_sample *sample;
				long cell;

				if (!pass)
					continue;
				sample = &bots_links.samples[count];
				sample->point.x = a->x + (b->x - a->x) * along;
				sample->point.y = a->y + (b->y - a->y) * along;
				sample->point.z = a->z + (b->z - a->z) * along;
				in = MIN(0.5f, LINK_INSIDE / MAX(link_distance(&sample->point, &middle), 0.01f));
				sample->inside.x = sample->point.x + (middle.x - sample->point.x) * in;
				sample->inside.y = sample->point.y + (middle.y - sample->point.y) * in;
				sample->inside.z = sample->point.z + (middle.z - sample->point.z) * in;
				link_edge_out(a, b, &middle, &sample->out);
				sample->piece = bots_links.pieces[surface_index];
				sample->surface_index = surface_index;
				cell = link_cell(link_cell_coordinate(sample->point.x), link_cell_coordinate(sample->point.y));
				sample->next = bots_links.cells[cell];
				bots_links.cells[cell] = count;
			}
		}
		if (!pass)
		{
			bots_links.samples = (struct bots_link_sample *)malloc((size_t)(count + 1) * sizeof(*bots_links.samples));
			if (!bots_links.samples)
				break;
			bots_links.sample_count = count;
			bots_links.sample_to = NONE;
			for (index = 0; index < LINK_CELLS; index++)
				bots_links.cells[index] = NONE;
		}
	}
	free(areas);
	return bots_links.samples != NULL;
}

/* the part of the way between the two points up to the first of the level on
it: 1 for none */
static real link_way_clear(real_point3d const *from, real_point3d const *to)
{
	struct collision_result collision;
	real_vector3d vector;

	bots_links.work++;
	vector.i = to->x - from->x;
	vector.j = to->y - from->y;
	vector.k = to->z - from->z;
	return collision_test_vector(FLAG(_collision_test_structure_bit) |
		FLAG(_collision_test_front_facing_surfaces_bit) | FLAG(_collision_test_back_facing_surfaces_bit),
		from, &vector, NONE, &collision) ? MIN(collision.t, 0.999f) : 1.0f;
}

/* whether the level is between the two points */
static boolean link_blocked(real_point3d const *from, real_point3d const *to)
{
	return link_way_clear(from, to) < 1.0f;
}

/* the same for a player's body: the line, and a hand's breadth to either side
(Chiron's walls have slits); no further than the first of the lines blocked
where only that is asked */
#define LINK_BODY_HALF 0.17f
static real link_body_way_clear(real_point3d const *from, real_point3d const *to, boolean whole)
{
	real x = to->x - from->x, y = to->y - from->y;
	real length = MAX((real)sqrt(x * x + y * y), 0.01f), clear = link_way_clear(from, to);
	long side;

	x *= LINK_BODY_HALF / length;
	y *= LINK_BODY_HALF / length;
	for (side = -1; side <= 1 && (whole || clear >= 1.0f); side += 2)
	{
		real_point3d a = *from, b = *to;
		real beside;

		a.x -= y * (real)side;
		a.y += x * (real)side;
		b.x -= y * (real)side;
		b.y += x * (real)side;
		beside = link_way_clear(&a, &b);
		clear = MIN(clear, beside);
	}
	return clear;
}

static boolean link_body_blocked(real_point3d const *from, real_point3d const *to)
{
	return link_body_way_clear(from, to, FALSE) < 1.0f;
}

/* the ticks until a jump is that high */
static real link_ticks_up(real height)
{
	return (LINK_JUMP_UP - (real)sqrt(MAX(LINK_JUMP_UP * LINK_JUMP_UP - 2.0f * LINK_JUMP_FALL * height, 0.0f))) /
		LINK_JUMP_FALL;
}

/* whether a player gets over: up from the one, across that far above the
higher (the feet; and the head), and down on the other */
#define LINK_HEAD 0.55f
static boolean link_clear(struct bots_link_sample const *from, struct bots_link_sample const *to, real above)
{
	real_point3d up = from->inside, over = to->inside;
	real_point3d start = from->inside, end = to->inside;

	start.z += 0.05f;
	end.z += 0.05f;
	up.z = over.z = MAX(from->inside.z, to->inside.z) + above;
	if (link_body_blocked(&up, &over))
		return FALSE;
	up.z += LINK_HEAD;
	over.z += LINK_HEAD;
	return !link_blocked(&start, &up) && !link_body_blocked(&up, &over) && !link_blocked(&over, &end);
}

/* how high a player jumps to get over what is between the two, feet and head,
at the least; and how far before the edge the jump is made, to be that high
where it stands. FALSE for higher than they jump, or no room above */
static boolean link_over(struct bots_link_sample const *from, struct bots_link_sample const *to, real *leap)
{
	real gap = link_distance2d(&from->inside, &to->inside);
	real least = MAX(to->inside.z - from->inside.z, 0.0f) + 0.05f, height, before = gap;

	for (height = least; height <= LINK_MAXIMUM_OVER; height += 0.1f)
	{
		real_point3d a = from->inside, b = to->inside;
		real_point3d start = from->inside, end = to->inside;
		real wall;

		start.z += 0.05f;
		end.z += 0.05f;
		a.z = b.z = from->inside.z + height;
		wall = link_body_way_clear(&a, &b, TRUE);
		if (wall < 1.0f)
		{
			before = MIN(before, wall * gap);
			continue;
		}
		a.z += LINK_HEAD;
		b.z += LINK_HEAD;
		if (link_blocked(&start, &a) || link_body_blocked(&a, &b) || link_blocked(&b, &end))
			return FALSE;
		*leap = MAX(LINK_JUMP_RUN * link_ticks_up(height) + LINK_BODY_RADIUS + LINK_INSIDE - before, LINK_LEAST_LEAP);
		return TRUE;
	}
	return FALSE;
}

/* the walkable surface under a point (at most that far), and the place on
it; NONE for none, or another first */
static long link_floor_below(real_point3d const *point, real reach, real_point3d *floor)
{
	struct collision_result collision;
	real_vector3d down = { 0.0f, 0.0f, 0.0f };

	bots_links.work++;
	down.k = -reach;
	if (!collision_test_vector(FLAG(_collision_test_structure_bit) | FLAG(_collision_test_front_facing_surfaces_bit),
		point, &down, NONE, &collision) || collision.type != _collision_result_structure ||
		collision.surface_index < 0 || collision.surface_index >= bots_links.surface_count ||
		!TEST_FLAG(bots_links.walkable[collision.surface_index], 6))
	{
		return NONE;
	}
	*floor = collision.point;
	return collision.surface_index;
}

/* the link's run: back from the edge, on the same piece's floor, as far as
there is room, straight or a little to a side */
static void link_set_run(struct bots_link *link, struct bots_link_sample const *from)
{
	static real const backs[][2] = { { 1.0f, 0.0f }, { 1.0f, 0.6f }, { 1.0f, -0.6f }, { 0.6f, 0.0f }, { 0.6f, 0.4f },
		{ 0.6f, -0.4f } };
	real x = link->to.x - link->from.x, y = link->to.y - link->from.y;
	real length = (real)sqrt(x * x + y * y);
	real_point3d chest = from->inside;
	long index;

	link->run = from->inside;
	link->run_surface_index = from->surface_index;
	if (link->kind != _bots_link_jump || length < 0.01f)
		return;
	x *= MAX(LINK_RUN, link->leap + LINK_RUN_UP) / length;
	y *= MAX(LINK_RUN, link->leap + LINK_RUN_UP) / length;
	chest.z += 0.5f;
	for (index = 0; index < (long)NUMBEROF(backs); index++)
	{
		real_point3d start = chest, floor;
		long surface_index;

		start.x -= x * backs[index][0] - y * backs[index][1];
		start.y -= y * backs[index][0] + x * backs[index][1];
		if (link_blocked(&chest, &start))
			continue;
		surface_index = link_floor_below(&start, 1.0f, &floor);
		if (surface_index != NONE && bots_links.pieces[surface_index] == link->from_piece)
		{
			link->run = floor;
			link->run_surface_index = surface_index;
			return;
		}
	}
}

/* whether the floor a jump or a drop comes down on goes on a little past
there, and to both sides */
static boolean link_landing(real_point3d const *from, real_point3d const *to)
{
	real x = to->x - from->x, y = to->y - from->y;
	real length = MAX((real)sqrt(x * x + y * y), 0.01f);
	long side;

	x /= length;
	y /= length;
	for (side = -1; side <= 1; side++)
	{
		real past = side ? 0.0f : LINK_LANDING, beside = (real)side * LINK_BODY_HALF;
		real_point3d place = *to, floor;

		place.x += x * past - y * beside;
		place.y += y * past + x * beside;
		place.z += 0.4f;
		if (link_floor_below(&place, 0.8f, &floor) == NONE)
			return FALSE;
	}
	return TRUE;
}

/* how wide a gap a player's jump goes over to a floor that much higher */
static real link_maximum_gap(real rise)
{
	real square = LINK_JUMP_UP * LINK_JUMP_UP - 2.0f * LINK_JUMP_FALL * rise;
	real ticks = (LINK_JUMP_UP + (real)sqrt(MAX(square, 0.0f))) / LINK_JUMP_FALL;

	return MIN(LINK_JUMP_RUN * ticks - LINK_JUMP_SPARE, LINK_MAXIMUM_GAP);
}

/* whether a player's body, moved as the game moves one, lands on the piece the
link leads to: jumped or walked off where a bot is to, at the run's speed */
static boolean link_flown(struct bots_link const *link)
{
	real x = link->to.x - link->run.x, y = link->to.y - link->run.y;
	real length = MAX((real)sqrt(x * x + y * y), 0.01f);
	/* (how far off the jump, along the run) */
	real run = link_distance2d(&link->run, &link->from) - link->leap;
	boolean running = link->kind == _bots_link_jump;
	real_point3d position = link->run;
	real_vector3d velocity;
	real speed = 0.0f;
	long tick;

	x /= length;
	y /= length;
	position.z += LINK_BODY_RADIUS + 0.02f;
	velocity.i = velocity.j = velocity.k = 0.0f;
	for (tick = 0; tick < LINK_FLIGHT_TICKS && position.z > MIN(link->to.z, link->run.z) - 0.5f; tick++)
	{
		struct collision_plane planes[16];
		real_point3d moved;
		real_vector3d clipped;
		short count = collision_move_pill(_collision_test_for_bipeds_dead_flags, &position, &velocity, LINK_BODY_HEIGHT,
			LINK_BODY_RADIUS, NONE, &moved, &clipped, (short)NUMBEROF(planes), planes), index;

		position = moved;
		bots_links.work += LINK_FLIGHT_TICK_WORK;
		/* (on the ground its legs take it on; in the air, only what it has) */
		if (running || (count && link->kind != _bots_link_jump && position.z - LINK_BODY_RADIUS > link->from.z - 0.1f))
		{
			speed = MIN(speed + LINK_JUMP_QUICKENS, LINK_JUMP_RUN * link->pace);
			clipped.i = x * speed;
			clipped.j = y * speed;
		}
		if (running && link_distance2d(&position, &link->run) >= run)
		{
			running = FALSE;
			clipped.k = LINK_JUMP_UP + LINK_JUMP_FALL;
		}
		velocity = clipped;
		velocity.k -= LINK_JUMP_FALL;
		for (index = 0; index < count; index++)
		{
			long surface_index = planes[index].surface_index;

			if (planes[index].plane.n.k > 0.6f && planes[index].object_index == NONE && surface_index >= 0 &&
				surface_index < bots_links.surface_count && bots_links.pieces[surface_index] == link->to_piece &&
				fabs(position.z - LINK_BODY_RADIUS - link->to.z) < 0.5f)
			{
				return TRUE;
			}
		}
	}
	return FALSE;
}

/* a link's place in the list: a new one, or an old one near it that costs
more; NULL when there is none, or the old one is as good */
static struct bots_link *link_place(long from_piece, long to_piece, real_point3d const *from, real cost)
{
	long index, pair = 0;

	for (index = 0; index < bots_links.link_count; index++)
	{
		struct bots_link *link = &bots_links.links[index];

		if (link->from_piece != from_piece || link->to_piece != to_piece || link->kind >= _bots_link_teleporter)
			continue;
		if (link_distance(&link->from, from) < LINK_SPACING)
			return cost < link->cost - 0.01f ? link : NULL;
		pair++;
	}
	return (pair < LINKS_A_PAIR || from_piece == to_piece) && bots_links.link_count < MAXIMUM_LINKS ?
		&bots_links.links[bots_links.link_count] : NULL;
}

static void link_set(struct bots_link *place, short kind, struct bots_link_sample const *from, long to_piece,
	long to_surface_index, real_point3d const *to, real cost, real leap)
{
	struct bots_link made, *link = &made;

	memset(link, 0, sizeof(*link));
	link->kind = kind;
	link->from_piece = from->piece;
	link->to_piece = to_piece;
	link->from = from->point;
	link->to = *to;
	link->to_surface_index = to_surface_index;
	link->cost = cost;
	link->pace = 1.0f;
	link->leap = leap;
	/* (as far as it goes until it has come down to there; over a level gap,
	or a wall, at a run) */
	if (from->point.z - to->z > (kind == _bots_link_jump ? LINK_DROP_CLEAR : LINK_WALKED_RISE))
	{
		real up = kind == _bots_link_jump ? LINK_JUMP_UP : 0.0f;
		real ticks = (up + (real)sqrt(MAX(up * up + 2.0f * LINK_JUMP_FALL * (from->point.z - to->z), 0.0f))) / LINK_JUMP_FALL;
		real pace = (link_distance2d(&from->point, to) + 0.35f) / MAX(LINK_JUMP_RUN * ticks, 0.01f);

		link->pace = MIN(MAX(pace, LINK_LEAST_PACE), 1.0f);
	}
	link_set_run(link, from);
	if ((kind == _bots_link_jump || link->pace < 1.0f) && !link_flown(link))
		return;
	if (place == &bots_links.links[bots_links.link_count])
		bots_links.link_count++;
	*place = made;
}

/* the links from one place to the other pieces' edges near it, of one of the
nine cells about it: the next to go on from when that is all for this call,
NONE once it is done */
static long links_from_sample(struct bots_link_sample const *from, long part, long index)
{
	long x = link_cell_coordinate(from->point.x) + part / 3 - 1, y = link_cell_coordinate(from->point.y) + part % 3 - 1;

	if (index == NONE)
		index = bots_links.cells[link_cell(x, y)];
	for (; index != NONE && bots_links.work < LINK_WORK_A_CALL; index = bots_links.samples[index].next)
	{
		struct bots_link_sample const *to = &bots_links.samples[index];
		real gap, rise, cost, leap = LINK_LEAST_LEAP;
		boolean jumped;
		struct bots_link *link;

		if (to->piece == from->piece || link_cell_coordinate(to->point.x) != x ||
			link_cell_coordinate(to->point.y) != y)
		{
			continue;
		}
		gap = link_distance2d(&from->point, &to->point);
		rise = to->point.z - from->point.z;
		if (rise > LINK_MAXIMUM_RISE || rise < -LINK_MAXIMUM_DROP || gap > link_maximum_gap(rise) ||
			(rise < -LINK_DROP_CLEAR && gap < LINK_DROP_GAP))
		{
			continue;
		}
		jumped = gap > LINK_WALKED_GAP || rise > LINK_WALKED_RISE;
		cost = gap + 3.0f * MAX(rise, 0.0f) + 0.5f * MAX(-rise, 0.0f) + (jumped ? 1.0f : 0.0f);
		link = link_place(from->piece, to->piece, &from->point, cost);
		if (!link)
			continue;
		/* (over a low wall: jumped) */
		if (!jumped && !link_clear(from, to, LINK_WALKED_RISE))
		{
			jumped = TRUE;
			cost += 1.0f;
		}
		if ((gap < LINK_LANDED_GAP || link_landing(&from->point, &to->inside)) &&
			(jumped ? link_over(from, to, &leap) : link_clear(from, to, 0.4f)))
		{
			link_set(link, jumped ? _bots_link_jump : _bots_link_walk, from, to->piece, to->surface_index,
				&to->inside, cost, leap);
		}
	}
	return index;
}

/* the link from one place on an edge down onto the floor below it, walked
off: to another piece, or a short cut to its own */
static void link_down(struct bots_link_sample const *from)
{
	static real const offs[] = { 0.45f, 0.9f, 1.4f };
	real_point3d start = from->inside;
	long index;

	start.z += 0.4f;
	for (index = 0; index < (long)NUMBEROF(offs); index++)
	{
		real_point3d off = from->point, floor, low = from->inside, low_off;
		struct bots_link *link;
		long surface_index;
		boolean jumped;
		real drop, cost, leap = LINK_LEAST_LEAP;

		off.x += from->out.i * offs[index];
		off.y += from->out.j * offs[index];
		off.z += 0.4f;
		if (link_body_blocked(&start, &off))
			return;
		surface_index = link_floor_below(&off, LINK_MAXIMUM_DROP + 0.4f, &floor);
		if (surface_index == NONE)
			continue;
		drop = from->point.z - floor.z;
		if (!link_landing(&from->point, &floor))
			continue;
		if (drop < (bots_links.pieces[surface_index] == from->piece ? LINK_SHORT_CUT_DROP : LINK_WALKED_RISE))
			return;
		/* (over a rail: jumped, further out) */
		low.z += LINK_WALKED_RISE;
		low_off = off;
		low_off.z = low.z;
		jumped = link_blocked(&low, &low_off);
		if (jumped)
		{
			struct bots_link_sample over = *from;

			over.inside = off;
			over.inside.z = from->inside.z;
			if (index < 2 || !link_over(from, &over, &leap))
				continue;
		}
		cost = offs[index] + 0.5f * drop + (jumped ? 1.5f : 0.5f);
		link = link_place(from->piece, bots_links.pieces[surface_index], &from->point, cost);
		if (link)
		{
			link_set(link, jumped ? _bots_link_jump : _bots_link_walk, from, bots_links.pieces[surface_index],
				surface_index, &floor, cost, leap);
		}
		return;
	}
}

/* ---------- ladders */

/* a climbable surface: its middle, its lowest and highest, and the level way
out from its face */
struct bots_ladder
{
	real_point3d middle;
	real low, high;
	real_vector2d out;
};

/* FALSE for a surface not a ladder's */
static boolean link_ladder(long surface_index, struct bots_ladder *ladder)
{
	struct collision_surface const *surface = TAG_BLOCK_GET_ELEMENT(&bots_links.bsp->surfaces, surface_index,
		struct collision_surface);
	real_point3d corners[8];
	real_vector3d normal = { 0.0f, 0.0f, 0.0f };
	long edge_index = surface->first_edge_index, count = 0, index;
	real length;

	if (!TEST_FLAG(surface->flags, LINK_SURFACE_CLIMBABLE_BIT))
		return FALSE;
	do
	{
		struct collision_edge const *edge;
		boolean right;

		if (edge_index < 0 || edge_index >= bots_links.bsp->edges.count)
			return FALSE;
		edge = TAG_BLOCK_GET_ELEMENT(&bots_links.bsp->edges, edge_index, struct collision_edge);
		right = edge->surface_indices[1] == surface_index;
		if (edge->vertex_indices[right] < 0 || edge->vertex_indices[right] >= bots_links.bsp->vertices.count)
			return FALSE;
		corners[count++] = TAG_BLOCK_GET_ELEMENT(&bots_links.bsp->vertices, edge->vertex_indices[right],
			struct collision_vertex)->point;
		edge_index = edge->edge_indices[right];
	} while (edge_index != surface->first_edge_index && count < (long)NUMBEROF(corners));
	if (count < 3)
		return FALSE;
	memset(ladder, 0, sizeof(*ladder));
	ladder->low = REAL_MAX;
	ladder->high = -REAL_MAX;
	for (index = 0; index < count; index++)
	{
		real_point3d const *a = &corners[index], *b = &corners[(index + 1) % count];

		normal.i += (a->y - b->y) * (a->z + b->z);
		normal.j += (a->z - b->z) * (a->x + b->x);
		normal.k += (a->x - b->x) * (a->y + b->y);
		ladder->middle.x += a->x / (real)count;
		ladder->middle.y += a->y / (real)count;
		ladder->middle.z += a->z / (real)count;
		ladder->low = MIN(ladder->low, a->z);
		ladder->high = MAX(ladder->high, a->z);
	}
	length = (real)sqrt(normal.i * normal.i + normal.j * normal.j);
	if (length < 0.001f || fabs(normal.k) > LINK_LADDER_LEAN * length)
		return FALSE;
	ladder->out.i = normal.i / length;
	ladder->out.j = normal.j / length;
	return TRUE;
}

/* a place on a walkable floor beside the ladder at a height: before it,
beyond its top, or to a side */
static long link_ladder_floor(struct bots_ladder const *ladder, real height, real out, real side, real reach,
	real_point3d *floor)
{
	real_point3d face = ladder->middle, start;

	face.x += ladder->out.i * 0.3f;
	face.y += ladder->out.j * 0.3f;
	face.z = height + 0.4f;
	start = face;
	start.x += ladder->out.i * (out - 0.3f) - ladder->out.j * side;
	start.y += ladder->out.j * (out - 0.3f) + ladder->out.i * side;
	return link_blocked(&face, &start) ? NONE : link_floor_below(&start, 0.4f + reach, floor);
}

/* the links up the level's ladders, a ladder of several surfaces one over
another climbed on to each floor beside it */
static void links_find_ladders(void)
{
	static struct bots_ladder ladders[MAXIMUM_LADDER_SURFACES];
	static real const outs[] = { 0.35f, 0.6f, 0.9f };
	static real const tops[][2] = { { -0.5f, 0.0f }, { -0.9f, 0.0f }, { 0.1f, 0.7f }, { 0.1f, -0.7f } };
	long count = 0, index, other;

	for (index = 0; index < bots_links.surface_count && count < MAXIMUM_LADDER_SURFACES; index++)
	{
		if (link_ladder(index, &ladders[count]))
			count++;
	}
	for (index = 0; index < count; index++)
	{
		struct bots_ladder const *foot = &ladders[index];
		struct bots_link_sample from;
		real_point3d back;
		real top = foot->high;
		long step, back_surface_index;

		memset(&from, 0, sizeof(from));
		from.surface_index = NONE;
		for (step = 0; step < (long)NUMBEROF(outs) && from.surface_index == NONE; step++)
			from.surface_index = link_ladder_floor(foot, foot->low, outs[step], 0.0f, 0.8f, &from.inside);
		if (from.surface_index == NONE)
			continue;
		from.piece = bots_links.pieces[from.surface_index];
		/* (come to from a little way back, where one waits its turn) */
		back = from.inside;
		back_surface_index = link_ladder_floor(foot, from.inside.z, 1.0f, 0.0f, 0.8f, &back);
		if (back_surface_index == NONE || bots_links.pieces[back_surface_index] != from.piece)
		{
			back = from.inside;
			back_surface_index = from.surface_index;
		}
		/* (up over the surfaces that go on from it) */
		for (;;)
		{
			long next = NONE, exit;

			for (exit = 0; exit < (long)NUMBEROF(tops) && top - foot->low >= LINK_LADDER_HEIGHT; exit++)
			{
				real_point3d floor;
				long surface_index = link_ladder_floor(foot, top, tops[exit][0], tops[exit][1], 1.0f, &floor);
				struct bots_link *link;

				if (surface_index == NONE || floor.z < from.inside.z + LINK_LADDER_HEIGHT ||
					bots_links.link_count >= MAXIMUM_LINKS)
				{
					continue;
				}
				link = &bots_links.links[bots_links.link_count++];
				memset(link, 0, sizeof(*link));
				link->kind = _bots_link_ladder;
				link->from_piece = from.piece;
				link->to_piece = bots_links.pieces[surface_index];
				link->from = from.inside;
				link->run = back;
				link->run_surface_index = back_surface_index;
				link->to = floor;
				link->to_surface_index = surface_index;
				link->facing = (real)atan2(-foot->out.j, -foot->out.i);
				link->cost = 1.0f + 1.5f * (floor.z - from.inside.z);
				link->pace = 1.0f;
				break;
			}
			for (other = 0; other < count && next == NONE; other++)
			{
				struct bots_ladder const *above = &ladders[other];

				if (above->high > top + 0.05f && above->low < top + 0.2f &&
					above->out.i * foot->out.i + above->out.j * foot->out.j > 0.95f &&
					link_distance2d(&above->middle, &foot->middle) < 0.4f)
				{
					next = other;
				}
			}
			if (next == NONE)
				break;
			top = ladders[next].high;
		}
	}
}

static void link_set_next_to(long link_index)
{
	struct bots_link *link = &bots_links.links[link_index];

	link->next_to = bots_links.links_to[link->to_surface_index];
	bots_links.links_to[link->to_surface_index] = link_index;
}

boolean bots_links_find(struct collision_bsp const *bsp, byte const *walkable, long walkable_count)
{
	long count;

	bots_links.work = 0;
	if (bots_links.ready)
		return TRUE;
	if (!bots_links.pieces)
	{
		/* (without memory, no links: the bots go as they did) */
		if (!links_prepare(bsp, walkable, walkable_count))
		{
			bots_links_dispose();
			bots_links.ready = TRUE;
			return TRUE;
		}
		return FALSE;
	}
	while (bots_links.work < LINK_WORK_A_CALL && bots_links.sample_index < bots_links.sample_count)
	{
		struct bots_link_sample const *from = &bots_links.samples[bots_links.sample_index];

		if (bots_links.sample_part < LINK_SAMPLE_PARTS - 1)
			bots_links.sample_to = links_from_sample(from, bots_links.sample_part, bots_links.sample_to);
		else
			link_down(from);
		if (bots_links.sample_to != NONE)
			break;
		if (++bots_links.sample_part >= LINK_SAMPLE_PARTS)
		{
			bots_links.sample_part = 0;
			bots_links.sample_index++;
		}
		/* (each looks through its cells, whatever it tries) */
		bots_links.work++;
	}
	if (bots_links.sample_index < bots_links.sample_count)
		return FALSE;
	links_find_ladders();
	for (count = 0; count < bots_links.link_count; count++)
		link_set_next_to(count);
	bots_links.ready = TRUE;
	return TRUE;
}

/* the surface, or that of the edge nearest the point where it is not
walkable, or alone (a flag's stand); NONE for none near */
static long links_stand_in(long surface_index, real_point3d const *point)
{
	real nearest = 1.5f;
	long index, alone = NONE;

	if (surface_index < 0 || surface_index >= bots_links.surface_count)
		return NONE;
	if (TEST_FLAG(bots_links.walkable[surface_index], 6))
	{
		for (index = 0; index < bots_links.link_count; index++)
		{
			if (bots_links.links[index].from_piece == bots_links.pieces[surface_index] ||
				bots_links.links[index].to_piece == bots_links.pieces[surface_index])
			{
				return surface_index;
			}
		}
	}
	if (TEST_FLAG(bots_links.walkable[surface_index], 6))
		alone = surface_index;
	surface_index = NONE;
	for (index = 0; index < bots_links.sample_count; index++)
	{
		real distance = link_distance(&bots_links.samples[index].point, point);

		if (distance < nearest && TEST_FLAG(bots_links.walkable[bots_links.samples[index].surface_index], 6))
		{
			nearest = distance;
			surface_index = bots_links.samples[index].surface_index;
		}
	}
	return surface_index == NONE ? alone : surface_index;
}

void bots_links_add_teleporter(real_point3d const *from, long from_surface_index, real_point3d const *to,
	long to_surface_index)
{
	struct bots_link *link;
	long near_from = links_stand_in(from_surface_index, from), near_to = links_stand_in(to_surface_index, to), around;
	real_point3d chest = *from;

	if (!bots_links.ready || !bots_links.pieces || bots_links.link_count >= MAXIMUM_LINKS ||
		from_surface_index < 0 || from_surface_index >= bots_links.surface_count ||
		to_surface_index < 0 || to_surface_index >= bots_links.surface_count)
	{
		return;
	}
	if (near_from == NONE)
		near_from = from_surface_index;
	if (near_to == NONE)
		near_to = to_surface_index;
	link = &bots_links.links[bots_links.link_count];
	memset(link, 0, sizeof(*link));
	link->kind = _bots_link_teleporter;
	link->from_piece = bots_links.pieces[near_from];
	link->to_piece = bots_links.pieces[near_to];
	link->from = link->run = *from;
	link->run_surface_index = near_from;
	link->to = *to;
	link->to_surface_index = near_to;
	link->cost = 2.0f;
	link->pace = 1.0f;
	/* (from a place clear of it, for a bot that has just come out there) */
	chest.z += 0.4f;
	for (around = 0; around < 16; around++)
	{
		real angle = (real)around * 3.14159265f / 8.0f;
		real_point3d place = chest, floor;
		long surface_index;

		place.x += (real)cos(angle) * LINK_TELEPORTER_RUN;
		place.y += (real)sin(angle) * LINK_TELEPORTER_RUN;
		if (link_blocked(&chest, &place))
			continue;
		surface_index = link_floor_below(&place, 1.0f, &floor);
		if (surface_index != NONE && bots_links.pieces[surface_index] == link->from_piece)
		{
			link->run = floor;
			link->run_surface_index = surface_index;
			break;
		}
	}
	link_set_next_to(bots_links.link_count++);
	bots_links_changed();
}

/* ---------- the way to a goal */

static void way_heap_add(real length, long surface_index)
{
	long at;

	if (bots_links.heap_count >= bots_links.heap_size)
		return;
	for (at = bots_links.heap_count++; at > 0 && bots_links.heap[(at - 1) / 2].length > length; at = (at - 1) / 2)
		bots_links.heap[at] = bots_links.heap[(at - 1) / 2];
	bots_links.heap[at].length = length;
	bots_links.heap[at].surface_index = surface_index;
}

static struct bots_way_step way_heap_take(void)
{
	struct bots_way_step first = bots_links.heap[0], last = bots_links.heap[--bots_links.heap_count];
	long at = 0;

	for (;;)
	{
		long below = at * 2 + 1;

		if (below + 1 < bots_links.heap_count && bots_links.heap[below + 1].length < bots_links.heap[below].length)
			below++;
		if (below >= bots_links.heap_count || bots_links.heap[below].length >= last.length)
			break;
		bots_links.heap[at] = bots_links.heap[below];
		at = below;
	}
	bots_links.heap[at] = last;
	return first;
}

static void way_reach(struct bots_way *way, long surface_index, real_point3d const *exit, long next, real length)
{
	if (length >= way->lengths[surface_index])
		return;
	way->lengths[surface_index] = length;
	way->exits[surface_index] = *exit;
	way->nexts[surface_index] = next;
	way_heap_add(length, surface_index);
}

/* the way over a surface's edges to the surfaces beside it, from where it
leaves the surface */
static void way_over_edges(struct bots_way *way, long surface_index)
{
	struct collision_bsp const *bsp = bots_links.bsp;
	long first = TAG_BLOCK_GET_ELEMENT(&bsp->surfaces, surface_index, struct collision_surface)->first_edge_index;
	real_point3d const *exit = &way->exits[surface_index];
	long edge_index = first, count = 0;

	do
	{
		struct collision_edge const *edge;
		real_point3d const *a, *b;
		real_point3d over;
		boolean right;
		long beside;
		real length, along;

		if (edge_index < 0 || edge_index >= bsp->edges.count)
			return;
		edge = TAG_BLOCK_GET_ELEMENT(&bsp->edges, edge_index, struct collision_edge);
		right = edge->surface_indices[1] == surface_index;
		edge_index = edge->edge_indices[right];
		beside = edge->surface_indices[!right];
		if (beside < 0 || beside >= bots_links.surface_count || !TEST_FLAG(bots_links.walkable[beside], 6) ||
			edge->vertex_indices[0] < 0 || edge->vertex_indices[0] >= bsp->vertices.count ||
			edge->vertex_indices[1] < 0 || edge->vertex_indices[1] >= bsp->vertices.count)
		{
			continue;
		}
		a = &TAG_BLOCK_GET_ELEMENT(&bsp->vertices, edge->vertex_indices[0], struct collision_vertex)->point;
		b = &TAG_BLOCK_GET_ELEMENT(&bsp->vertices, edge->vertex_indices[1], struct collision_vertex)->point;
		length = link_distance(a, b);
		along = 0.5f;
		if (length > 2.0f * WAY_EDGE_MARGIN)
		{
			along = ((exit->x - a->x) * (b->x - a->x) + (exit->y - a->y) * (b->y - a->y) +
				(exit->z - a->z) * (b->z - a->z)) / (length * length);
			along = MAX(along, WAY_EDGE_MARGIN / length);
			along = MIN(along, 1.0f - WAY_EDGE_MARGIN / length);
		}
		over.x = a->x + (b->x - a->x) * along;
		over.y = a->y + (b->y - a->y) * along;
		over.z = a->z + (b->z - a->z) * along;
		way_reach(way, beside, &over, surface_index, way->lengths[surface_index] + link_distance(&over, exit));
	} while (edge_index != first && ++count < 64);
}

/* the way to the surface from every other, over their edges and the links;
an old one's place when they are all in use. NULL without memory */
static struct bots_way *way_to(long goal_surface_index, real_point3d const *goal, long now)
{
	struct bots_way *way = NULL;
	long index;

	for (index = 0; index < bots_links.way_count; index++)
	{
		struct bots_way *other = &bots_links.ways[index];

		if (other->goal_surface_index == goal_surface_index)
		{
			way = other;
			way->used_tick = now;
			if (way->changes == bots_links.changes || (now >= way->made_tick && now < way->made_tick + WAY_STALE_TICKS))
				return way;
			break;
		}
		if (!way || other->used_tick < way->used_tick)
			way = other;
	}
	if (index >= bots_links.way_count && bots_links.way_count < MAXIMUM_WAYS)
	{
		size_t count = (size_t)bots_links.surface_count;

		way = &bots_links.ways[bots_links.way_count];
		way->lengths = (real *)malloc(count * sizeof(real));
		way->exits = (real_point3d *)malloc(count * sizeof(real_point3d));
		way->nexts = (long *)malloc(count * sizeof(long));
		if (!bots_links.heap)
		{
			bots_links.heap_size = bots_links.surface_count * 8;
			bots_links.heap = (struct bots_way_step *)malloc((size_t)bots_links.heap_size * sizeof(*bots_links.heap));
		}
		if (!way->lengths || !way->exits || !way->nexts || !bots_links.heap)
		{
			free(way->lengths);
			free(way->exits);
			free(way->nexts);
			memset(way, 0, sizeof(*way));
			return NULL;
		}
		bots_links.way_count++;
	}
	way->goal_surface_index = goal_surface_index;
	way->changes = bots_links.changes;
	way->made_tick = way->used_tick = now;
	for (index = 0; index < bots_links.surface_count; index++)
		way->lengths[index] = REAL_MAX;
	bots_links.heap_count = 0;
	way_reach(way, goal_surface_index, goal, NONE, 0.0f);
	while (bots_links.heap_count > 0)
	{
		struct bots_way_step step = way_heap_take();

		if (step.length > way->lengths[step.surface_index])
			continue;
		way_over_edges(way, step.surface_index);
		for (index = bots_links.links_to[step.surface_index]; index != NONE; index = bots_links.links[index].next_to)
		{
			struct bots_link const *link = &bots_links.links[index];

			way_reach(way, link->run_surface_index, &link->run, NONE - 1 - index, step.length + link->cost +
				link_distance(&link->to, &way->exits[step.surface_index]) + LINK_FAILURE_COST * (real)link->failures);
		}
	}
	return way;
}

boolean bots_links_route(long surface_index, real_point3d const *point, long goal_surface_index,
	real_point3d const *goal, boolean far, long now, struct bots_route *route)
{
	struct bots_way const *way;
	real_point3d const *at = point;
	real length = 0.0f;
	long count;

	if (!bots_links.ready || !bots_links.pieces)
		return FALSE;
	surface_index = links_stand_in(surface_index, point);
	goal_surface_index = links_stand_in(goal_surface_index, goal);
	if (surface_index == NONE || goal_surface_index == NONE || surface_index == goal_surface_index ||
		(!far && bots_links.pieces[surface_index] == bots_links.pieces[goal_surface_index] &&
			link_distance(point, goal) < WAY_NEAR && fabs(point->z - goal->z) < WAY_NEAR_HEIGHT))
	{
		return FALSE;
	}
	way = way_to(goal_surface_index, goal, now);
	if (!way || way->lengths[surface_index] >= REAL_MAX)
		return FALSE;
	for (count = 0; surface_index != goal_surface_index && count < WAY_PART_SURFACES && length < WAY_PART; count++)
	{
		long next = way->nexts[surface_index];

		length += link_distance(at, &way->exits[surface_index]);
		at = &way->exits[surface_index];
		route->point = *at;
		if (next < NONE)
		{
			route->link_index = NONE - 1 - next;
			route->surface_index = surface_index;
			return TRUE;
		}
		surface_index = next;
	}
	route->link_index = NONE;
	route->surface_index = surface_index;
	return surface_index != goal_surface_index;
}

void bots_links_changed(void)
{
	bots_links.changes++;
}

struct bots_link *bots_links_get(long link_index)
{
	return link_index >= 0 && link_index < bots_links.link_count ? &bots_links.links[link_index] : NULL;
}

boolean bots_links_reached(long link_index, long surface_index, real_point3d const *position)
{
	struct bots_link const *link = bots_links_get(link_index);

	/* (a short cut down on its own piece: once it is down) */
	return link && surface_index >= 0 && surface_index < bots_links.surface_count &&
		bots_links.pieces[surface_index] == link->to_piece &&
		(link->to_piece != link->from_piece || fabs(position->z - link->to.z) < 0.5f);
}

void bots_links_done(long link_index, boolean arrived)
{
	struct bots_link *link = bots_links_get(link_index);
	short failures = link ? link->failures : 0;

	if (!link)
		return;
	link->failures = arrived ? 0 : (short)MIN(link->failures + 1, LINK_MAXIMUM_FAILURES);
	if (link->failures != failures)
		bots_links_changed();
}

long bots_links_count(void)
{
	return bots_links.link_count;
}
