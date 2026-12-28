/*
OBJECT_NODE_MATRICES.C

What each object's node matrices were last computed from, by absolute index,
so object_compute_node_matrices (objects.c) leaves an object that has not
moved as it is. Every active object's were computed again each tick: a
multiplayer map's scenery, and the weapons and equipment lying on it for a
whole game, came out the same each time.

Only for the objects whose matrices are made from nothing but what is
compared here:

- not on another object, whose matrices they would follow;
- not between two animations (interpolation_frame_count), nor animated by the
  clock (_object_animates_automatically_bit), nor by a function's value (the
  animation graph's object overlays);
- of a type that adds nothing of its own to the nodes: not units (aiming,
  a ragdoll), nor projectiles, which move every tick. A device (a door, a
  lift) with an animation graph adds what its position and power make of it,
  which are compared too (devices.c, device_preprocess_node_orientations).

The values are compared bit for bit, so the matrices kept are the ones that
would be computed. A root matrix that is not valid is computed again each
tick, as its error is reported each time. (Kept out of the game state, whose
layout the saved games share: forgotten whenever one is loaded.)

HALO_NODE_MATRICES_CHECK=1 (tests): every object is computed as before, and
the matrices that would have been kept are compared with the new ones.
*/

#include "cseries.h"
#include "cseries/errors.h"
#include "devices/devices.h"
#include "math/real_math.h"
#include "models/model_animation_definitions.h"
#include "models/model_definitions.h"
#include "objects/object_definitions.h"
#include "objects/object_types.h"
#include "objects/objects.h"
#include "tag_files/tag_groups.h"
#include "object_node_matrices.h"

#include <stdlib.h>
#include <string.h>

/* (longs and reals only, so no padding: compared as longs) */
struct object_node_matrices_inputs
{
	long object_index;
	long definition_index;
	real_point3d position;
	real_vector3d forward;
	real_vector3d up;
	real scale;
	long mirrored;
	long animation_graph_index;
	long animation_index;
	long animation_frame_index;
	/* (a device's with an animation graph, else 0; its flags are whether its
	position is reversed, and others that change as seldom) */
	real device_position;
	real device_power;
	long device_flags;
};

/* (object_index NONE, or 0 before the first map, which is no object's:
nothing kept) */
static struct object_node_matrices_inputs object_node_matrices_inputs[MAXIMUM_OBJECTS_PER_MAP];

/* the types that leave their nodes to object_compute_node_matrices
(object_types.c's preprocess and postprocess procedures; a weapon's does
nothing) */
#define PLAIN_OBJECT_TYPES \
	(_object_mask_item | _object_mask_scenery | _object_mask_sound_scenery)

/* HALO_NODE_MATRICES_CHECK: the outputs that would have been kept */
static struct
{
	short state; /* NONE until the environment is read */
	long object_index;
	real_matrix4x3 matrices[MAXIMUM_NODES_PER_MODEL];
	real_orientation orientations[MAXIMUM_NODES_PER_MODEL];
	real_point3d center;
	real radius;
	unsigned long kept;
	unsigned long wrong;
} object_node_matrices_check = { NONE, NONE };

static boolean object_node_matrices_checking(
	void)
{
	if (object_node_matrices_check.state == NONE)
		object_node_matrices_check.state = getenv("HALO_NODE_MATRICES_CHECK") != NULL;

	return object_node_matrices_check.state != 0;
}

/* the object's inputs, or FALSE when its matrices are made from more */
static boolean object_node_matrices_get_inputs(
	long object_index,
	struct object_datum const *object,
	struct object_definition const *definition,
	struct object_node_matrices_inputs *inputs)
{
	if (object->object.parent_object_index != NONE ||
		object->object.animation.interpolation_frame_count > 0 ||
		!(FLAG(object->object.type) & (PLAIN_OBJECT_TYPES | _object_mask_device)))
	{
		return FALSE;
	}
	if (object->object.animation.state.index != NONE &&
		TEST_FLAG(object->object.flags, _object_animates_automatically_bit))
	{
		return FALSE;
	}
	if (definition->object.animation_graph.index != NONE &&
		animation_graph_definition_get(definition->object.animation_graph.index)->object_overlays.count > 0)
	{
		return FALSE;
	}
	inputs->object_index = object_index;
	inputs->definition_index = object->definition_index;
	inputs->position = object->object.position;
	inputs->forward = object->object.forward;
	inputs->up = object->object.up;
	inputs->scale = object->object.scale;
	inputs->mirrored = TEST_FLAG(object->object.flags, _object_mirrored_bit) != 0;
	inputs->animation_graph_index = object->object.animation.animation_graph_index;
	inputs->animation_index = object->object.animation.state.index;
	inputs->animation_frame_index = object->object.animation.state.frame_index;
	inputs->device_position = 0.f;
	inputs->device_power = 0.f;
	inputs->device_flags = 0;
	if (definition->object.animation_graph.index != NONE && TEST_FLAG(_object_mask_device, object->object.type))
	{
		struct device_datum const *device = (struct device_datum const *)object;

		inputs->device_position = device->device.position;
		inputs->device_power = device->device.power;
		inputs->device_flags = (long)device->device.flags;
	}

	return TRUE;
}

/* (bit for bit: a -0 is not a 0, whose matrices are other bits too) */
static boolean object_node_matrices_same_inputs(
	struct object_node_matrices_inputs const *first,
	struct object_node_matrices_inputs const *second)
{
	unsigned long const *a = (unsigned long const *)first;
	unsigned long const *b = (unsigned long const *)second;
	unsigned long difference = 0;
	unsigned long index;

	for (index = 0; index < sizeof(*first) / sizeof(*a); index++)
		difference |= a[index] ^ b[index];

	return difference == 0;
}

/* the object's own outputs, compared with (or copied to) the check's */
static void object_node_matrices_check_outputs(
	long object_index,
	struct object_datum const *object,
	boolean compare)
{
	struct object_datum *writable = (struct object_datum *)object;
	void const *matrices = object_header_block_get(object_index, &writable->object.node_matrices);
	size_t matrices_size = MIN((size_t)object->object.node_matrices.size, sizeof(object_node_matrices_check.matrices));
	void const *orientations = NULL;
	size_t orientations_size = 0;

	if (!TEST_FLAG(_object_mask_cannot_interpolate, object->object.type))
	{
		orientations = object_header_block_get(object_index, &writable->object.node_orientations);
		orientations_size = MIN((size_t)object->object.node_orientations.size,
			sizeof(object_node_matrices_check.orientations));
	}
	if (!compare)
	{
		object_node_matrices_check.object_index = object_index;
		memcpy(object_node_matrices_check.matrices, matrices, matrices_size);
		if (orientations)
			memcpy(object_node_matrices_check.orientations, orientations, orientations_size);
		object_node_matrices_check.center = object->object.bounding_sphere_center;
		object_node_matrices_check.radius = object->object.bounding_sphere_radius;
		return;
	}
	object_node_matrices_check.object_index = NONE;
	object_node_matrices_check.kept++;
	if (memcmp(object_node_matrices_check.matrices, matrices, matrices_size) ||
		(orientations && memcmp(object_node_matrices_check.orientations, orientations, orientations_size)) ||
		memcmp(&object_node_matrices_check.center, &object->object.bounding_sphere_center, sizeof(real_point3d)) ||
		object_node_matrices_check.radius != object->object.bounding_sphere_radius)
	{
		object_node_matrices_check.wrong++;
		error(_error_silent, "node matrices: the kept ones of %s are wrong", tag_get_name(object->definition_index));
	}
	/* (at each power of two: often enough to read the last, seldom enough
	not to fill the log) */
	if ((object_node_matrices_check.kept & (object_node_matrices_check.kept - 1)) == 0)
	{
		error(_error_silent, "node matrices: %lu would have been kept, %lu of them wrong",
			object_node_matrices_check.kept, object_node_matrices_check.wrong);
	}
}

void object_node_matrices_invalidate(
	void)
{
	long index;

	for (index = 0; index < MAXIMUM_OBJECTS_PER_MAP; index++)
		object_node_matrices_inputs[index].object_index = NONE;
}

void object_node_matrices_forget(
	long object_index)
{
	object_node_matrices_inputs[DATUM_INDEX_TO_ABSOLUTE_INDEX(object_index)].object_index = NONE;
}

boolean object_node_matrices_unchanged(
	long object_index,
	struct object_datum const *object,
	struct object_definition const *definition)
{
	struct object_node_matrices_inputs const *last =
		&object_node_matrices_inputs[DATUM_INDEX_TO_ABSOLUTE_INDEX(object_index)];
	struct object_node_matrices_inputs inputs;

	/* (the cheapest first: most of what moves is never kept) */
	if (last->object_index != object_index ||
		!object_node_matrices_get_inputs(object_index, object, definition, &inputs) ||
		!object_node_matrices_same_inputs(last, &inputs))
	{
		return FALSE;
	}
	if (object_node_matrices_checking())
	{
		object_node_matrices_check_outputs(object_index, object, FALSE);
		return FALSE;
	}

	return TRUE;
}

void object_node_matrices_computed(
	long object_index,
	struct object_datum const *object,
	struct object_definition const *definition)
{
	struct object_node_matrices_inputs *last =
		&object_node_matrices_inputs[DATUM_INDEX_TO_ABSOLUTE_INDEX(object_index)];

	if (object_node_matrices_check.object_index != NONE && object_node_matrices_check.object_index == object_index)
		object_node_matrices_check_outputs(object_index, object, TRUE);
	if (!object_node_matrices_get_inputs(object_index, object, definition, last) ||
		!valid_real_matrix4x3((real_matrix4x3 const *)object_header_block_get(object_index,
			&((struct object_datum *)object)->object.node_matrices)))
	{
		last->object_index = NONE;
	}
}
