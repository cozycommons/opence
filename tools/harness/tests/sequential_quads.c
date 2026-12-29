/* The renderer's unindexed quads (d3d8_gl.c: quad_indices, create_sequential_quad_buffer, draw_sequential_quads) against
a GL that keeps each buffer's bytes: what a draw reads from the buffer written once must be what it read from indices
made for it. WEB_BUILD compiles the web build's variant. */
#include "harness.h"
#include "build.h"

#ifdef WEB_BUILD
#define HALO_GLES 1
#define HALO_WEB 1
#endif

typedef unsigned short WORD;
typedef unsigned int GLuint;
typedef int GLint;
typedef int GLsizei;
typedef unsigned int GLenum;

#define GL_ELEMENT_ARRAY_BUFFER 1
#define GL_STATIC_DRAW 2
#define GL_BUFFER_SIZE 3
#define GL_TRIANGLES 4
#define GL_UNSIGNED_SHORT 5
#define GL_UNSIGNED_INT 6

enum { BUFFERS = 4, STREAM = 1 };

static struct
{
	GLuint index_buffer, sequential_quad_buffer;
	void *index_scratch;
	unsigned long index_scratch_size;
} device;
static struct { WORD *indices; unsigned long count; } buffers[BUFFERS];
static GLuint bound, made, deleted;
/* the size the driver says the buffer has, less this */
static unsigned long short_by;
static int size_unanswered;
static unsigned long uploads, upload_offset;
/* the latest draw's indices as the GPU reads them */
static unsigned char *drawn;
static unsigned long index_bytes;
static unsigned long drawn_count;

static void glGenBuffers(GLsizei count, GLuint *names)
{
	CHECK(count == 1 && made + 2 < BUFFERS, "one buffer at a time, and few");
	*names = ++made + STREAM;
}

static void glBindBuffer(GLenum target, GLuint buffer)
{
	CHECK(target == GL_ELEMENT_ARRAY_BUFFER, "an index buffer");
	bound = buffer;
}

static void state_element_array_buffer(GLuint buffer)
{
	bound = buffer;
}

static void store(GLuint buffer, unsigned long offset, const void *data, unsigned long size)
{
	CHECK(buffer && buffer < BUFFERS && offset % sizeof(WORD) == 0 && size % sizeof(WORD) == 0, "a buffer of indices");
	if (buffers[buffer].count < (offset + size) / sizeof(WORD))
	{
		buffers[buffer].count = (offset + size) / sizeof(WORD);
		buffers[buffer].indices = realloc(buffers[buffer].indices, offset + size);
	}
	memcpy((char *)buffers[buffer].indices + offset, data, size);
}

static void glBufferData(GLenum target, unsigned long size, const void *data, GLenum usage)
{
	CHECK(target == GL_ELEMENT_ARRAY_BUFFER && usage == GL_STATIC_DRAW && data, "the quads' own buffer");
	buffers[bound].count = 0;
	store(bound, 0, data, size);
}

#ifndef WEB_BUILD
static void glGetBufferParameteriv(GLenum target, GLenum name, GLint *value)
{
	CHECK(target == GL_ELEMENT_ARRAY_BUFFER && name == GL_BUFFER_SIZE, "the buffer's size");
	/* (a question the driver fails leaves the value as it was) */
	if (!size_unanswered)
		*value = (GLint)(buffers[bound].count * sizeof(WORD) - short_by);
}
#endif

static void glDeleteBuffers(GLsizei count, const GLuint *names)
{
	CHECK(count == 1, "one buffer at a time");
	deleted = *names;
}

/* (d3d8_gl.c's: the draw's own indices, into the frame's buffer) */
static unsigned long index_upload(const void *data, unsigned long size)
{
	upload_offset += 64;
	uploads++;
	bound = STREAM;
	store(STREAM, upload_offset, data, size);
	return upload_offset;
}

static void glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *offset)
{
	CHECK(mode == GL_TRIANGLES && (type == GL_UNSIGNED_SHORT || type == GL_UNSIGNED_INT), "triangles");
	index_bytes = type == GL_UNSIGNED_SHORT ? sizeof(WORD) : sizeof(GLuint);
	CHECK(bound && (unsigned long)offset + (unsigned long)count * index_bytes <= buffers[bound].count * sizeof(WORD),
		"the draw reads past the buffer bound");
	drawn = (unsigned char *)buffers[bound].indices + (unsigned long)offset;
	drawn_count = (unsigned long)count;
}

#include "under_test.inc"

/* the draw of this many vertices reads the indices made for it */
static void check_draw(unsigned long vertices)
{
	unsigned long expected_count, index;
	static const unsigned corners[6] = { 0, 1, 2, 0, 2, 3 };

	expected_count = vertices / 4 * 6;
	drawn = NULL;
	drawn_count = 0;
	draw_sequential_quads(vertices);
	CHECK(drawn_count == expected_count, "%lu vertices drew %lu indices, not %lu", vertices, drawn_count, expected_count);
#ifdef WEB_BUILD
	CHECK(index_bytes == (vertices >= 65536 ? sizeof(GLuint) : sizeof(WORD)), "avoid WebGL primitive restart");
#else
	CHECK(index_bytes == sizeof(WORD), "desktop indices");
#endif
	for (index = 0; index < expected_count; index++)
	{
		GLuint value = index_bytes == sizeof(WORD) ? ((WORD *)drawn)[index] : ((GLuint *)drawn)[index];

		WORD expected = (WORD)(index / 6 * 4 + corners[index % 6]);

		CHECK(value == expected, "%lu vertices: index %lu is %u, not %u", vertices, index,
			(unsigned)value, (unsigned)expected);
	}
}

int main(int argc, char **argv)
{
	static const unsigned long sizes[] = { 4, 5, 7, 8, 12, 400, 4096, 65528, 65532 };
	const char *case_name = argc == 2 ? argv[1] : "";
	unsigned long index;

	device.index_buffer = STREAM;
	CASE("same-indices")
	{
		device.sequential_quad_buffer = create_sequential_quad_buffer();
		CHECK(device.sequential_quad_buffer && bound == device.index_buffer && !deleted,
			"made and kept, and the frame's buffer bound again");
		for (index = 0; index < sizeof(sizes) / sizeof(sizes[0]); index++)
			check_draw(sizes[index]);
		CHECK(!uploads, "a draw the buffer holds uploaded indices of its own");
		return 0;
	}
	CASE("no-restart-index")
	{
		GLuint quads = device.sequential_quad_buffer = create_sequential_quad_buffer();

		CHECK(quads, "made");
#ifdef WEB_BUILD
		for (index = 0; index < buffers[quads].count; index++)
			CHECK(buffers[quads].indices[index] != 0xffff, "index %lu is WebGL 2's primitive restart", index);
#endif
		CHECK(buffers[quads].count == SEQUENTIAL_QUAD_VERTICES / 4 * 6, "two triangles a quad");
		return 0;
	}
	CASE("longer-draws")
	{
		/* (past the buffer: indices of the draw's own, as before it was there) */
		device.sequential_quad_buffer = create_sequential_quad_buffer();
		check_draw(SEQUENTIAL_QUAD_VERTICES + 4);
		CHECK(uploads == 1, "a draw longer than the buffer read it");
		check_draw(8);
		CHECK(uploads == 1, "and the next short one did not");
		return 0;
	}
	CASE("no-buffer")
	{
		/* (none could be made: every draw's own indices) */
		check_draw(8);
		check_draw(400);
		CHECK(uploads == 2, "draws without the buffer upload their indices");
		return 0;
	}
#ifndef WEB_BUILD
	CASE("short-buffer")
	{
		short_by = 2;
		device.sequential_quad_buffer = create_sequential_quad_buffer();
		CHECK(!device.sequential_quad_buffer && deleted, "a buffer the driver made too small is not drawn from");
		return 0;
	}
	CASE("size-unanswered")
	{
		size_unanswered = TRUE;
		device.sequential_quad_buffer = create_sequential_quad_buffer();
		CHECK(!device.sequential_quad_buffer && deleted, "a buffer whose size the driver does not say is not drawn from");
		return 0;
	}
#endif
	CHECK(0, "unknown case %s", case_name);
	return 1;
}
