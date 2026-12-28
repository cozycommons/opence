/*
OBJECT_NODE_MATRICES.C (test)

The game's record of what each object's node matrices were made from
(port/linux/game/object_node_matrices.c) over a fake world, whose objects are
moved, animated, scaled, mirrored, attached, detached, teleported and
replaced: the matrices kept must be the ones that would be computed.
test_object_node_matrices.py takes the enums (enums.inc) and the code
(under_test.inc) from the sources.
*/

#include "harness.h"
#include <stdarg.h>
#include <math.h>
#include "enums.inc"

typedef struct { real scale; real_vector3d forward, left, up; real_point3d position; } real_matrix4x3;
typedef struct { real rotation[4]; real_point3d translation; real scale; } real_orientation;

struct object_header_block_reference { short size, offset; };
struct object_datum
{
	long definition_index;
	struct
	{
		unsigned long flags;
		real_point3d position;
		real_vector3d forward, up;
		real_point3d bounding_sphere_center;
		real bounding_sphere_radius, scale;
		short type;
		struct
		{
			long animation_graph_index;
			struct { short index, frame_index; } state;
			short interpolation_frame_index, interpolation_frame_count;
		} animation;
		long parent_object_index;
		real outgoing_function_values[4];
		struct object_header_block_reference node_orientations, node_matrices;
	} object;
	/* (what a device's own procedure reads: struct device_datum's, after
	the object's, as in the game) */
	struct { unsigned long flags; real power, position; } device;
	real_matrix4x3 matrices[2];
	real_orientation orientations[2];
};
#define device_datum object_datum
struct object_definition { struct { struct { long index; } animation_graph; } object; };
struct animation_graph { struct { long count; } object_overlays; };

/* the animation graphs: one without object overlays, one with */
static struct animation_graph graphs[2] = { { { 0 } }, { { 1 } } };
#define animation_graph_definition_get(index) (&graphs[index])
#define tag_get_name(index) "an object"
enum { _error_silent = 0 };
static char last_error[256];
static void error(int priority, char const *format, ...)
{
	va_list arguments;

	va_start(arguments, format);
	vsnprintf(last_error, sizeof(last_error), format, arguments);
	va_end(arguments);
}

/* a definition of each kind: no graph, a graph, a graph with overlays */
static struct object_definition definitions[3] = { { { { NONE } } }, { { { 0 } } }, { { { 1 } } } };

enum { OBJECTS = 40 };
static struct object_datum objects[OBJECTS];
static long indices[OBJECTS];
static long game_time, computed;
#define object_get(object_index) (&objects[DATUM_INDEX_TO_ABSOLUTE_INDEX(object_index)])
static void *object_header_block_get(long object_index, struct object_header_block_reference *reference)
{
	return (byte *)object_get(object_index) + reference->offset;
}
static boolean valid_real_matrix4x3(real_matrix4x3 const *matrix) { return matrix->position.x < 1000.f; }

#include "under_test.inc"

/* what object_compute_node_matrices makes of an object, from everything it reads */
static void make_matrices(struct object_datum const *object, real_matrix4x3 matrices[2], real_orientation orientations[2],
	real_point3d *center, real *radius)
{
	struct object_definition const *definition = &definitions[object->definition_index % 3];
	real pose = 0.f;
	int node;

	memset(matrices, 0, 2 * sizeof(real_matrix4x3));
	memset(orientations, 0, 2 * sizeof(real_orientation));
	if (object->object.animation.state.index != NONE)
	{
		long frame = TEST_FLAG(object->object.flags, _object_animates_automatically_bit) ? game_time :
			object->object.animation.state.frame_index;

		pose += 1.f + (real)object->object.animation.animation_graph_index + 10.f * (real)object->object.animation.state.index +
			0.125f * (real)frame;
	}
	if (definition->object.animation_graph.index == 1)
		pose += object->object.outgoing_function_values[0];
	if (definition->object.animation_graph.index != NONE && TEST_FLAG(_object_mask_device, object->object.type))
		pose += (TEST_FLAG(object->device.flags, _device_position_reversed_bit) ? 1.f - object->device.position :
			object->device.position) + 3.f * object->device.power;
	if (object->object.animation.interpolation_frame_count > 0)
		pose *= (real)object->object.animation.interpolation_frame_index;
	if (object->object.scale > 0.f)
		pose *= object->object.scale;
	pose += (real)object->definition_index;
	for (node = 0; node < 2; node++)
	{
		orientations[node].translation.z = pose + (real)node;
		matrices[node].scale = 1.f;
		matrices[node].forward = object->object.forward;
		matrices[node].up = object->object.up;
		matrices[node].left.i = TEST_FLAG(object->object.flags, _object_mirrored_bit) ? -1.f : 1.f;
		matrices[node].position = object->object.position;
		matrices[node].position.z += pose + (real)node;
		if (object->object.parent_object_index != NONE)
		{
			real_point3d const *parent = &object_get(object->object.parent_object_index)->matrices[0].position;

			matrices[node].position.x += parent->x;
			matrices[node].position.y += parent->y;
			matrices[node].position.z += parent->z;
		}
	}
	*center = matrices[0].position;
	*radius = object->object.scale > 0.f ? 2.f * object->object.scale : 2.f;
}

/* object_compute_node_matrices, as objects.c has it */
static void compute(long object_index)
{
	struct object_datum *object = object_get(object_index);
	struct object_definition const *definition = &definitions[object->definition_index % 3];
	real_orientation orientations[2];

	if (object_node_matrices_unchanged(object_index, object, definition))
		return;
	computed++;
	make_matrices(object, object->matrices, orientations, &object->object.bounding_sphere_center,
		&object->object.bounding_sphere_radius);
	if (!TEST_FLAG(_object_mask_cannot_interpolate, object->object.type))
		memcpy(object->orientations, orientations, sizeof(orientations));
	object_node_matrices_computed(object_index, object, definition);
}

static void check_object(long object_index, char const *when)
{
	struct object_datum const *object = object_get(object_index);
	real_matrix4x3 matrices[2];
	real_orientation orientations[2];
	real_point3d center;
	real radius;

	make_matrices(object, matrices, orientations, &center, &radius);
	CHECK(!memcmp(matrices, object->matrices, sizeof(matrices)), "%s: object %lx (type %d): old matrices", when,
		(unsigned long)object_index, object->object.type);
	if (!TEST_FLAG(_object_mask_cannot_interpolate, object->object.type))
		CHECK(!memcmp(orientations, object->orientations, sizeof(orientations)), "%s: old orientations", when);
	CHECK(!memcmp(&center, &object->object.bounding_sphere_center, sizeof(center)) &&
		radius == object->object.bounding_sphere_radius, "%s: an old bounding sphere", when);
}

static long object_make(long index, long identifier, short type, long definition_index)
{
	struct object_datum *object = &objects[index];

	/* (a new object's memory is not cleared of an old one's matrices) */
	object->definition_index = definition_index;
	object->object.flags = 0;
	object->object.type = type;
	object->object.position.x = (real)index;
	object->object.position.y = object->object.position.z = 0.f;
	object->object.forward.i = 1.f;
	object->object.forward.j = object->object.forward.k = 0.f;
	object->object.up.k = 1.f;
	object->object.up.i = object->object.up.j = 0.f;
	object->object.scale = 0.f;
	memset(&object->object.animation, 0, sizeof(object->object.animation));
	object->object.animation.animation_graph_index = definitions[definition_index % 3].object.animation_graph.index;
	object->object.animation.state.index = NONE;
	object->object.parent_object_index = NONE;
	memset(object->object.outgoing_function_values, 0, sizeof(object->object.outgoing_function_values));
	memset(&object->device, 0, sizeof(object->device));
	object->object.node_matrices.offset = (short)offsetof(struct object_datum, matrices);
	object->object.node_matrices.size = sizeof(object->matrices);
	object->object.node_orientations.offset = (short)offsetof(struct object_datum, orientations);
	object->object.node_orientations.size = sizeof(object->orientations);
	indices[index] = (long)((unsigned long)(0x8000 | identifier) << 16 | (unsigned long)index);
	object_node_matrices_forget(indices[index]);
	compute(indices[index]);
	return indices[index];
}

/* the ways an object's matrices change, each on its own */
enum
{
	_move, _turn, _roll, _scale, _mirror, _redefine, _animate, _next_frame, _graph, _interpolate, _animate_automatically,
	_function_value, _device_move, _device_power, _device_reverse, _attach, _detach, NUMBER_OF_WAYS,
};
static char const *const ways[NUMBER_OF_WAYS] = { "move", "turn", "roll", "scale", "mirror", "redefine", "animate",
	"next-frame", "graph", "interpolate", "animate-automatically", "function-value", "device-move",
	"device-power", "device-reverse", "attach", "detach" };

static void change(long object_index, int way, long parent_object_index, int amount)
{
	struct object_datum *object = object_get(object_index);
	real distance = 0.001f * (real)(1 + amount);

	switch (way)
	{
	case _move: object->object.position.y += distance; break;
	case _turn: object->object.forward.j += distance; break;
	case _roll: object->object.up.i += distance; break;
	case _scale: object->object.scale += distance; break;
	case _mirror: object->object.flags ^= FLAG(_object_mirrored_bit); break;
	case _redefine: object->definition_index += 3; break;
	case _animate: object->object.animation.state.index = (short)(object->object.animation.state.index + 1) % 8; break;
	case _next_frame:
		object->object.animation.state.index = MAX(object->object.animation.state.index, 0);
		object->object.animation.state.frame_index++;
		break;
	case _graph:
		object->object.animation.state.index = MAX(object->object.animation.state.index, 0);
		object->object.animation.animation_graph_index++;
		break;
	case _interpolate:
		object->object.animation.state.index = MAX(object->object.animation.state.index, 0);
		if (object->object.animation.interpolation_frame_count)
			object->object.animation.interpolation_frame_count = 0;
		else
			object->object.animation.interpolation_frame_count = 6;
		object->object.animation.interpolation_frame_index = 2;
		break;
	case _animate_automatically:
		object->object.animation.state.index = MAX(object->object.animation.state.index, 0);
		object->object.flags ^= FLAG(_object_animates_automatically_bit);
		break;
	case _function_value: object->object.outgoing_function_values[0] += distance; break;
	case _device_move: object->device.position += distance; break;
	case _device_power: object->device.power += distance; break;
	case _device_reverse: object->device.flags ^= FLAG(_device_position_reversed_bit); break;
	/* (placed relative to its parent, as object_attach_to_node does) */
	case _attach:
		if (object->object.parent_object_index == NONE && parent_object_index != object_index &&
			object_get(parent_object_index)->object.parent_object_index == NONE)
			object->object.parent_object_index = parent_object_index;
		break;
	case _detach: object->object.parent_object_index = NONE; break;
	}
}

static short const types[] = { _object_type_scenery, _object_type_sound_scenery, _object_type_weapon,
	_object_type_equipment, _object_type_garbage, _object_type_machine, _object_type_control, _object_type_light_fixture,
	_object_type_projectile };

static unsigned long seed = 1;
static int random_below(int limit)
{
	seed = seed * 1103515245UL + 12345UL;
	return (int)((seed >> 16 & 0x7FFF) % (unsigned long)limit);
}

/* everything's matrices, parents first, as object_update's order has them */
static void tick(void)
{
	int child, index;

	game_time++;
	for (child = 0; child < 2; child++)
		for (index = 0; index < OBJECTS; index++)
			if ((objects[index].object.parent_object_index != NONE) == child)
				compute(indices[index]);
	for (index = 0; index < OBJECTS; index++)
		check_object(indices[index], "after a tick");
}

int main(int argc, char **argv)
{
	char const *name = argc > 1 ? argv[1] : "";
	int index, step, way;

	object_node_matrices_invalidate();
	for (way = 0; way < NUMBER_OF_WAYS; way++)
	{
		if (strcmp(name, ways[way]))
			continue;
		/* each type, of each definition, still, changed, still, changed again */
		for (index = 0; index < (int)(sizeof(types) / sizeof(types[0])) * 3; index++)
		{
			long parent = object_make(1, 100 + index, _object_type_scenery, 0);
			long object = object_make(0, 100 + index, types[index / 3], index % 3);

			for (step = 0; step < 6; step++)
			{
				if (way == _detach)
					change(object, _attach, parent, 0);
				compute(object);
				change(object, way, parent, step);
				compute(object);
				check_object(object, "after a change");
				/* (and where the parent it now has goes) */
				change(parent, _move, NONE, step);
				game_time++;
				compute(parent);
				compute(object);
				check_object(object, "a tick after a change");
			}
		}
		return 0;
	}
	if (!strcmp(name, "still"))
	{
		/* what the change is for: the types a match has lying about, and doors
		and lifts nobody moves, computed once */
		for (index = 0; index < 8; index++)
		{
			long object = object_make(index, 7, types[index], index % 2);

			computed = 0;
			for (step = 0; step < 100; step++)
				compute(object);
			CHECK(computed == 0, "a still object of type %d computed %ld times", types[index], computed);
		}
		return 0;
	}
	if (!strcmp(name, "replaced"))
	{
		/* an index used again, its identifier too (they wrap): the new object's
		matrices are its own, though every value but its memory is the old one's */
		object_make(3, 9, _object_type_scenery, 0);
		memset(objects[3].matrices, 0, sizeof(objects[3].matrices));
		object_make(3, 9, _object_type_scenery, 0);
		check_object(indices[3], "a new object");
		return 0;
	}
	if (!strcmp(name, "loaded"))
	{
		/* a game state's load puts back other matrices than the last ones made */
		long object = object_make(3, 9, _object_type_scenery, 0);

		memset(objects[3].matrices, 0, sizeof(objects[3].matrices));
		object_node_matrices_invalidate();
		compute(object);
		check_object(object, "a loaded object");
		return 0;
	}
	if (!strcmp(name, "invalid-root"))
	{
		/* (its error is the caller's to report each time) */
		long object = object_make(3, 9, _object_type_scenery, 0);

		objects[3].object.position.x = 2000.f;
		computed = 0;
		for (step = 0; step < 10; step++)
			compute(object);
		CHECK(computed == 10, "an object with a bad root matrix computed %ld times of 10", computed);
		return 0;
	}
	if (!strcmp(name, "soak"))
	{
		long made = 0;

		for (index = 0; index < OBJECTS; index++)
			object_make(index, 1, types[random_below(sizeof(types) / sizeof(types[0]))], random_below(3));
		computed = 0;
		for (step = 0; step < 4000; step++)
		{
			int changes = random_below(4);

			while (changes--)
			{
				index = random_below(OBJECTS);
				if (random_below(20) == 0)
				{
					int other;

					for (other = 0; other < OBJECTS; other++)
						if (objects[other].object.parent_object_index == indices[index])
							objects[other].object.parent_object_index = NONE;
					object_make(index, 1 + random_below(2), types[random_below(sizeof(types) / sizeof(types[0]))],
						random_below(3));
				}
				else
				{
					way = random_below(NUMBER_OF_WAYS);
					/* (a parent has no parent of its own here) */
					if (way == _attach)
					{
						int other, has_children = 0;

						for (other = 0; other < OBJECTS; other++)
							has_children |= objects[other].object.parent_object_index == indices[index];
						if (has_children)
							continue;
					}
					change(indices[index], way, indices[random_below(OBJECTS)], random_below(9));
				}
			}
			if (random_below(500) == 0)
				object_node_matrices_invalidate();
			made += OBJECTS;
			tick();
		}
		CHECK(computed < made * 9 / 10, "nothing was kept: %ld computed of %ld", computed, made);
		return 0;
	}
	if (!strcmp(name, "check-mode"))
	{
		/* (test_object_node_matrices.py sets HALO_NODE_MATRICES_CHECK) */
		long object = object_make(3, 9, _object_type_weapon, 0);
		unsigned long kept, wrong;

		computed = 0;
		for (step = 0; step < 8; step++)
			compute(object);
		CHECK(computed == 8, "%ld computed of 8", computed);
		CHECK(sscanf(last_error, "node matrices: %lu would have been kept, %lu", &kept, &wrong) == 2 && kept == 8 &&
			wrong == 0, "%s", last_error);
		/* one that is not what would be computed is seen */
		objects[3].matrices[1].position.x += 1.f;
		compute(object);
		CHECK(object_node_matrices_check.wrong == 1 && strstr(last_error, "are wrong"), "%s", last_error);
		objects[3].orientations[0].scale += 1.f;
		compute(object);
		objects[3].object.bounding_sphere_center.x += 1.f;
		compute(object);
		CHECK(object_node_matrices_check.wrong == 3, "%lu wrong of 3", object_node_matrices_check.wrong);
		return 0;
	}
	fprintf(stderr, "no such case: %s\n", name);
	return 2;
}
