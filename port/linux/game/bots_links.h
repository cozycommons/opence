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
	/* climbed, facing it */
	_bots_link_ladder,
};

struct bots_link
{
	short kind;
	/* the pieces it leaves and reaches */
	long from_piece;
	long to_piece;
	/* where it leaves the one (an edge, a teleporter, or the foot of a
	ladder), and comes down on the other */
	real_point3d from;
	real_point3d to;
	long to_surface_index;
	/* the way a ladder is faced (radians) */
	real facing;
	/* how fast it is run at, of a player's run: one come down from high goes
	a long way on in the air, past where it is to land */
	real pace;
	/* how far before the edge the jump is made */
	real leap;
	/* a place to take a run from, and its surface */
	real_point3d run;
	long run_surface_index;
	/* what it costs, in units walked, and the times it went wrong since it
	last went right */
	real cost;
	short failures;
	/* another to the same surface, NONE for the last */
	long next_to;
};

void bots_links_dispose(void);
/* finds the links, a part at each call; TRUE once they are all found */
boolean bots_links_find(struct collision_bsp const *bsp, byte const *walkable, long walkable_count);
/* a teleporter, once they are found */
void bots_links_add_teleporter(real_point3d const *from, long from_surface_index, real_point3d const *to,
	long to_surface_index);
/* the next part of the shortest way from a surface to another */
struct bots_route
{
	/* the link it leads to, at whose run it ends; NONE where it ends at a
	place on the way */
	long link_index;
	real_point3d point;
	long surface_index;
};
/* FALSE when the goal is near on the same piece (far: that is no matter),
or there is no way: straight to it. now: the game's tick */
boolean bots_links_route(long surface_index, real_point3d const *point, long goal_surface_index,
	real_point3d const *goal, boolean far, long now, struct bots_route *route);
struct bots_link *bots_links_get(long link_index);
/* whether the bot, on the surface, is over the link */
boolean bots_links_reached(long link_index, long surface_index, real_point3d const *position);
/* the walkable surfaces are not as they were */
void bots_links_changed(void);
void bots_links_done(long link_index, boolean arrived);
long bots_links_count(void);

#endif
