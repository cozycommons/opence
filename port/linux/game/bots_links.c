/*
BOTS_LINKS.C

The ways between the pieces of a level's floor, for the bots (bots.c). The
path searches (source/ai/path.c) go from a surface to the next across the
edge they share, and a level made for players is in pieces that share none:
Wizard's floor, its four side platforms and the middle one are reached by a
jump, and Derelict's two floors by its teleporters. A bot whose goal was on
another piece walked to below it and jumped at the wall.

The pieces are the walkable surfaces joined by their edges. A link leads
from the edge of one to the edge of another that a player's jump or step
down reaches, with nothing between, or through a teleporter. The way to a
goal is the shortest over the links; the bot searches its path to the first
of them, takes it, and searches again.
*/

#include "cseries.h"
#include "physics/collision_bsp_definitions.h"
#include "physics/collisions.h"
#include "tag_files/tag_groups.h"

#include "bots_links.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* a player's jump: how high it gets with a little to spare, and how far it
goes over level ground (a run of 0.075 units a tick, 39 ticks in the air) */
#define LINK_MAXIMUM_RISE 0.58f
#define LINK_MAXIMUM_GAP 2.0f
#define LINK_MAXIMUM_DROP 3.5f
/* a gap or a step walked over */
#define LINK_WALKED_GAP 0.3f
#define LINK_WALKED_RISE 0.15f
/* the run before a jump */
#define LINK_RUN 1.0f
/* the pieces too small to go by (the tops of posts) */
#define LINK_MINIMUM_AREA 0.3f
/* the links kept from a piece to another, and how far apart */
#define LINKS_A_PAIR 4
#define LINK_SPACING 3.0f
#define MAXIMUM_LINKS 768
/* the places along a piece's edges looked from: how far apart, and the most
of an edge */
#define LINK_SAMPLE_SPACING 0.3f
#define LINK_EDGE_SAMPLES 48
/* the places looked from at each call */
#define LINK_SAMPLES_A_CALL 192
#define LINK_CELL LINK_MAXIMUM_GAP
#define LINK_CELLS 1024
/* a link gone wrong is taken for longer each time, up to this many */
#define LINK_MAXIMUM_FAILURES 6
#define LINK_FAILURE_COST 12.0f

struct bots_link_sample
{
	real_point3d point;
	/* a little inside the piece, to stand on */
	real_point3d inside;
	long piece;
	long surface_index;
	long next;
};

static struct
{
	boolean ready;
	/* each surface's piece (the first of its surfaces), NONE for one not
	walkable */
	long *pieces;
	long surface_count;
	struct bots_link_sample *samples;
	long sample_count;
	long sample_index;
	long cells[LINK_CELLS];
	struct bots_link links[MAXIMUM_LINKS];
	long link_count;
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
	real *areas;
	real_point3d middle;
	long index, pass;

	bots_links.surface_count = MIN(bsp->surfaces.count, walkable_count);
	bots_links.pieces = (long *)malloc((size_t)(bots_links.surface_count + 1) * sizeof(long));
	areas = (real *)calloc((size_t)(bots_links.surface_count + 1), sizeof(real));
	if (!bots_links.pieces || !areas)
	{
		free(areas);
		return FALSE;
	}
	for (index = 0; index < bots_links.surface_count; index++)
		bots_links.pieces[index] = index;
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
				in = MIN(0.5f, 0.15f / MAX(link_distance(&sample->point, &middle), 0.01f));
				sample->inside.x = sample->point.x + (middle.x - sample->point.x) * in;
				sample->inside.y = sample->point.y + (middle.y - sample->point.y) * in;
				sample->inside.z = sample->point.z + (middle.z - sample->point.z) * in;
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
			for (index = 0; index < LINK_CELLS; index++)
				bots_links.cells[index] = NONE;
		}
	}
	free(areas);
	return bots_links.samples != NULL;
}

/* whether the level is between the two points */
static boolean link_blocked(real_point3d const *from, real_point3d const *to)
{
	struct collision_result collision;
	real_vector3d vector;

	vector.i = to->x - from->x;
	vector.j = to->y - from->y;
	vector.k = to->z - from->z;
	return collision_test_vector(FLAG(_collision_test_structure_bit) |
		FLAG(_collision_test_front_facing_surfaces_bit) | FLAG(_collision_test_back_facing_surfaces_bit),
		from, &vector, NONE, &collision);
}

/* whether a player gets over: up from the one, across above the higher, and
down on the other */
static boolean link_clear(struct bots_link_sample const *from, struct bots_link_sample const *to)
{
	real_point3d up = from->inside, over = to->inside;
	real_point3d start = from->inside, end = to->inside;

	start.z += 0.05f;
	end.z += 0.05f;
	up.z = over.z = MAX(from->inside.z, to->inside.z) + 0.4f;
	return !link_blocked(&start, &up) && !link_blocked(&up, &over) && !link_blocked(&over, &end);
}

/* the link's run: back from the edge, on the same piece's floor */
static void link_set_run(struct bots_link *link, struct bots_link_sample const *from)
{
	real x = link->to.x - link->from.x, y = link->to.y - link->from.y;
	real length = (real)sqrt(x * x + y * y);
	struct collision_result collision;
	real_vector3d down = { 0.0f, 0.0f, -1.0f };
	real_point3d start = from->inside, from_up = from->inside;

	link->run = from->inside;
	link->run_surface_index = from->surface_index;
	if (link->kind != _bots_link_jump || length < 0.01f)
		return;
	start.x -= x / length * LINK_RUN;
	start.y -= y / length * LINK_RUN;
	start.z += 0.5f;
	from_up.z += 0.5f;
	if (link_blocked(&from_up, &start))
		return;
	if (collision_test_vector(FLAG(_collision_test_structure_bit) | FLAG(_collision_test_front_facing_surfaces_bit),
		&start, &down, NONE, &collision) && collision.type == _collision_result_structure &&
		collision.surface_index >= 0 && collision.surface_index < bots_links.surface_count &&
		bots_links.pieces[collision.surface_index] == link->from_piece)
	{
		link->run = collision.point;
		link->run_surface_index = collision.surface_index;
	}
}

/* the links from one place to the other pieces' edges near it */
static void links_from_sample(struct bots_link_sample const *from)
{
	long cell_x = link_cell_coordinate(from->point.x), cell_y = link_cell_coordinate(from->point.y);
	long x, y;

	for (x = cell_x - 1; x <= cell_x + 1; x++)
	{
		for (y = cell_y - 1; y <= cell_y + 1; y++)
		{
			long index;

			for (index = bots_links.cells[link_cell(x, y)]; index != NONE; index = bots_links.samples[index].next)
			{
				struct bots_link_sample const *to = &bots_links.samples[index];
				real gap, rise, cost;
				long other, pair = 0, replaced = NONE;
				struct bots_link *link;

				if (to->piece == from->piece || link_cell_coordinate(to->point.x) != x ||
					link_cell_coordinate(to->point.y) != y)
				{
					continue;
				}
				gap = link_distance2d(&from->point, &to->point);
				rise = to->point.z - from->point.z;
				if (gap > LINK_MAXIMUM_GAP || rise > LINK_MAXIMUM_RISE || rise < -LINK_MAXIMUM_DROP)
					continue;
				cost = gap + 3.0f * MAX(rise, 0.0f) + 0.5f * MAX(-rise, 0.0f);
				if (gap > LINK_WALKED_GAP || rise > LINK_WALKED_RISE)
					cost += 1.0f;
				for (other = 0; other < bots_links.link_count; other++)
				{
					link = &bots_links.links[other];
					if (link->from_piece != from->piece || link->to_piece != to->piece)
						continue;
					pair++;
					if (link_distance(&link->from, &from->point) < LINK_SPACING)
					{
						replaced = other;
						break;
					}
				}
				if (replaced == NONE ? pair >= LINKS_A_PAIR || bots_links.link_count >= MAXIMUM_LINKS :
					cost >= bots_links.links[replaced].cost - 0.01f)
				{
					continue;
				}
				if (!link_clear(from, to))
					continue;
				link = &bots_links.links[replaced == NONE ? bots_links.link_count++ : replaced];
				memset(link, 0, sizeof(*link));
				link->kind = gap > LINK_WALKED_GAP || rise > LINK_WALKED_RISE ? _bots_link_jump : _bots_link_walk;
				link->from_piece = from->piece;
				link->to_piece = to->piece;
				link->from = from->point;
				link->to = to->inside;
				link->cost = cost;
				link_set_run(link, from);
			}
		}
	}
}

boolean bots_links_find(struct collision_bsp const *bsp, byte const *walkable, long walkable_count)
{
	long count;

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
	for (count = 0; count < LINK_SAMPLES_A_CALL && bots_links.sample_index < bots_links.sample_count; count++)
		links_from_sample(&bots_links.samples[bots_links.sample_index++]);
	bots_links.ready = bots_links.sample_index >= bots_links.sample_count;
	return bots_links.ready;
}

/* the piece of the surface, or of the edge nearest the point where the
surface is of none (a flag's stand) */
static long links_piece(long surface_index, real_point3d const *point)
{
	real nearest = 1.5f;
	long index, piece = NONE;

	if (surface_index < 0 || surface_index >= bots_links.surface_count)
		return NONE;
	/* (a surface not walkable is alone in its own) */
	for (index = 0; index < bots_links.link_count; index++)
	{
		if (bots_links.links[index].from_piece == bots_links.pieces[surface_index] ||
			bots_links.links[index].to_piece == bots_links.pieces[surface_index])
		{
			return bots_links.pieces[surface_index];
		}
	}
	for (index = 0; index < bots_links.sample_count; index++)
	{
		real distance = link_distance(&bots_links.samples[index].point, point);

		if (distance < nearest)
		{
			nearest = distance;
			piece = bots_links.samples[index].piece;
		}
	}
	return piece;
}

void bots_links_add_teleporter(real_point3d const *from, long from_surface_index, real_point3d const *to,
	long to_surface_index)
{
	struct bots_link *link;

	if (!bots_links.ready || !bots_links.pieces || bots_links.link_count >= MAXIMUM_LINKS ||
		from_surface_index < 0 || from_surface_index >= bots_links.surface_count ||
		to_surface_index < 0 || to_surface_index >= bots_links.surface_count)
	{
		return;
	}
	link = &bots_links.links[bots_links.link_count];
	memset(link, 0, sizeof(*link));
	link->kind = _bots_link_teleporter;
	link->from_piece = links_piece(from_surface_index, from);
	link->to_piece = links_piece(to_surface_index, to);
	if (link->from_piece == NONE)
		link->from_piece = bots_links.pieces[from_surface_index];
	if (link->to_piece == NONE)
		link->to_piece = bots_links.pieces[to_surface_index];
	link->from = link->run = *from;
	link->run_surface_index = from_surface_index;
	link->to = *to;
	link->cost = 2.0f;
	bots_links.link_count++;
}

long bots_links_route(long surface_index, real_point3d const *point, long goal_surface_index,
	real_point3d const *goal)
{
	static real distances[MAXIMUM_LINKS];
	static short firsts[MAXIMUM_LINKS];
	static boolean closed[MAXIMUM_LINKS];
	long piece, goal_piece, index, best = NONE;
	real best_distance = REAL_MAX;

	if (!bots_links.ready || bots_links.link_count <= 0)
		return NONE;
	piece = links_piece(surface_index, point);
	goal_piece = links_piece(goal_surface_index, goal);
	if (piece == NONE || goal_piece == NONE || piece == goal_piece)
		return NONE;
	for (index = 0; index < bots_links.link_count; index++)
	{
		struct bots_link const *link = &bots_links.links[index];

		closed[index] = FALSE;
		firsts[index] = (short)index;
		distances[index] = link->from_piece != piece ? REAL_MAX :
			link_distance(point, &link->run) + link->cost + LINK_FAILURE_COST * (real)link->failures;
	}
	/* (from the end of a link to the start of the next, across the piece) */
	for (;;)
	{
		long nearest = NONE;
		struct bots_link const *link;

		for (index = 0; index < bots_links.link_count; index++)
		{
			if (!closed[index] && distances[index] < REAL_MAX &&
				(nearest == NONE || distances[index] < distances[nearest]))
			{
				nearest = index;
			}
		}
		if (nearest == NONE || distances[nearest] >= best_distance)
			break;
		closed[nearest] = TRUE;
		link = &bots_links.links[nearest];
		if (link->to_piece == goal_piece && distances[nearest] + link_distance(&link->to, goal) < best_distance)
		{
			best_distance = distances[nearest] + link_distance(&link->to, goal);
			best = firsts[nearest];
		}
		for (index = 0; index < bots_links.link_count; index++)
		{
			struct bots_link const *next = &bots_links.links[index];
			real distance;

			if (closed[index] || next->from_piece != link->to_piece)
				continue;
			distance = distances[nearest] + link_distance(&link->to, &next->run) + next->cost +
				LINK_FAILURE_COST * (real)next->failures;
			if (distance < distances[index])
			{
				distances[index] = distance;
				firsts[index] = firsts[nearest];
			}
		}
	}
	return best;
}

struct bots_link *bots_links_get(long link_index)
{
	return link_index >= 0 && link_index < bots_links.link_count ? &bots_links.links[link_index] : NULL;
}

boolean bots_links_reached(long link_index, long surface_index)
{
	struct bots_link const *link = bots_links_get(link_index);

	return link && surface_index >= 0 && surface_index < bots_links.surface_count &&
		bots_links.pieces[surface_index] == link->to_piece;
}

void bots_links_done(long link_index, boolean arrived)
{
	struct bots_link *link = bots_links_get(link_index);

	if (link)
		link->failures = arrived ? 0 : (short)MIN(link->failures + 1, LINK_MAXIMUM_FAILURES);
}

long bots_links_count(void)
{
	return bots_links.link_count;
}
