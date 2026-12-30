/*
OBJECT_NODE_MATRICES.H

Whether an object's node matrices are still those of its last computing
(object_node_matrices.c).
*/

#ifndef __OBJECT_NODE_MATRICES_H
#define __OBJECT_NODE_MATRICES_H
#pragma once

struct object_datum;
struct object_definition;

/* whether nothing the object's node matrices are made from has changed since
object_node_matrices_computed: they, and its bounding sphere, are right as
they are */
boolean object_node_matrices_unchanged(long object_index, struct object_datum const *object,
	struct object_definition const *definition);

/* the object's node matrices and bounding sphere have just been computed */
void object_node_matrices_computed(long object_index, struct object_datum const *object,
	struct object_definition const *definition);

/* a new object has the index */
void object_node_matrices_forget(long object_index);

/* the objects are replaced: a map's start, a game state's load */
void object_node_matrices_invalidate(void);

#endif // __OBJECT_NODE_MATRICES_H
