/* The web build's draws from the game's vertex streams, made by the renderer's own functions (d3d8_gl.c:
D3DDevice_DrawIndexedVertices, D3DDevice_DrawVertices, setup_streams, the vertex arrays, the kept index arrays, the
uploads and the GL state they keep), for scenes made here: arrays that stay, arrays made again each frame, several passes
over each, unindexed quads and triangles from many first vertices, streams the mirror has and streams it has not.

Built two ways. For tools/harness (test_indexed_draws.py) the GL is one of this file's: it keeps every buffer's bytes and
every vertex array's pointers, holds each draw to WebGL's rules, checks that each vertex a draw reads is the one Direct3D
names, and counts the calls. For port/web/tests/pictures.py (PICTURES) the GL is the browser's: the scenes are drawn
with WebGL 2 and each frame's pixels are hashed, for one build of the renderer to be compared with another. */
#include "harness.h"

#define HALO_GLES
#define HALO_WEB
#define WINAPI
#define CONST const

typedef unsigned short WORD;
typedef unsigned int UINT;
typedef unsigned long ULONG;
typedef int BOOL;
typedef int D3DPRIMITIVETYPE;

#ifdef PICTURES
#include <GLES3/gl3.h>
#include <emscripten.h>
#include <emscripten/html5.h>
#else
typedef unsigned int GLuint;
typedef unsigned int GLenum;
typedef int GLint;
typedef int GLsizei;
typedef unsigned char GLboolean;
typedef long GLsizeiptr;
typedef long GLintptr;

#define GL_FALSE 0
#define GL_TRUE 1
#define GL_POINTS 0x0000
#define GL_LINES 0x0001
#define GL_LINE_LOOP 0x0002
#define GL_LINE_STRIP 0x0003
#define GL_TRIANGLES 0x0004
#define GL_TRIANGLE_STRIP 0x0005
#define GL_TRIANGLE_FAN 0x0006
#define GL_UNSIGNED_BYTE 0x1401
#define GL_SHORT 0x1402
#define GL_UNSIGNED_SHORT 0x1403
#define GL_UNSIGNED_INT 0x1405
#define GL_FLOAT 0x1406
#define GL_ARRAY_BUFFER 0x8892
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#define GL_STREAM_DRAW 0x88E0
#define GL_STATIC_DRAW 0x88E4
#endif

/* STREAM_BUFFER_RING, XGPU_VERTEX_ATTRIBUTE_COUNT, the D3DVSDT_ and D3DPT_ values, struct vertex_element and struct
attribute_pointer, from the sources; SETUP_STREAMS_FROM if the renderer has that function */
#include "constants.inc"

/* (the frame's own buffers, which only an upload without memory for another is given) */
#define INDEX_BUFFER_SIZE (64 * 1024)
#define STREAM_BUFFER_SIZE (64 * 1024)
#define PLATFORM_PHYSICAL_TO_VIRTUAL(address) ((unsigned char *)(address))

struct vertex_shader_object
{
	struct vertex_element elements[XGPU_VERTEX_ATTRIBUTE_COUNT];
	unsigned long element_count;
	unsigned long packed_mask;
};

static struct
{
	unsigned long frame, buffer_ring, draw_serial;
	unsigned long index_serial, index_offset, index_capacity;
	unsigned long stream_serial, stream_offset, stream_capacity;
	void *index_scratch;
	unsigned long index_scratch_size;
	unsigned long base_vertex_index;
	GLuint index_buffer, stream_buffer, index_buffers[STREAM_BUFFER_RING], stream_buffers[STREAM_BUFFER_RING];
	GLuint vertex_array, sequential_quad_buffer;
	struct { unsigned long data, stride; } streams[16];
	struct vertex_shader_object *vertex_shader;
	float attributes[XGPU_VERTEX_ATTRIBUTE_COUNT][4];
} device;

/* (the part of the renderer's record of the GL state that these functions keep) */
static struct
{
	GLuint array_buffer, element_array_buffer;
	unsigned char attribute_enabled[XGPU_VERTEX_ATTRIBUTE_COUNT];
	struct attribute_pointer attribute_pointers[XGPU_VERTEX_ATTRIBUTE_COUNT];
	unsigned char attribute_value_kind[XGPU_VERTEX_ATTRIBUTE_COUNT];
	float attribute_values[XGPU_VERTEX_ATTRIBUTE_COUNT][4];
} gl_state;

static struct { unsigned long mirrored_bytes, streamed_bytes; } stats;
/* (WebGL has no base vertex) */
static struct { BOOL base_vertex; } xgpu_capabilities;

/* debug.gpu_stable_vertex_arrays, and the count of the settings' changes */
static BOOL setting_stable;
static unsigned long setting_changes;

/* ---------- the GL of the harness */

#ifndef PICTURES
enum { GL_BUFFERS = 32768, GL_ARRAYS = 400000, NOT_BOUND_YET = 0, HOLDS_VERTICES = 1, HOLDS_INDICES = 2 };

struct gl_attribute
{
	unsigned char enabled, integer;
	GLuint buffer;
	GLint size;
	GLenum type;
	long stride;
	unsigned long offset;
};

static struct gl_buffer
{
	unsigned char *bytes;
	unsigned long size;
	unsigned char holds, deleted;
} gl_buffers[GL_BUFFERS];
static struct gl_array
{
	unsigned char made, deleted;
	GLuint element_array_buffer;
	struct gl_attribute attributes[XGPU_VERTEX_ATTRIBUTE_COUNT];
} *gl_arrays;
static GLuint gl_buffer_count, gl_array_count, gl_array_bound, gl_array_buffer_bound;
static float gl_values[XGPU_VERTEX_ATTRIBUTE_COUNT][4];
/* every call a browser would get, and some of them by kind */
static unsigned long browser_calls, arrays_made, arrays_deleted, buffer_writes, draws_made;

static void check_draw(GLenum mode, unsigned long count, unsigned long index_bytes, unsigned long first);

static struct gl_buffer *gl_bound_buffer(GLenum target)
{
	GLuint name = target == GL_ARRAY_BUFFER ? gl_array_buffer_bound : gl_arrays[gl_array_bound].element_array_buffer;

	CHECK(target == GL_ARRAY_BUFFER || target == GL_ELEMENT_ARRAY_BUFFER, "a buffer of vertices or of indices");
	CHECK(name && !gl_buffers[name].deleted, "a buffer is bound to write");
	return &gl_buffers[name];
}

static void glGenBuffers(GLsizei count, GLuint *names)
{
	browser_calls++;
	CHECK(count == 1 && gl_buffer_count + 1 < GL_BUFFERS, "one buffer at a time, and not without end");
	*names = ++gl_buffer_count;
}

/* (WebGL: a buffer once bound for indices holds nothing else, and the other way round; the binding for indices is the
vertex array's) */
static void glBindBuffer(GLenum target, GLuint buffer)
{
	unsigned char holds = target == GL_ELEMENT_ARRAY_BUFFER ? HOLDS_INDICES : HOLDS_VERTICES;

	browser_calls++;
	CHECK(target == GL_ARRAY_BUFFER || target == GL_ELEMENT_ARRAY_BUFFER, "a buffer of vertices or of indices");
	CHECK(buffer <= gl_buffer_count && !gl_buffers[buffer].deleted, "a buffer that is there");
	if (buffer)
	{
		CHECK(gl_buffers[buffer].holds == NOT_BOUND_YET || gl_buffers[buffer].holds == holds,
			"buffer %u is bound for both vertices and indices, which WebGL refuses", buffer);
		gl_buffers[buffer].holds = holds;
	}
	if (target == GL_ARRAY_BUFFER)
		gl_array_buffer_bound = buffer;
	else
		gl_arrays[gl_array_bound].element_array_buffer = buffer;
}

static void glBufferData(GLenum target, GLsizeiptr size, const void *data, GLenum usage)
{
	struct gl_buffer *buffer = gl_bound_buffer(target);

	(void)usage;
	browser_calls++;
	free(buffer->bytes);
	buffer->bytes = malloc((size_t)size + 1);
	buffer->size = (unsigned long)size;
	if (data)
		memcpy(buffer->bytes, data, (size_t)size);
	else
		memset(buffer->bytes, 0xee, (size_t)size);
}

static void glBufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, const void *data)
{
	struct gl_buffer *buffer = gl_bound_buffer(target);

	browser_calls++;
	buffer_writes++;
	CHECK((unsigned long)offset + (unsigned long)size <= buffer->size, "a write within the buffer");
	memcpy(buffer->bytes + offset, data, (size_t)size);
}

static void glDeleteBuffers(GLsizei count, const GLuint *names)
{
	browser_calls++;
	CHECK(count == 1 && *names && *names <= gl_buffer_count, "a buffer that is there");
	gl_buffers[*names].deleted = 1;
}

static void glGenVertexArrays(GLsizei count, GLuint *names)
{
	browser_calls++;
	arrays_made++;
	CHECK(count == 1 && gl_array_count + 1 < GL_ARRAYS, "one vertex array at a time, and not without end");
	*names = ++gl_array_count;
	gl_arrays[*names].made = 1;
}

static void glBindVertexArray(GLuint name)
{
	browser_calls++;
	CHECK(name <= gl_array_count && gl_arrays[name].made && !gl_arrays[name].deleted, "a vertex array that is there");
	gl_array_bound = name;
}

static void glDeleteVertexArrays(GLsizei count, const GLuint *names)
{
	browser_calls++;
	arrays_deleted++;
	CHECK(count == 1 && *names && *names <= gl_array_count && !gl_arrays[*names].deleted, "a vertex array deleted once");
	CHECK(gl_array_bound != *names, "the vertex array bound is deleted");
	gl_arrays[*names].deleted = 1;
}

static void glEnableVertexAttribArray(GLuint index)
{
	browser_calls++;
	CHECK(index < XGPU_VERTEX_ATTRIBUTE_COUNT, "an attribute");
	gl_arrays[gl_array_bound].attributes[index].enabled = 1;
}

static void glDisableVertexAttribArray(GLuint index)
{
	browser_calls++;
	CHECK(index < XGPU_VERTEX_ATTRIBUTE_COUNT, "an attribute");
	gl_arrays[gl_array_bound].attributes[index].enabled = 0;
}

static void gl_point(GLuint index, GLint size, GLenum type, GLsizei stride, const void *pointer, unsigned char integer)
{
	struct gl_attribute *attribute = &gl_arrays[gl_array_bound].attributes[index];

	browser_calls++;
	CHECK(index < XGPU_VERTEX_ATTRIBUTE_COUNT && gl_array_buffer_bound, "an attribute pointed into the buffer bound");
	/* (WebGL refuses an offset below nothing, and one that is not a multiple of the type's size) */
	CHECK((unsigned long)pointer <= gl_buffers[gl_array_buffer_bound].size,
		"register %u is pointed outside its buffer, at %ld", (unsigned)index, (long)pointer);
	CHECK((unsigned long)pointer % (type == GL_FLOAT || type == GL_UNSIGNED_INT ? 4 : type == GL_UNSIGNED_BYTE ? 1 : 2) == 0 &&
		(unsigned long)stride % (type == GL_FLOAT || type == GL_UNSIGNED_INT ? 4 : type == GL_UNSIGNED_BYTE ? 1 : 2) == 0,
		"register %u is pointed between two values of its type", (unsigned)index);
	attribute->buffer = gl_array_buffer_bound;
	attribute->size = size;
	attribute->type = type;
	attribute->stride = stride;
	attribute->offset = (unsigned long)pointer;
	attribute->integer = integer;
}

static void glVertexAttribPointer(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride,
	const void *pointer)
{
	(void)normalized;
	gl_point(index, size, type, stride, pointer, 0);
}

static void glVertexAttribIPointer(GLuint index, GLint size, GLenum type, GLsizei stride, const void *pointer)
{
	gl_point(index, size, type, stride, pointer, 1);
}

static void glVertexAttrib4fv(GLuint index, const float *value)
{
	browser_calls++;
	memcpy(gl_values[index], value, sizeof(gl_values[index]));
}

static void glVertexAttribI4ui(GLuint index, GLuint x, GLuint y, GLuint z, GLuint w)
{
	(void)index, (void)x, (void)y, (void)z, (void)w;
	CHECK(0, "no declaration here has packed attributes");
}

static void glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices)
{
	browser_calls++;
	CHECK(type == GL_UNSIGNED_SHORT || type == GL_UNSIGNED_INT, "16-bit or 32-bit indices");
	check_draw(mode, (unsigned long)count, type == GL_UNSIGNED_INT ? 4 : 2, (unsigned long)indices);
}

static void glDrawArrays(GLenum mode, GLint first, GLsizei count)
{
	browser_calls++;
	check_draw(mode, (unsigned long)count, 0, (unsigned long)first);
}
#endif

/* ---------- what the renderer's functions call besides the GL */

static int config_boolean(const char *name)
{
	CHECK(!strcmp(name, "debug.gpu_stable_vertex_arrays"), "the setting read is %s", name);
	return setting_stable;
}

static unsigned long config_changes(void)
{
	return setting_changes;
}

static BOOL prepare_draw(BOOL immediate)
{
	(void)immediate;
	device.draw_serial++;
	return TRUE;
}

static void trace_draw(const char *kind, D3DPRIMITIVETYPE type, unsigned long count, const float *first_vertex)
{
	(void)kind, (void)type, (void)count, (void)first_vertex;
}

static void gl_check_errors(const char *where)
{
	(void)where;
}

/* (port/web/src/web_gl_host.c's) */
static void host_gl_buffer_write(unsigned int target, unsigned int offset, unsigned int size, const void *data)
{
	glBufferSubData((GLenum)target, (GLintptr)offset, (GLsizeiptr)size, data);
}

static void draw_elements_base_vertex(GLenum mode, GLsizei count, GLenum type, const void *indices, GLint base_vertex)
{
	(void)mode, (void)count, (void)type, (void)indices, (void)base_vertex;
	CHECK(0, "WebGL has no base vertex");
}

#define glDrawElementsBaseVertex draw_elements_base_vertex

#ifdef PICTURES
/* (the browser's, counted: a run of the pictures says whether the vertex arrays' cache filled) */
static unsigned long pictures_arrays_deleted;

static void pictures_delete_vertex_arrays(GLsizei count, const GLuint *names)
{
	pictures_arrays_deleted += (unsigned long)count;
	glDeleteVertexArrays(count, names);
}

#define glDeleteVertexArrays pictures_delete_vertex_arrays
#endif

/* the mirror of the game's memory: two buffers of vertices, a segment of the memory each, written when the scenes'
vertices are made (they do not change). A range that lies in both segments is in neither buffer, as in the renderer. */
enum { SEGMENT_BYTES = 1 << 20, SEGMENTS = 2, OTHER_BYTES = 2 << 20 };

static unsigned char *mirror_memory, *other_memory;
static GLuint mirror_buffers[SEGMENTS];

static BOOL mirror_range(unsigned long address, unsigned long size, GLuint *buffer, unsigned long *offset,
	unsigned long *generation)
{
	unsigned long start = address - (unsigned long)mirror_memory, segment;

	if (!size || address < (unsigned long)mirror_memory || start + size > SEGMENT_BYTES * SEGMENTS)
		return FALSE;
	segment = start / SEGMENT_BYTES;
	if ((start + size - 1) / SEGMENT_BYTES != segment)
		return FALSE;
	*buffer = mirror_buffers[segment];
	*offset = start - segment * SEGMENT_BYTES;
	if (generation)
		*generation = 1;
	stats.mirrored_bytes += size;
	return TRUE;
}

#ifndef PICTURES
static unsigned heap_calls, refuse_growth;
#define malloc(n) (heap_calls++, malloc(n))
#define realloc(p, n) (heap_calls++, refuse_growth ? NULL : realloc(p, n))
#define free(p) (heap_calls++, free(p))
#endif
#include "under_test.inc"
#undef malloc
#undef realloc
#undef free

/* ---------- the scenes' vertices */

enum { VERTICES = 4000, MANY_VERTICES = 65540, ACROSS_FIRST = 100, CELL_VERTICES = 16384, CELLS = 12 };

/* position, colour (four floats) | two floats | position, D3DCOLOR | position */
static struct vertex_shader_object declaration_two =
{
	{ { 0, 0, D3DVSDT_FLOAT3, 12, 0 }, { 1, 0, D3DVSDT_FLOAT4, 16, 12 }, { 2, 1, D3DVSDT_FLOAT2, 8, 0 } }, 3, 0
};
static struct vertex_shader_object declaration_one =
{
	{ { 0, 0, D3DVSDT_FLOAT3, 12, 0 }, { 1, 0, D3DVSDT_FLOAT4, 16, 12 } }, 2, 0
};
static struct vertex_shader_object declaration_color =
{
	{ { 0, 0, D3DVSDT_FLOAT3, 12, 0 }, { 1, 0, D3DVSDT_D3DCOLOR, 4, 12 } }, 2, 0
};
static struct vertex_shader_object declaration_plain =
{
	{ { 0, 0, D3DVSDT_FLOAT3, 12, 0 } }, 1, 0
};

/* in the mirror: the wide vertices and their second stream; wide vertices whose first ACROSS_FIRST are the end of the
first segment and the rest the start of the second; many plain ones; plain ones that are a quad for each four, which
the cells draw their parts of. Not in it: vertices with a D3DCOLOR (a stream the renderer uploads, its colours' bytes
turned), and many plain ones for the quads */
static unsigned char *vertices_wide, *vertices_second, *vertices_across, *vertices_many, *vertices_cells, *vertices_color,
	*vertices_quads;
static unsigned long seed = 20261228;

static unsigned long random_number(void)
{
	seed = seed * 1103515245UL + 12345UL;
	return (seed >> 8) & 0xffffff;
}

static void put_floats(unsigned char *to, float a, float b, float c, float d, int count)
{
	float values[4];

	values[0] = a;
	values[1] = b;
	values[2] = c;
	values[3] = d;
	memcpy(to, values, (size_t)count * sizeof(float));
}

/* vertex number v of a grid `across` wide: vertices whose numbers are near each other are near each other */
static void put_position(unsigned char *to, unsigned long v, unsigned long across, unsigned long down)
{
	put_floats(to, -0.92f + 1.84f * (float)(v % across) / (float)(across - 1),
		-0.92f + 1.84f * (float)((v / across) % down) / (float)(down - 1), 0.0f, 0.0f, 3);
}

static void vertices_new(void)
{
	unsigned long v;

	mirror_memory = calloc(SEGMENT_BYTES * SEGMENTS, 1);
	other_memory = calloc(OTHER_BYTES, 1);
	CHECK(mirror_memory && other_memory, "memory for the vertices");
	vertices_wide = mirror_memory + 0x1000;
	vertices_second = mirror_memory + 0x40000;
	vertices_across = mirror_memory + SEGMENT_BYTES - ACROSS_FIRST * 28;
	vertices_many = mirror_memory + SEGMENT_BYTES + 0x20000;
	vertices_cells = mirror_memory + 0x50000;
	vertices_color = other_memory + 0x100;
	vertices_quads = other_memory + 0x20000;
	for (v = 0; v < VERTICES; v++)
	{
		put_position(vertices_wide + v * 28, v, 64, 63);
		put_floats(vertices_wide + v * 28 + 12, (float)(random_number() % 256) / 255.0f,
			(float)(random_number() % 256) / 255.0f, (float)(random_number() % 256) / 255.0f, 1.0f, 4);
		put_floats(vertices_second + v * 8, (float)(random_number() % 256) / 255.0f,
			(float)(random_number() % 256) / 255.0f, 0.0f, 0.0f, 2);
		put_position(vertices_across + v * 28, v + 13, 64, 63);
		put_floats(vertices_across + v * 28 + 12, (float)(random_number() % 256) / 255.0f, 0.25f,
			(float)(random_number() % 256) / 255.0f, 1.0f, 4);
		put_position(vertices_color + v * 16, v + 29, 64, 63);
		vertices_color[v * 16 + 12] = (unsigned char)random_number();
		vertices_color[v * 16 + 13] = (unsigned char)random_number();
		vertices_color[v * 16 + 14] = (unsigned char)random_number();
		vertices_color[v * 16 + 15] = 255;
	}
	for (v = 0; v < MANY_VERTICES; v++)
	{
		static const float corners[4][2] = { { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 1.0f, 1.0f }, { 0.0f, 1.0f } };
		unsigned long quad = v / 4;

		put_position(vertices_many + v * 12, v, 256, 256);
		/* (a quad for each four, in a grid of 128 by 128) */
		put_floats(vertices_quads + v * 12, -0.96f + 0.015f * ((float)(quad % 128) + 0.8f * corners[v % 4][0]),
			-0.96f + 0.015f * ((float)(quad / 128) + 0.8f * corners[v % 4][1]), 0.0f, 0.0f, 3);
	}
	for (v = 0; v < CELL_VERTICES; v++)
	{
		static const float corners[4][2] = { { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 1.0f, 1.0f }, { 0.0f, 1.0f } };
		unsigned long quad = v / 4;

		/* (a quad for each four, in a grid of 128 by 32) */
		put_floats(vertices_cells + v * 12, -0.96f + 0.015f * ((float)(quad % 128) + 0.8f * corners[v % 4][0]),
			-0.96f + 0.06f * ((float)(quad / 128) + 0.8f * corners[v % 4][1]), 0.0f, 0.0f, 3);
	}
	/* (what a register the declaration leaves out reads) */
	put_floats((unsigned char *)device.attributes[0], 0.0f, 0.0f, 0.0f, 1.0f, 4);
	put_floats((unsigned char *)device.attributes[1], 0.9f, 0.75f, 0.2f, 1.0f, 4);
	put_floats((unsigned char *)device.attributes[2], 0.1f, 0.3f, 0.0f, 0.0f, 4);
}

/* ---------- what each draw should read */

static struct
{
	BOOL active;
	GLenum mode;
	unsigned long count, drawn;
	/* the number of the stream's vertex that each vertex of the draw is */
	unsigned long vertices[100000];
} expected;

static void expect(GLenum mode, unsigned long count)
{
	CHECK(count <= sizeof(expected.vertices) / sizeof(expected.vertices[0]), "room to say what the draw reads");
	expected.active = TRUE;
	expected.mode = mode;
	expected.count = count;
	expected.drawn = 0;
}

static void expect_drawn(void)
{
#ifndef PICTURES
	CHECK(expected.drawn == 1, "the draw was made %lu times", expected.drawn);
#endif
	expected.active = FALSE;
}

#ifndef PICTURES
static unsigned long element_bytes(const struct vertex_element *element)
{
	return element->type == D3DVSDT_FLOAT4 ? 16 : element->type == D3DVSDT_FLOAT3 ? 12 : element->type == D3DVSDT_FLOAT2 ? 8 : 4;
}

/* the draw reads, for each of its vertices, the bytes of the stream's vertex Direct3D names (a D3DCOLOR's turned from
BGRA to RGBA), through the vertex array bound; a register the declaration leaves out reads the device's value */
static void check_draw(GLenum mode, unsigned long count, unsigned long index_bytes, unsigned long first)
{
	const struct vertex_shader_object *declaration = device.vertex_shader;
	const struct gl_array *array = &gl_arrays[gl_array_bound];
	const struct gl_buffer *indices = NULL;
	unsigned long used = 0, vertex, index;

	draws_made++;
	CHECK(expected.active && mode == expected.mode && count == expected.count,
		"a draw of %lu vertices where one of %lu is due", count, expected.count);
	expected.drawn++;
	if (index_bytes)
	{
		CHECK(array->element_array_buffer && !gl_buffers[array->element_array_buffer].deleted,
			"the draw's indices are in a buffer");
		indices = &gl_buffers[array->element_array_buffer];
		CHECK(first % index_bytes == 0 && first + count * index_bytes <= indices->size,
			"the draw's indices lie within their buffer");
	}
	for (index = 0; index < declaration->element_count; index++)
	{
		const struct vertex_element *element = &declaration->elements[index];
		const struct gl_attribute *attribute = &array->attributes[element->reg];

		if (!device.streams[element->stream].data || element->type == D3DVSDT_NONE)
			continue;
		used |= 1UL << element->reg;
		CHECK(attribute->enabled && attribute->buffer && !gl_buffers[attribute->buffer].deleted && !attribute->integer,
			"register %u reads from a buffer", (unsigned)element->reg);
		CHECK(attribute->type == (element->type == D3DVSDT_D3DCOLOR ? GL_UNSIGNED_BYTE : GL_FLOAT) &&
			(unsigned long)attribute->size * (element->type == D3DVSDT_D3DCOLOR ? 1 : 4) == element_bytes(element),
			"register %u is read as what the declaration says", (unsigned)element->reg);
	}
	for (index = 0; index < XGPU_VERTEX_ATTRIBUTE_COUNT; index++)
	{
		if (used & (1UL << index))
			continue;
		CHECK(!array->attributes[index].enabled, "register %lu, which the declaration leaves out, reads no buffer", index);
		CHECK(!memcmp(gl_values[index], device.attributes[index], sizeof(gl_values[index])),
			"register %lu, which the declaration leaves out, has the device's value", index);
	}
	for (vertex = 0; vertex < count; vertex++)
	{
		unsigned long read = first + vertex;

		if (index_bytes)
		{
			const unsigned char *at = indices->bytes + first + vertex * index_bytes;

			if (index_bytes == 2)
			{
				WORD value;

				memcpy(&value, at, sizeof(value));
				CHECK(value != 0xffff, "vertex %lu of the draw is a primitive restart", vertex);
				read = value;
			}
			else
			{
				GLuint value;

				memcpy(&value, at, sizeof(value));
				CHECK(value != 0xffffffffu, "vertex %lu of the draw is a primitive restart", vertex);
				read = value;
			}
		}
		for (index = 0; index < declaration->element_count; index++)
		{
			const struct vertex_element *element = &declaration->elements[index];
			const struct gl_attribute *attribute = &array->attributes[element->reg];
			const struct gl_buffer *buffer = &gl_buffers[attribute->buffer];
			unsigned long stride = device.streams[element->stream].stride, bytes = element_bytes(element);
			unsigned long at = attribute->offset + read * (unsigned long)attribute->stride;
			const unsigned char *want, *got;

			if (!(used & (1UL << element->reg)))
				continue;
			CHECK((unsigned long)attribute->stride == stride, "register %u steps by the stream's stride", (unsigned)element->reg);
			CHECK(at <= buffer->size && bytes <= buffer->size - at,
				"vertex %lu of the draw reads register %u outside its buffer", vertex, (unsigned)element->reg);
			want = (const unsigned char *)device.streams[element->stream].data + expected.vertices[vertex] * stride + element->offset;
			got = buffer->bytes + at;
			if (element->type == D3DVSDT_D3DCOLOR)
			{
				CHECK(got[0] == want[2] && got[1] == want[1] && got[2] == want[0] && got[3] == want[3],
					"vertex %lu of the draw does not read the colour of the stream's vertex %lu", vertex, expected.vertices[vertex]);
			}
			else
			{
				CHECK(!memcmp(got, want, bytes), "vertex %lu of the draw does not read register %u of the stream's vertex %lu",
					vertex, (unsigned)element->reg, expected.vertices[vertex]);
			}
		}
	}
}
#endif

/* ---------- draws */

struct array
{
	WORD *indices;
	unsigned long count;
};

/* triangles of vertices near each other, their indices from lowest up to (not including) limit */
static void array_fill(struct array *array, unsigned long lowest, unsigned long limit)
{
	unsigned long triangle;

	CHECK(array->count % 3 == 0 && limit > lowest + 70 && limit <= 65536, "an array of triangles");
	for (triangle = 0; triangle < array->count / 3; triangle++)
	{
		unsigned long first = lowest + random_number() % (limit - lowest - 67);

		array->indices[triangle * 3] = (WORD)first;
		array->indices[triangle * 3 + 1] = (WORD)(first + 1 + random_number() % 2);
		array->indices[triangle * 3 + 2] = (WORD)(first + 64 + random_number() % 2);
	}
	array->indices[0] = (WORD)lowest;
}

static void array_new(struct array *array, unsigned long count, unsigned long lowest, unsigned long limit)
{
	array->indices = malloc(count * sizeof(WORD));
	CHECK(array->indices, "memory for an array");
	array->count = count;
	array_fill(array, lowest, limit);
}

/* (as D3DDevice_SetVertexShader, D3DDevice_SetStreamSource and D3DDevice_SetIndices leave the device) */
static void streams_set(struct vertex_shader_object *declaration, const unsigned char *first, unsigned long first_stride,
	const unsigned char *second, unsigned long second_stride, unsigned long base_vertex_index)
{
	device.vertex_shader = declaration;
	device.streams[0].data = (unsigned long)first;
	device.streams[0].stride = first_stride;
	device.streams[1].data = (unsigned long)second;
	device.streams[1].stride = second_stride;
	device.base_vertex_index = base_vertex_index;
}

static void draw_indexed(const struct array *array)
{
	unsigned long index;

	expect(GL_TRIANGLES, array->count);
	for (index = 0; index < array->count; index++)
		expected.vertices[index] = device.base_vertex_index + array->indices[index];
	D3DDevice_DrawIndexedVertices(D3DPT_TRIANGLELIST, (UINT)array->count, array->indices);
	expect_drawn();
}

static void draw_quads(unsigned long start, unsigned long count)
{
	static const unsigned long corners[6] = { 0, 1, 2, 0, 2, 3 };
	unsigned long index;

	expect(GL_TRIANGLES, count / 4 * 6);
	for (index = 0; index < count / 4 * 6; index++)
		expected.vertices[index] = start + index / 6 * 4 + corners[index % 6];
	D3DDevice_DrawVertices(D3DPT_QUADLIST, (UINT)start, (UINT)count);
	expect_drawn();
}

static void draw_triangles(unsigned long start, unsigned long count)
{
	unsigned long index;

	expect(GL_TRIANGLES, count);
	for (index = 0; index < count; index++)
		expected.vertices[index] = start + index;
	D3DDevice_DrawVertices(D3DPT_TRIANGLELIST, (UINT)start, (UINT)count);
	expect_drawn();
}

/* ---------- the world */

enum { MODELS = 40, STRUCTURE = 24, STRUCTURE_INDICES = 1500, PICTURE_SIZE = 256, PICTURE_FRAMES = 420 };

static struct array models[MODELS], structure[STRUCTURE], high;

#ifdef PICTURES
static GLuint shader_new(GLenum type, const char *source)
{
	GLuint shader = glCreateShader(type);
	GLint compiled = 0;

	glShaderSource(shader, 1, &source, NULL);
	glCompileShader(shader);
	glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
	CHECK(compiled, "the scenes' shader compiles");
	return shader;
}

static void browser_new(void)
{
	EmscriptenWebGLContextAttributes attributes;
	EMSCRIPTEN_WEBGL_CONTEXT_HANDLE context;
	GLuint program;
	GLint linked = 0;

	emscripten_set_canvas_element_size("#canvas", PICTURE_SIZE, PICTURE_SIZE);
	emscripten_webgl_init_context_attributes(&attributes);
	attributes.majorVersion = 2;
	attributes.minorVersion = 0;
	attributes.alpha = 0;
	attributes.depth = 0;
	attributes.stencil = 0;
	attributes.antialias = 0;
	attributes.preserveDrawingBuffer = 1;
	context = emscripten_webgl_create_context("#canvas", &attributes);
	CHECK(context > 0, "WebGL 2 for the scenes");
	emscripten_webgl_make_context_current(context);
	printf("renderer: %s\n", (const char *)glGetString(GL_VERSION));
	program = glCreateProgram();
	glAttachShader(program, shader_new(GL_VERTEX_SHADER,
		"#version 300 es\n"
		"in vec4 a0;\nin vec4 a1;\nin vec4 a2;\nout vec4 color;\n"
		"void main() { gl_Position = vec4(a0.xyz, 1.0); color = vec4(a1.rgb * 0.8 + vec3(a2.xy, 0.0) * 0.2, 1.0); }\n"));
	glAttachShader(program, shader_new(GL_FRAGMENT_SHADER,
		"#version 300 es\nprecision highp float;\nin vec4 color;\nout vec4 result;\nvoid main() { result = color; }\n"));
	/* (a register is its attribute's location, as the renderer's programs have it) */
	glBindAttribLocation(program, 0, "a0");
	glBindAttribLocation(program, 1, "a1");
	glBindAttribLocation(program, 2, "a2");
	glLinkProgram(program);
	glGetProgramiv(program, GL_LINK_STATUS, &linked);
	CHECK(linked, "the scenes' program links");
	glUseProgram(program);
	glViewport(0, 0, PICTURE_SIZE, PICTURE_SIZE);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_BLEND);
	glDisable(GL_CULL_FACE);
}

/* the frame's pixels, hashed two ways, and how many of them a draw coloured */
static void picture_report(unsigned long frame)
{
	static unsigned char pixels[PICTURE_SIZE * PICTURE_SIZE * 4];
	unsigned long first = 2166136261UL, second = 5381UL, covered = 0, index;

	glReadPixels(0, 0, PICTURE_SIZE, PICTURE_SIZE, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	for (index = 0; index < sizeof(pixels); index++)
	{
		first = ((first ^ pixels[index]) * 16777619UL) & 0xffffffffUL;
		second = (second * 33UL + pixels[index]) & 0xffffffffUL;
	}
	for (index = 0; index < sizeof(pixels); index += 4)
		covered += pixels[index] != pixels[0] || pixels[index + 1] != pixels[1] || pixels[index + 2] != pixels[2];
	printf("frame %lu pixels %08lx %08lx covered %lu error %x\n", frame, first, second, covered, (unsigned)glGetError());
}
#endif

static void world_new(void)
{
	unsigned long index, ring, segment;

	vertices_new();
#ifdef PICTURES
	browser_new();
#else
	gl_arrays = calloc(GL_ARRAYS, sizeof(*gl_arrays));
	CHECK(gl_arrays, "memory for the vertex arrays");
	gl_arrays[0].made = 1;
#endif
	/* (as gl_initialize makes the device's vertex array, the frames' own buffers and the quads' indices) */
	glGenVertexArrays(1, &device.vertex_array);
	glBindVertexArray(device.vertex_array);
	for (ring = 0; ring < STREAM_BUFFER_RING; ring++)
	{
		glGenBuffers(1, &device.stream_buffers[ring]);
		glGenBuffers(1, &device.index_buffers[ring]);
		glBindBuffer(GL_ARRAY_BUFFER, device.stream_buffers[ring]);
		glBufferData(GL_ARRAY_BUFFER, STREAM_BUFFER_SIZE, NULL, GL_STREAM_DRAW);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, device.index_buffers[ring]);
		glBufferData(GL_ELEMENT_ARRAY_BUFFER, INDEX_BUFFER_SIZE, NULL, GL_STREAM_DRAW);
	}
	device.stream_buffer = device.stream_buffers[0];
	device.index_buffer = device.index_buffers[0];
#ifdef SEQUENTIAL_QUAD_VERTICES
	device.sequential_quad_buffer = create_sequential_quad_buffer();
#endif
	for (segment = 0; segment < SEGMENTS; segment++)
	{
		glGenBuffers(1, &mirror_buffers[segment]);
		glBindBuffer(GL_ARRAY_BUFFER, mirror_buffers[segment]);
		glBufferData(GL_ARRAY_BUFFER, SEGMENT_BYTES, mirror_memory + segment * SEGMENT_BYTES, GL_STATIC_DRAW);
	}
	xgpu_gl_state_invalidate();
	for (index = 0; index < MODELS; index++)
	{
		unsigned long lowest = index % 5 == 0 ? 0 : random_number() % 3000;

		array_new(&models[index], 60 + 3 * (random_number() % 40), lowest, lowest + 200 + random_number() % 500);
	}
	for (index = 0; index < STRUCTURE; index++)
		array_new(&structure[index], STRUCTURE_INDICES, index * 50, index * 50 + 600);
	array_new(&high, 300, 65000, 65536);
}

/* (as D3DDevice_Swap ends a frame and begins the ring's next) */
static void frame_end(void)
{
	glBindVertexArray(device.vertex_array);
	xgpu_gl_state_invalidate();
	device.buffer_ring = (device.buffer_ring + 1) % STREAM_BUFFER_RING;
	device.stream_buffer = device.stream_buffers[device.buffer_ring];
	device.index_buffer = device.index_buffers[device.buffer_ring];
	device.stream_offset = 0;
	device.index_offset = 0;
	web_chunks_begin_frame();
#ifdef VERTEX_ARRAY_CACHE_SWEEP_SLOTS
	vertex_array_cache_sweep();
#endif
	device.frame++;
}

/* unindexed draws of parts of one buffer of the mirror's, from other first vertices each frame, as the game draws its
detail objects a cell at a time: quads, quads whose first vertex is not the first of a quad of the buffer's, triangles,
and quads that end at and just past the last index the buffer written once has */
static void frame_cells(unsigned long frame)
{
	unsigned long cell;

	streams_set(&declaration_plain, vertices_cells, 12, NULL, 0, 0);
	for (cell = 0; cell < CELLS; cell++)
		draw_quads(((frame * 5 + cell * 331) % 3900) * 4, 4 * (6 + cell));
	draw_quads(((frame * 3) % 3000) * 4 + 2, 40);
	draw_triangles(((frame * 7) % 4000) * 4 + 1, 60);
	draw_triangles(0, 12);
	streams_set(&declaration_plain, vertices_many, 12, NULL, 0, 0);
	draw_quads(65132 + 4 * (frame % 2), 400);
}

/* a frame of every kind of draw. Moving, the structure's arrays are made again, from another smallest index each */
static void frame_draw(unsigned long frame, BOOL moving)
{
	unsigned long index, pass;

#ifdef PICTURES
	glClearColor(0.05f, 0.05f, 0.1f, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT);
#endif
	if (moving)
	{
		for (index = 0; index < STRUCTURE; index++)
		{
			unsigned long lowest = (frame * 37 + index * 131) % 2400;

			array_fill(&structure[index], lowest, lowest + 400 + index * 30);
		}
		/* (among its indices the one WebGL takes for a primitive restart) */
		array_fill(&high, 64000 + (frame * 7) % 1000, 65536);
		high.indices[5] = 0xffff;
	}
	/* the models: arrays that stay, in a shader of two passes, the second with one stream less */
	for (pass = 0; pass < 2; pass++)
	{
		for (index = 0; index < MODELS; index++)
		{
			if (pass == 0)
				streams_set(&declaration_two, vertices_wide, 28, vertices_second, 8, (index % 3) * 16);
			else
				streams_set(&declaration_one, vertices_wide, 28, NULL, 0, (index % 3) * 16);
			draw_indexed(&models[index]);
		}
	}
	/* the structure, in its passes: two streams of the mirror's, one, then for some of the arrays vertices the mirror
	has not, and vertices the mirror's two segments share */
	for (pass = 0; pass < 4; pass++)
	{
		for (index = 0; index < STRUCTURE; index++)
		{
			if (pass == 0)
				streams_set(&declaration_two, vertices_wide, 28, vertices_second, 8, 0);
			else if (pass == 1)
				streams_set(&declaration_one, vertices_wide, 28, NULL, 0, 0);
			else if (pass == 2 && index % 4 == 0)
				streams_set(&declaration_color, vertices_color, 16, NULL, 0, 0);
			else if (pass == 3 && index % 6 == 1)
				streams_set(&declaration_one, vertices_across, 28, NULL, 0, 0);
			else
				continue;
			draw_indexed(&structure[index]);
		}
	}
	streams_set(&declaration_plain, vertices_many, 12, NULL, 0, 0);
	draw_indexed(&high);
	draw_indexed(&high);
	/* unindexed: quads from the mirror and from an upload, triangles, and now and then as many quads as the buffer
	written once has indices for */
	streams_set(&declaration_one, vertices_wide, 28, NULL, 0, 0);
	draw_quads((frame * 4) % 1000, 4 * (8 + frame % 24));
	draw_triangles((frame * 3) % 500 + 1000, 30);
	streams_set(&declaration_color, vertices_color, 16, NULL, 0, 0);
	draw_quads((frame * 8) % 2000, 4 * (4 + frame % 16));
	if (frame % 60 == 7)
	{
		streams_set(&declaration_plain, vertices_quads, 12, NULL, 0, 0);
		draw_quads(0, 65532);
	}
	frame_cells(frame);
	frame_end();
}

/* (the camera moves, stands still for a while, and moves again) */
static BOOL frame_moves(unsigned long frame)
{
	return frame < 100 || frame >= 130;
}

int main(int argc, char **argv)
{
	const char *case_name = argc == 2 ? argv[1] : "";
	unsigned long frame;

#ifdef PICTURES
	/* long enough for the caches to fill: the vertex arrays', and the kept index arrays' */
	unsigned long most_deleted = 0;

	(void)case_name;
	setting_stable = PICTURES_STABLE;
	world_new();
	for (frame = 0; frame < PICTURE_FRAMES; frame++)
	{
		unsigned long deleted_before = pictures_arrays_deleted;

		frame_draw(frame, frame_moves(frame));
		picture_report(frame);
		if (pictures_arrays_deleted - deleted_before > most_deleted)
			most_deleted = pictures_arrays_deleted - deleted_before;
	}
	printf("pictures done: %d frames, vertex arrays deleted %lu, most in a frame %lu, kept index arrays forgotten %lu times\n",
		PICTURE_FRAMES, pictures_arrays_deleted, most_deleted, index_cache.epoch - 1);
	return 0;
#else
	world_new();
	CASE("scratch-release")
	{
		void *original = device.index_scratch;
		unsigned long capacity = device.index_scratch_size, count;

		CHECK(original && capacity, "no scratch for initial quads");
		heap_calls = 0;
		CHECK(!quad_indices(NULL, ~0UL, &count) && !count && !heap_calls, "overflow in quad expansion");
		CHECK(!index_scratch(~0UL / sizeof(GLuint), sizeof(GLuint)) && !heap_calls, "upload rounding overflow");
		refuse_growth = 1;
		CHECK(!index_scratch(0x20000000UL, sizeof(GLuint)) && !heap_calls, "overflow in signed GL buffer size");
		CHECK(!index_scratch(capacity, sizeof(GLuint)), "expected allocation failure");
		refuse_growth = 0;
		CHECK(device.index_scratch_size == capacity && index_scratch(4, sizeof(WORD)) == original,
			"failed growth lost the old allocation");
		heap_calls = 0;
		D3DDevice_Release();
		CHECK(heap_calls == 1 && !device.index_scratch && !device.index_scratch_size, "release did not free index scratch");
		heap_calls = 0;
		CHECK(create_sequential_quad_buffer() && heap_calls, "new device used old scratch");
		D3DDevice_Release();
		return 0;
	}
	CASE("scratch")
	{
		WORD quad[] = { 9, 12, 17, 10 };
		WORD wide[] = { 0, 15, 65535, 21 };
		WORD kept[] = { 10, 11, 12 };
		struct array triangle = { quad, 3 }, full = { wide, 3 }, stable = { kept, 3 };
		unsigned long index;
		static const unsigned corners[] = { 0, 1, 2, 0, 2, 3 };

		for (frame = 0; frame < 2 * STREAM_BUFFER_RING + 4; frame++)
		{
			heap_calls = 0;
			streams_set(&declaration_plain, vertices_quads, 12, NULL, 0, 0);
			draw_quads(0, 65540);
			streams_set(&declaration_plain, vertices_many, 12, NULL, 0, 0);
			quad[0] = 4 + frame % 4;
			draw_indexed(&triangle);
			/* Keep an array after warm-up so the cache writes it to every ring buffer. */
			if (frame == STREAM_BUFFER_RING + 1)
				kept[0]++;
			draw_indexed(&stable);
			draw_indexed(&full);
			for (index = 0; index < 2; index++)
			{
				WORD *source = index ? wide : quad;
				unsigned long at;

				expect(GL_TRIANGLES, 6);
				for (at = 0; at < 6; at++)
					expected.vertices[at] = source[corners[at]];
				D3DDevice_DrawIndexedVertices(D3DPT_QUADLIST, 4, source);
				expect_drawn();
			}
			if (frame >= STREAM_BUFFER_RING + 2)
				CHECK(!heap_calls, "%u heap calls after warm-up", heap_calls);
			frame_end();
		}
		return 0;
	}
	CASE("all-quads")
	{
		streams_set(&declaration_plain, vertices_quads, 12, NULL, 0, 0);
		draw_quads(0, 65536);
		draw_quads(0, 65540);
		draw_quads(4, 65536);
		draw_quads(0, 4);
		return 0;
	}
	CASE("full-range")
	{
		WORD indices[] = { 0, 1, 65535 };
		struct array all = { indices, 3 };

		streams_set(&declaration_plain, vertices_many, 12, NULL, 0, 0);
		for (frame = 0; frame < STREAM_BUFFER_RING + 2; frame++)
		{
			setting_stable = frame % 2;
			setting_changes++;
			draw_indexed(&all);
			draw_indexed(&all);
			frame_end();
		}
		return 0;
	}
	CASE("draws")
	{
		/* every draw reads the vertices Direct3D names */
		for (frame = 0; frame < 240; frame++)
			frame_draw(frame, frame_moves(frame));
		CHECK(draws_made > 240 * 100, "the frames' draws were made");
		return 0;
	}
	CASE("draws-stable")
	{
		/* and with the indices of arrays made again sent as they are */
		setting_stable = TRUE;
		for (frame = 0; frame < 240; frame++)
			frame_draw(frame, frame_moves(frame));
		CHECK(draws_made > 240 * 100, "the frames' draws were made");
		return 0;
	}
	CASE("switched")
	{
		/* the setting changed while playing */
		for (frame = 0; frame < 240; frame++)
		{
			if (frame % 7 == 3)
			{
				setting_stable = !setting_stable;
				setting_changes++;
			}
			frame_draw(frame, frame_moves(frame));
		}
		return 0;
	}
#ifdef SETUP_STREAMS_FROM
	CASE("stepped-back")
	{
		/* setup_streams_from itself: the attributes started back by an array's smallest index, the indices as they are
		read the vertices the rebased ones read from the smallest on. Back only when every stream is the mirror's and
		the vertices before the smallest are in the same buffer of it */
		unsigned long index, pass, at, stepped = 0;

		for (frame = 0; frame < 60; frame++)
		{
			for (index = 0; index < STRUCTURE; index++)
			{
				unsigned long lowest = (frame * 37 + index * 131) % 2400;

				array_fill(&structure[index], lowest, lowest + 400 + index * 30);
			}
			for (pass = 0; pass < 4; pass++)
			{
				for (index = 0; index < STRUCTURE; index++)
				{
					const struct array *array = &structure[index];
					unsigned long minimum = 0xffff, maximum = 0, back, offset;
					WORD *sent = malloc(array->count * sizeof(WORD));

					CHECK(sent, "memory for the indices sent");
					if (pass == 0)
						streams_set(&declaration_two, vertices_wide, 28, vertices_second, 8, (index % 3) * 16);
					else if (pass == 1)
						streams_set(&declaration_one, vertices_wide, 28, NULL, 0, 0);
					else if (pass == 2)
						streams_set(&declaration_color, vertices_color, 16, NULL, 0, 0);
					else
						streams_set(&declaration_one, vertices_across, 28, NULL, 0, 0);
					for (at = 0; at < array->count; at++)
					{
						if (array->indices[at] < minimum)
							minimum = array->indices[at];
						if (array->indices[at] > maximum)
							maximum = array->indices[at];
					}
					prepare_draw(FALSE);
					back = setup_streams_from(device.base_vertex_index + minimum, maximum - minimum + 1, minimum);
					CHECK(back == (pass < 2 ? minimum : 0), "pass %lu: the attributes start %lu vertices back for a smallest index of %lu",
						pass, back, minimum);
					stepped += back != 0;
					for (at = 0; at < array->count; at++)
						sent[at] = (WORD)(array->indices[at] - (back ? 0 : minimum));
					offset = index_upload(sent, array->count * sizeof(WORD));
					free(sent);
					state_element_array_buffer(device.index_buffer);
					expect(GL_TRIANGLES, array->count);
					for (at = 0; at < array->count; at++)
						expected.vertices[at] = device.base_vertex_index + array->indices[at];
					glDrawElements(GL_TRIANGLES, (GLsizei)array->count, GL_UNSIGNED_SHORT, (const void *)offset);
					expect_drawn();
				}
			}
			frame_end();
		}
		CHECK(stepped > 60 * STRUCTURE, "draws with their attributes started back: %lu", stepped);
		/* a stream without a stride: its attributes start at the same place whatever the first vertex is, so they
		are never started back, and the indices are rebased as before */
		streams_set(&declaration_plain, vertices_many, 0, NULL, 0, 0);
		prepare_draw(FALSE);
		CHECK(setup_streams_from(40, 1, 40) == 0, "a stream without a stride has its attributes started back");
		return 0;
	}
#endif
	if (!strcmp(case_name, "calls") || !strcmp(case_name, "calls-stable") || !strcmp(case_name, "cells") ||
		!strcmp(case_name, "cells-stable"))
	{
		/* the browser's calls for a frame while the camera moves, once the caches have what stays: of the whole scene,
		or of its unindexed draws alone */
		enum { FIRST = 100, FRAMES = 300 };
		unsigned long calls = 0, made = 0, deleted = 0, writes = 0, most_deleted = 0;
		BOOL cells = !strncmp(case_name, "cells", 5);

		setting_stable = !strcmp(case_name, "calls-stable") || !strcmp(case_name, "cells-stable");
		for (frame = 0; frame < FRAMES; frame++)
		{
			unsigned long deleted_before = arrays_deleted;

			if (frame == FIRST)
			{
				calls = browser_calls;
				made = arrays_made;
				deleted = arrays_deleted;
				writes = buffer_writes;
			}
			if (cells)
			{
				frame_cells(frame);
				frame_end();
			}
			else
			{
				frame_draw(frame, TRUE);
			}
			if (frame >= FIRST && arrays_deleted - deleted_before > most_deleted)
				most_deleted = arrays_deleted - deleted_before;
		}
		printf("calls %lu vertex-arrays-made %lu vertex-arrays-deleted %lu most-deleted-in-a-frame %lu buffer-writes %lu\n",
			(browser_calls - calls) / (FRAMES - FIRST), (arrays_made - made) / (FRAMES - FIRST),
			(arrays_deleted - deleted) / (FRAMES - FIRST), most_deleted, (buffer_writes - writes) / (FRAMES - FIRST));
		return 0;
	}
	CHECK(0, "unknown case %s", case_name);
	return 1;
#endif
}
