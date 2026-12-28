/* The web build's kept index arrays (d3d8_gl.c: index_cache_get, index_cache_begin_frame, index_cache_write) against a GL
that keeps each buffer's bytes, drawn as D3DDevice_DrawIndexedVertices draws: a draw from the buffers must read the
indices it was given, less their smallest; arrays that stay are kept, and arrays made again each frame take no room. */
#include "harness.h"

typedef unsigned short WORD;
typedef unsigned int GLuint;
typedef unsigned int GLenum;
typedef int GLsizei;
typedef int BOOL;

#define GL_ELEMENT_ARRAY_BUFFER 1
#define GL_STATIC_DRAW 2

enum { GL_BUFFERS = 1024 };

static struct { unsigned long frame, buffer_ring; } device;
static struct { unsigned char *bytes; unsigned long size; } gl_buffers[GL_BUFFERS];
static GLuint gl_buffer_count, gl_bound;
/* what index_cache_write has written into the frames' buffers */
static unsigned long cache_writes, cache_bytes;

static void glGenBuffers(GLsizei count, GLuint *names)
{
	CHECK(count == 1 && gl_buffer_count + 1 < GL_BUFFERS, "one buffer at a time, and no more than the pages");
	*names = ++gl_buffer_count;
}

static void state_element_array_buffer(GLuint buffer)
{
	gl_bound = buffer;
}

static void glBufferData(GLenum target, unsigned long size, const void *data, GLenum usage)
{
	CHECK(target == GL_ELEMENT_ARRAY_BUFFER && usage == GL_STATIC_DRAW && !data && gl_bound, "a page's storage");
	free(gl_buffers[gl_bound].bytes);
	gl_buffers[gl_bound].bytes = malloc(size);
	gl_buffers[gl_bound].size = size;
	memset(gl_buffers[gl_bound].bytes, 0xee, size);
}

static void host_gl_buffer_write(unsigned int target, unsigned int offset, unsigned int size, const void *data)
{
	CHECK(target == GL_ELEMENT_ARRAY_BUFFER && gl_bound && offset + size <= gl_buffers[gl_bound].size,
		"a write within the page bound");
	memcpy(gl_buffers[gl_bound].bytes + offset, data, size);
	cache_writes++;
	cache_bytes += size;
}

#include "under_test.inc"

/* ---------- the scene */

enum { MODELS = 300, STRUCTURE = 60, STRUCTURE_PASSES = 4, POOL = 400000 };

static WORD pool[POOL];
static unsigned long pool_used;
static struct array { WORD *indices; unsigned long count; } models[MODELS], structure[STRUCTURE];
static unsigned long model_bytes;
static unsigned long seed = 12345;

static unsigned long random_number(void)
{
	seed = seed * 1103515245UL + 12345UL;
	return (seed >> 8) & 0xffffff;
}

static void array_fill(struct array *array)
{
	unsigned long base = random_number() % 20000, index;

	for (index = 0; index < array->count; index++)
		array->indices[index] = (WORD)(base + random_number() % (array->count + 7));
}

static void array_new(struct array *array, unsigned long count)
{
	CHECK(pool_used + count <= POOL, "room for the scene");
	array->indices = pool + pool_used;
	array->count = count;
	pool_used += count;
	array_fill(array);
}

static void scene_new(void)
{
	unsigned long index;

	for (index = 0; index < MODELS; index++)
	{
		array_new(&models[index], 30 + random_number() % 570);
		model_bytes += models[index].count * sizeof(WORD);
	}
	for (index = 0; index < STRUCTURE; index++)
		array_new(&structure[index], 1500 + random_number() % 1500);
}

/* one draw, as D3DDevice_DrawIndexedVertices makes it; TRUE if it drew from the kept buffers, and then what it read there
is what it was given */
static BOOL draw(const struct array *array)
{
	unsigned long minimum = 0, maximum = 0, offset = 0, low = 0xffff, high = 0, index;
	GLuint buffer = 0;
	const WORD *read;

	if (!index_cache_get(array->indices, array->count, &minimum, &maximum, &buffer, &offset))
		return FALSE;
	for (index = 0; index < array->count; index++)
	{
		if (array->indices[index] < low)
			low = array->indices[index];
		if (array->indices[index] > high)
			high = array->indices[index];
	}
	CHECK(minimum == low && maximum == high, "a kept array's extent is %lu to %lu, not %lu to %lu", minimum, maximum, low, high);
	CHECK(buffer && buffer < GL_BUFFERS && offset + array->count * sizeof(WORD) <= gl_buffers[buffer].size,
		"a kept array lies within its page");
	read = (const WORD *)(gl_buffers[buffer].bytes + offset);
	for (index = 0; index < array->count; index++)
		CHECK(read[index] == (WORD)(array->indices[index] - low), "index %lu of a kept array is not the draw's", index);
	return TRUE;
}

static void frame_end(void)
{
	device.frame++;
	device.buffer_ring = (device.buffer_ring + 1) % STREAM_BUFFER_RING;
}

/* a frame's draws: each model twice (a shader of two passes), and the structure's arrays once for each of its passes,
made again first if the camera moves; the models and the structure's draws that came from the buffers */
static void frame_draw(BOOL moving, unsigned long *model_hits, unsigned long *structure_hits)
{
	unsigned long index, pass;

	*model_hits = *structure_hits = 0;
	if (moving)
	{
		for (index = 0; index < STRUCTURE; index++)
			array_fill(&structure[index]);
	}
	for (pass = 0; pass < STRUCTURE_PASSES; pass++)
	{
		for (index = 0; index < STRUCTURE; index++)
			*structure_hits += draw(&structure[index]);
	}
	for (pass = 0; pass < 2; pass++)
	{
		for (index = 0; index < MODELS; index++)
			*model_hits += draw(&models[index]);
	}
	frame_end();
}

int main(int argc, char **argv)
{
	const char *case_name = argc == 2 ? argv[1] : "";
	unsigned long frame, model_hits, structure_hits;

	scene_new();
	CASE("still")
	{
		/* nothing changes: everything is kept, each array written once into each frame's buffer */
		for (frame = 0; frame < 40; frame++)
		{
			frame_draw(FALSE, &model_hits, &structure_hits);
			if (frame >= 3)
				CHECK(model_hits == MODELS * 2 && structure_hits == STRUCTURE * STRUCTURE_PASSES,
					"frame %lu: %lu model and %lu structure draws from the buffers", frame, model_hits, structure_hits);
		}
		CHECK(index_cache.epoch == 1, "nothing forgotten");
		return 0;
	}
	CASE("moving")
	{
		/* the structure's arrays change each frame: the models' stay kept, and nothing else is written */
		for (frame = 0; frame < 900; frame++)
		{
			frame_draw(TRUE, &model_hits, &structure_hits);
			if (frame >= 3)
				CHECK(model_hits == MODELS * 2, "frame %lu: only %lu of the models' draws from the buffers", frame, model_hits);
			CHECK(!structure_hits, "frame %lu: an array made again was drawn from the buffers", frame);
		}
		CHECK(index_cache.epoch == 1, "the kept arrays were forgotten %lu times", index_cache.epoch - 1);
		CHECK(cache_bytes == model_bytes * STREAM_BUFFER_RING, "%lu bytes written into the buffers for %lu of models",
			cache_bytes, model_bytes * STREAM_BUFFER_RING);
		return 0;
	}
	CASE("stops-moving")
	{
		/* arrays never kept are kept as soon as before, once they stay the same */
		for (frame = 0; frame < 120; frame++)
			frame_draw(TRUE, &model_hits, &structure_hits);
		for (frame = 0; frame < 6; frame++)
			frame_draw(FALSE, &model_hits, &structure_hits);
		CHECK(structure_hits == STRUCTURE * STRUCTURE_PASSES, "%lu of the structure's draws from the buffers", structure_hits);
		return 0;
	}
	CASE("flicker")
	{
		/* an array that is the same for two frames in every three is given up on, then kept when it settles */
		unsigned long writes;

		for (frame = 0; frame < 300; frame++)
		{
			if (frame % 3 == 0)
				array_fill(&structure[0]);
			draw(&structure[0]);
			frame_end();
		}
		writes = cache_writes;
		CHECK(writes <= 2 * STREAM_BUFFER_RING, "written %lu times into the buffers", writes);
		for (frame = 0; frame < 80; frame++)
		{
			structure_hits = draw(&structure[0]);
			frame_end();
		}
		CHECK(structure_hits, "kept once it stayed the same");
		return 0;
	}
	CASE("same-slot")
	{
		/* arrays that begin at the same slot each have one of their own */
		struct array same[INDEX_CACHE_PROBES];
		unsigned long index, hits = 0;

		for (index = 0; index < INDEX_CACHE_PROBES; index++)
		{
			pool_used = POOL - (index + 1) * INDEX_CACHE_SLOTS;
			array_new(&same[index], 100);
		}
		for (frame = 0; frame < 8; frame++)
		{
			for (hits = 0, index = 0; index < INDEX_CACHE_PROBES; index++)
				hits += draw(&same[index]);
			frame_end();
		}
		CHECK(hits == INDEX_CACHE_PROBES, "%lu of %d arrays of one slot drawn from the buffers", hits, INDEX_CACHE_PROBES);
		return 0;
	}
	CHECK(0, "unknown case %s", case_name);
	return 1;
}
