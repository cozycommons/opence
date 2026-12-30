/* The web build's vertex arrays for draws from the mirror (d3d8_gl.c: vertex_array_cache_use and what it calls) against a
GL that keeps each vertex array's pointers and element array buffer: a draw is always given a vertex array that reads its
streams from where it asked, making room leaves the ones in use alone, and the unused go a few each frame. */
#include "harness.h"

typedef unsigned int GLuint;
typedef unsigned int GLenum;
typedef int GLint;
typedef int GLsizei;
typedef unsigned char GLboolean;
typedef int BOOL;

#define GL_UNSIGNED_INT 1
#define GL_FLOAT 2
#define GL_FALSE 0
#define GL_ELEMENT_ARRAY_BUFFER 3
#define D3DVSDT_NONE 0x02
#define D3DVSDT_NORMPACKED3 0x16
#define D3DVSDT_FLOAT3 0x32

enum { ATTRIBUTES = 4, VERTEX_ARRAYS = 200000, DEVICE_VERTEX_ARRAY = 1 };

#include "types.inc"

struct vertex_shader_object
{
	unsigned long element_count;
	struct vertex_element elements[ATTRIBUTES];
};

static struct
{
	struct { unsigned long stride; } streams[16];
	GLuint vertex_array;
	unsigned long frame;
} device = { { { 0 } }, DEVICE_VERTEX_ARRAY, 0 };
static struct { GLuint array_buffer, element_array_buffer; } gl_state;

static struct gl_vertex_array
{
	unsigned char made, deleted;
	GLuint element_array_buffer;
	struct { unsigned char enabled, integer; GLuint buffer; unsigned long offset; long stride; } attributes[ATTRIBUTES];
} *gl_arrays;
static GLuint gl_array_count = DEVICE_VERTEX_ARRAY, gl_bound, gl_deleted_count;

static void glGenVertexArrays(GLsizei count, GLuint *names)
{
	CHECK(count == 1 && gl_array_count + 1 < VERTEX_ARRAYS, "one vertex array at a time, and not without end");
	*names = ++gl_array_count;
	gl_arrays[*names].made = 1;
}

static void glBindVertexArray(GLuint name)
{
	CHECK(name && name <= gl_array_count && !gl_arrays[name].deleted, "a vertex array that is there");
	gl_bound = name;
}

static void glDeleteVertexArrays(GLsizei count, const GLuint *names)
{
	CHECK(count == 1 && *names > DEVICE_VERTEX_ARRAY && *names <= gl_array_count && !gl_arrays[*names].deleted,
		"a vertex array of the cache's, deleted once");
	CHECK(gl_bound != *names, "the vertex array bound is deleted");
	gl_arrays[*names].deleted = 1;
	gl_deleted_count++;
}

static void glBindBuffer(GLenum target, GLuint buffer)
{
	CHECK(target == GL_ELEMENT_ARRAY_BUFFER, "the element array buffer");
	gl_arrays[gl_bound].element_array_buffer = buffer;
}

static void state_array_buffer(GLuint buffer)
{
	gl_state.array_buffer = buffer;
}

static void glEnableVertexAttribArray(GLuint index)
{
	CHECK(index < ATTRIBUTES, "an attribute of the test's");
	gl_arrays[gl_bound].attributes[index].enabled = 1;
}

static void point(GLuint index, GLsizei stride, const void *offset, int integer)
{
	CHECK(index < ATTRIBUTES && gl_bound != DEVICE_VERTEX_ARRAY, "an attribute of a vertex array of the cache's");
	gl_arrays[gl_bound].attributes[index].buffer = gl_state.array_buffer;
	gl_arrays[gl_bound].attributes[index].offset = (unsigned long)offset;
	gl_arrays[gl_bound].attributes[index].stride = stride;
	gl_arrays[gl_bound].attributes[index].integer = (unsigned char)integer;
}

static void glVertexAttribIPointer(GLuint index, GLint size, GLenum type, GLsizei stride, const void *offset)
{
	point(index, stride, offset, 1);
}

static void glVertexAttribPointer(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void *offset)
{
	point(index, stride, offset, 0);
}

static void attribute_format(const struct vertex_element *element, GLint *size, GLenum *type, GLboolean *normalized)
{
	*size = 3;
	*type = GL_FLOAT;
	*normalized = GL_FALSE;
}

#include "under_test.inc"

/* ---------- draws */

static struct vertex_shader_object declaration =
{
	3, { { 0, 0, D3DVSDT_FLOAT3, 12, 0 }, { 1, 0, D3DVSDT_NORMPACKED3, 4, 12 }, { 2, 1, D3DVSDT_FLOAT3, 12, 4 } }
};

/* a draw of the declaration from these places of the mirror, and then of indices from a buffer of its own, as
D3DDevice_DrawIndexedVertices binds one; the vertex array it was given, which reads from those places */
static GLuint draw(unsigned long first_offset, unsigned long second_offset)
{
	GLuint buffers[16] = { 7, 9 };
	unsigned long offsets[16], index;
	GLuint element_array_buffer = 1000 + (GLuint)(first_offset % 5);
	const struct gl_vertex_array *array;

	offsets[0] = first_offset;
	offsets[1] = second_offset;
	device.streams[0].stride = 16;
	device.streams[1].stride = 20;
	CHECK(vertex_array_cache_use(&declaration, 3, buffers, offsets), "a vertex array for the draw");
	array = &gl_arrays[gl_bound];
	CHECK(gl_bound != DEVICE_VERTEX_ARRAY && array->made && !array->deleted, "a vertex array of the cache's is bound");
	for (index = 0; index < declaration.element_count; index++)
	{
		const struct vertex_element *element = &declaration.elements[index];

		CHECK(array->attributes[element->reg].enabled && array->attributes[element->reg].buffer == buffers[element->stream] &&
			array->attributes[element->reg].offset == offsets[element->stream] + element->offset &&
			array->attributes[element->reg].stride == (long)device.streams[element->stream].stride &&
			array->attributes[element->reg].integer == (element->type == D3DVSDT_NORMPACKED3),
			"attribute %u of vertex array %u does not read the draw's stream", (unsigned)element->reg, gl_bound);
	}
	/* (what the renderer believes is bound is what is, whenever it believes anything) */
	CHECK(gl_state.element_array_buffer == (GLuint)-1 || gl_state.element_array_buffer == array->element_array_buffer,
		"vertex array %u has element array buffer %u, not %u", gl_bound, array->element_array_buffer,
		gl_state.element_array_buffer);
	state_element_array_buffer(element_array_buffer);
	CHECK(array->element_array_buffer == element_array_buffer, "the draw's indices are bound");
	return gl_bound;
}

static void check_counts(void)
{
	CHECK(vertex_array_cache.count <= VERTEX_ARRAY_CACHE_MAXIMUM, "%lu vertex arrays kept", vertex_array_cache.count);
	CHECK(gl_array_count - DEVICE_VERTEX_ARRAY - gl_deleted_count == vertex_array_cache.count,
		"%u vertex arrays made and %u deleted leave other than the %lu kept", gl_array_count - DEVICE_VERTEX_ARRAY,
		gl_deleted_count, vertex_array_cache.count);
}

int main(int argc, char **argv)
{
	enum { IN_USE = 600, NEW_A_FRAME = 50, FRAMES = 400, MOST = 3000 };
	static GLuint first_names[MOST];
	const char *case_name = argc == 2 ? argv[1] : "";
	unsigned long frame, index, made_new = 0;

	gl_arrays = calloc(VERTEX_ARRAYS, sizeof(*gl_arrays));
	CHECK(gl_arrays, "memory");
	gl_arrays[DEVICE_VERTEX_ARRAY].made = 1;
	vertex_array_cache_invalidate();
	gl_state.element_array_buffer = (GLuint)-1;
	CASE("in-use-stay")
	{
		/* the same draws every frame, and some from a new place each: the first are never made again */
		for (frame = 0; frame < FRAMES; frame++, device.frame++)
		{
			for (index = 0; index < IN_USE; index++)
			{
				GLuint name = draw(index * 4096, index * 512);

				if (!frame)
					first_names[index] = name;
				CHECK(name == first_names[index], "frame %lu: draw %lu's vertex array was made again", frame, index);
			}
			for (index = 0; index < NEW_A_FRAME; index++)
				draw(0x1000000 + made_new++ * 64, 12);
			check_counts();
		}
		CHECK(gl_deleted_count >= VERTEX_ARRAY_CACHE_MAXIMUM, "room was made at least once");
		return 0;
	}
	CASE("most-in-use")
	{
		/* more in use than half the cache: all go, and every draw still has its vertex array */
		for (frame = 0; frame < 40; frame++, device.frame++)
		{
			for (index = 0; index < MOST; index++)
				draw(index * 4096, index * 512);
			for (index = 0; index < 4 * NEW_A_FRAME; index++)
				draw(0x1000000 + made_new++ * 64, 12);
			check_counts();
		}
		CHECK(gl_deleted_count >= VERTEX_ARRAY_CACHE_MAXIMUM, "room was made at least once");
		return 0;
	}
	CASE("unused-go")
	{
		/* draws that stopped lose their vertex arrays at the next time room is made */
		for (index = 0; index < IN_USE; index++)
			first_names[index] = draw(index * 4096, index * 512);
		for (frame = 0; frame < FRAMES && !gl_deleted_count; frame++, device.frame++)
		{
			for (index = 0; index < NEW_A_FRAME; index++)
				draw(0x1000000 + made_new++ * 64, 12);
		}
		for (index = 0; index < IN_USE; index++)
			CHECK(gl_arrays[first_names[index]].deleted, "a vertex array no draw used for %lu frames was kept", frame);
		check_counts();
		return 0;
	}
	CASE("swept")
	{
		/* as in-use-stay, with each frame ended as D3DDevice_Swap ends it: the unused go a part of the slots at a time,
		never many in one frame, and the ones in use are found where they were, whatever was deleted around them. (More
		draws begin once the cache has unused vertex arrays in it: theirs are put after those, in the slots that
		searches reach past them.) */
		enum { LATE_FRAME = 30 };
		static GLuint late_names[IN_USE];

		for (frame = 0; frame < 5 * FRAMES; frame++, device.frame++)
		{
			GLuint deleted_before = gl_deleted_count;

			for (index = 0; index < IN_USE; index++)
			{
				GLuint name = draw(index * 4096, index * 512);

				if (!frame)
					first_names[index] = name;
				CHECK(name == first_names[index], "frame %lu: draw %lu's vertex array was made again", frame, index);
			}
			for (index = 0; index < IN_USE && frame >= LATE_FRAME; index++)
			{
				GLuint name = draw(0x40000000 + index * 4096, index * 512 + 8);

				if (frame == LATE_FRAME)
					late_names[index] = name;
				CHECK(name == late_names[index], "frame %lu: later draw %lu's vertex array was made again", frame, index);
			}
			for (index = 0; index < NEW_A_FRAME; index++)
				draw(0x1000000 + made_new++ * 64, 12);
			vertex_array_cache_sweep();
			CHECK(gl_deleted_count - deleted_before <= VERTEX_ARRAY_CACHE_SWEEP_SLOTS,
				"frame %lu: %u vertex arrays deleted in one frame", frame, gl_deleted_count - deleted_before);
			check_counts();
		}
		CHECK(gl_deleted_count >= 4 * FRAMES * NEW_A_FRAME, "only %u of the unused vertex arrays were deleted", gl_deleted_count);
		return 0;
	}
	CHECK(0, "unknown case %s", case_name);
	return 1;
}
