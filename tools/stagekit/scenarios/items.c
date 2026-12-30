/*
ITEMS.C

Equipment dropped over the floor, over boxes and over a platform that rises
and comes down (tests/test_items.py): it falls, bounces, comes to rest on the
map or on an object, and lies there, as a multiplayer map's does for a whole
game. The items' work each tick, and its results the same every time and from
build to build.
*/

#include "../stagekit.h"

/* StageKit's own numbers: the items in a row over each of the three */
enum
{
	ITEMS_IN_A_ROW = 12,
};

static void items_build(
	struct stage *stage)
{
	real_rectangle3d box = { { -0.5f, 0.5f, -4.f, 4.f, 0.f, 0.5f } };
	real_rectangle3d platform = { { -0.5f, 0.5f, -4.f, 4.f, 0.f, 0.25f } };
	real_point3d position;
	long index;

	position.x = 5.f;
	position.y = position.z = 0.f;
	prop_obstacle(stage, "stagekit\\shelf", &box, &position);
	position.x = 8.f;
	prop_elevator(stage, "elevator", &platform, &position, 2.f, 2.f);
	for (index = 0; index < 3 * ITEMS_IN_A_ROW; index++)
	{
		position.x = 2.f + 3.f * (index / ITEMS_IN_A_ROW);
		position.y = -3.3f + 0.6f * (index % ITEMS_IN_A_ROW);
		/* (from heights of their own, to land at ticks of their own) */
		position.z = 1.f + 0.07f * (index % ITEMS_IN_A_ROW);
		prop_equipment(stage, &position);
	}
}

struct stagekit_scenario const scenario_items = {
	"items", "equipment falling to rest on the floor, a box and a platform that rises", items_build };
