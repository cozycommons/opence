/*
MOVED.C

Scenery that lies still until a cue moves it in each way a script can
(tests/test_moved.py): teleported, animated, scaled, attached to another that
is then moved, detached, and deleted and made again. The game keeps the node
matrices of an object that has not moved (object_node_matrices.c), so each of
these is a way they could be left behind.
*/

#include "../stagekit.h"

static void moved_build(
	struct stage *stage)
{
	/* (one for each way, and one that is never touched) */
	static char const *const names[] = { "still", "teleported", "animated", "scaled", "carrier", "rider", "remade" };
	real_point3d position;
	long index;

	position.x = 5.f;
	position.z = 0.5f;
	for (index = 0; index < (long)(sizeof(names) / sizeof(names[0])); index++)
	{
		position.y = -3.f + (real)index;
		prop_named_scenery(stage, names[index], &position);
	}
	prop_scenery_animation("stagekit\\rising", "rise", 1.f, 2.f);
	position.x = 9.f;
	position.y = 4.f;
	place_flag(stage, "away", &position, 1.f);
	position.y = -4.f;
	place_flag(stage, "back", &position, -2.f);
}

struct stagekit_scenario const scenario_moved = {
	"moved", "still scenery, then teleported, animated, scaled, attached, detached and made again", moved_build };
