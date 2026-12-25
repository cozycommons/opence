/* bots_links.h: the ways between the pieces of a level's floor (port/linux/game/bots_links.c) */
#ifndef HALO_BOTS_LINKS_H
#define HALO_BOTS_LINKS_H

struct collision_bsp;

/* how a bot goes over a link */
enum
{
	/* walked: a step down, or none */
	_bots_link_walk = 0,
	_bots_link_jump,
	_bots_link_teleporter,
};

struct bots_link
{
	short kind;
	/* the pieces it leaves and reaches */
	long from_piece;
	long to_piece;
	/* where it leaves the one (an edge, or a teleporter), and comes down on
	the other */
	real_point3d from;
	real_point3d to;
	/* a place to take a run from, and its surface */
	real_point3d run;
	long run_surface_index;
	/* what it costs, in units walked, and the times it went wrong since it
	last went right */
	real cost;
	short failures;
};

void bots_links_dispose(void);
/* finds the links, a part at each call; TRUE once they are all found */
boolean bots_links_find(struct collision_bsp const *bsp, byte const *walkable, long walkable_count);
/* a teleporter, once they are found */
void bots_links_add_teleporter(real_point3d const *from, long from_surface_index, real_point3d const *to,
	long to_surface_index);
/* the first link of the shortest way from a surface to another, NONE when
none is needed, or there is none */
long bots_links_route(long surface_index, real_point3d const *point, long goal_surface_index,
	real_point3d const *goal);
struct bots_link *bots_links_get(long link_index);
/* whether the surface is of the piece the link reaches */
boolean bots_links_reached(long link_index, long surface_index);
void bots_links_done(long link_index, boolean arrived);
long bots_links_count(void);

#endif
