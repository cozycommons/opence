/* The web build's indexed draws (d3d8_gl.c: D3DDevice_DrawIndexedVertices, the kept index arrays, index_upload and the
buffers it writes) against a GL that keeps each buffer's bytes. Every draw must read the indices it was given, less
their smallest, with the streams set up from that smallest vertex on; arrays that stay are kept, arrays made again each
frame take no room among the kept, and are uploaded once a frame, not once for each pass. */
#include "harness.h"

#define HALO_GLES
#define HALO_WEB
#define WINAPI
#define CONST const

typedef unsigned short WORD;
typedef unsigned int GLuint;
typedef unsigned int GLenum;
typedef unsigned int UINT;
typedef int GLint;
typedef int GLsizei;
typedef long GLsizeiptr;
typedef int BOOL;
typedef int D3DPRIMITIVETYPE;

enum { D3DPT_TRIANGLELIST = 5, D3DPT_QUADLIST = 8 };

#define GL_ELEMENT_ARRAY_BUFFER 1
#define GL_ARRAY_BUFFER 2
#define GL_STATIC_DRAW 3
#define GL_STREAM_DRAW 4
#define GL_UNSIGNED_SHORT 5
#define GL_TRIANGLES 6
#define GL_UNSIGNED_INT 7
/* (the frame's own buffer, which only a draw without memory for another is given) */
#define INDEX_BUFFER_SIZE (64 * 1024)
#define STREAM_BUFFER_SIZE (64 * 1024)

#include "constants.inc"

enum { GL_BUFFERS = 8192, BASE_VERTEX = 1000 };

static struct
{
	unsigned long frame, buffer_ring, draw_serial, index_serial, index_offset, index_capacity, stream_capacity;
	void *index_scratch;
	unsigned long index_scratch_size;
	unsigned long base_vertex_index;
	GLuint index_buffer, index_buffers[STREAM_BUFFER_RING], stream_buffers[STREAM_BUFFER_RING];
} device;
static struct { unsigned long streamed_bytes; } stats;
/* (WebGL has no base vertex) */
static struct { BOOL base_vertex; } xgpu_capabilities;

static struct { unsigned char *bytes; unsigned long size; BOOL kept; } gl_buffers[GL_BUFFERS];
static GLuint gl_buffer_count, gl_bound;
/* what was written into the kept arrays' buffers, and into the others */
static unsigned long cache_writes, cache_bytes, uploads;
/* the draw being made and the streams set up for it, and the draws made from the kept arrays' buffers */
static const struct array *drawing;
static unsigned long stream_first, stream_count, kept_draws, draws;
static BOOL no_memory;

static void *harness_realloc(void *pointer, unsigned long size)
{
	return no_memory ? NULL : realloc(pointer, size);
}

#define realloc(pointer, size) harness_realloc(pointer, size)

static void glGenBuffers(GLsizei count, GLuint *names)
{
	CHECK(count == 1 && gl_buffer_count + 1 < GL_BUFFERS, "one buffer at a time, and no more than a frame's draws need");
	*names = ++gl_buffer_count;
}

static void state_element_array_buffer(GLuint buffer)
{
	gl_bound = buffer;
}

static void state_array_buffer(GLuint buffer)
{
	(void)buffer;
}

static void glBufferData(GLenum target, GLsizeiptr size, const void *data, GLenum usage)
{
	CHECK(target == GL_ELEMENT_ARRAY_BUFFER && !data && gl_bound, "an index buffer's storage");
	free(gl_buffers[gl_bound].bytes);
	gl_buffers[gl_bound].bytes = malloc((size_t)size);
	gl_buffers[gl_bound].size = (unsigned long)size;
	gl_buffers[gl_bound].kept = usage == GL_STATIC_DRAW;
	memset(gl_buffers[gl_bound].bytes, 0xee, (size_t)size);
}

static void host_gl_buffer_write(unsigned int target, unsigned int offset, unsigned int size, const void *data)
{
	CHECK(target == GL_ELEMENT_ARRAY_BUFFER && gl_bound && offset + size <= gl_buffers[gl_bound].size,
		"a write within the buffer bound");
	memcpy(gl_buffers[gl_bound].bytes + offset, data, size);
	if (gl_buffers[gl_bound].kept)
	{
		cache_writes++;
		cache_bytes += size;
	}
	else
		uploads++;
}

static BOOL prepare_draw(BOOL immediate)
{
	(void)immediate;
	device.draw_serial++;
	return TRUE;
}

static BOOL mirror_range(unsigned long address, unsigned long size, GLuint *buffer, unsigned long *offset,
	unsigned long *generation)
{
	(void)address, (void)size, (void)buffer, (void)offset, (void)generation;
	return FALSE;
}

static void trace_draw(const char *kind, D3DPRIMITIVETYPE type, unsigned long count, const float *first_vertex)
{
	(void)kind, (void)type, (void)count, (void)first_vertex;
}

static void setup_streams(unsigned long first, unsigned long count)
{
	stream_first = first;
	stream_count = count;
}

/* (debug.gpu_stable_vertex_arrays is off here: test_indexed_draws.py has it on, with the real streams) */
static int config_boolean(const char *name)
{
	(void)name;
	return FALSE;
}

static unsigned long config_changes(void)
{
	return 0;
}

static unsigned long setup_streams_from(unsigned long first, unsigned long count, unsigned long back)
{
	(void)back;
	setup_streams(first, count);
	return 0;
}

static GLenum primitive_mode(D3DPRIMITIVETYPE type)
{
	(void)type;
	return GL_TRIANGLES;
}

static WORD *quad_indices(const WORD *indices, unsigned long count, unsigned long *out_count)
{
	(void)indices, (void)count, (void)out_count;
	CHECK(0, "no quads are drawn here");
	return NULL;
}

static void glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices);

static void glDrawElementsBaseVertex(GLenum mode, GLsizei count, GLenum type, const void *indices, GLint base_vertex)
{
	(void)mode, (void)count, (void)type, (void)indices, (void)base_vertex;
	CHECK(0, "WebGL has no base vertex");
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
	unsigned long index, ring;

	/* (as gl_initialize makes the frames' own buffers) */
	for (ring = 0; ring < STREAM_BUFFER_RING; ring++)
	{
		glGenBuffers(1, &device.index_buffers[ring]);
		state_element_array_buffer(device.index_buffers[ring]);
		glBufferData(GL_ELEMENT_ARRAY_BUFFER, INDEX_BUFFER_SIZE, NULL, GL_STREAM_DRAW);
	}
	device.index_buffer = device.index_buffers[0];
	device.base_vertex_index = BASE_VERTEX;
	for (index = 0; index < MODELS; index++)
	{
		array_new(&models[index], 30 + random_number() % 570);
		model_bytes += models[index].count * sizeof(WORD);
	}
	for (index = 0; index < STRUCTURE; index++)
		array_new(&structure[index], 1500 + random_number() % 1500);
}

/* the draw reads, in the buffer bound, the indices of the array being drawn less their smallest, and its streams begin
at that smallest vertex */
static void glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices)
{
	unsigned long offset = (unsigned long)indices, low = 0xffff, high = 0, index;
	const WORD *read;

	CHECK(mode == GL_TRIANGLES && type == GL_UNSIGNED_SHORT && drawing && (unsigned long)count == drawing->count,
		"a draw of the array's triangles");
	for (index = 0; index < drawing->count; index++)
	{
		if (drawing->indices[index] < low)
			low = drawing->indices[index];
		if (drawing->indices[index] > high)
			high = drawing->indices[index];
	}
	CHECK(stream_first == BASE_VERTEX + low && stream_count == high - low + 1,
		"the streams are %lu vertices from %lu, not %lu from %lu", stream_count, stream_first, high - low + 1, BASE_VERTEX + low);
	CHECK(gl_bound && gl_bound < GL_BUFFERS && offset + drawing->count * sizeof(WORD) <= gl_buffers[gl_bound].size,
		"the draw reads within the buffer bound");
	read = (const WORD *)(gl_buffers[gl_bound].bytes + offset);
	for (index = 0; index < drawing->count; index++)
		CHECK(read[index] == (WORD)(drawing->indices[index] - low), "index %lu drawn is not the draw's", index);
	kept_draws += gl_buffers[gl_bound].kept;
	draws++;
}

/* one draw; TRUE if it drew from the kept arrays' buffers */
static BOOL draw(const struct array *array)
{
	unsigned long kept_before = kept_draws, draws_before = draws;

	drawing = array;
	D3DDevice_DrawIndexedVertices(D3DPT_TRIANGLELIST, (UINT)array->count, array->indices);
	drawing = NULL;
	CHECK(draws == draws_before + 1, "the array was not drawn once");
	return kept_draws != kept_before;
}

/* (as D3DDevice_Swap begins the ring's next frame) */
static void frame_end(void)
{
	device.buffer_ring = (device.buffer_ring + 1) % STREAM_BUFFER_RING;
	device.index_buffer = device.index_buffers[device.buffer_ring];
	device.index_offset = 0;
	web_chunks_begin_frame();
	device.frame++;
}

/* a frame's draws: each model twice (a shader of two passes), and the structure's arrays once for each of its passes,
made again first if the camera moves; the models and the structure's draws that came from the kept arrays' buffers */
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
		/* the structure's arrays change each frame: the models' stay kept, nothing else is written among the kept, and
		each of the structure's arrays is uploaded once a frame for all of its passes */
		for (frame = 0; frame < 900; frame++)
		{
			unsigned long uploads_before = uploads;

			frame_draw(TRUE, &model_hits, &structure_hits);
			if (frame >= 3)
			{
				CHECK(model_hits == MODELS * 2, "frame %lu: only %lu of the models' draws from the buffers", frame, model_hits);
				CHECK(uploads - uploads_before == STRUCTURE, "frame %lu: %lu uploads for %d arrays made again", frame,
					uploads - uploads_before, STRUCTURE);
			}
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
	CASE("held-back")
	{
		/* an array that has changed often is not kept for many frames after it settles: every frame of them uploads it
		once, and no draw reads what an earlier frame uploaded, which other arrays' uploads have taken the place of
		since (the others are of its size, so that they are given the buffers it was) */
		enum { OTHERS = 8, COUNT = 2000 };
		struct array held, others[OTHERS];
		unsigned long round, index;

		pool_used = 0;
		array_new(&held, COUNT);
		for (index = 0; index < OTHERS; index++)
			array_new(&others[index], COUNT);
		for (round = 0; round < 8; round++)
		{
			array_fill(&held);
			for (frame = 0; frame < (2UL << round) + STREAM_BUFFER_RING + 1; frame++)
			{
				unsigned long uploads_before = uploads;

				draw(&held);
				for (index = 0; index < OTHERS; index++)
				{
					array_fill(&others[index]);
					draw(&others[index]);
				}
				draw(&held);
				CHECK(uploads - uploads_before <= OTHERS + 1, "round %lu frame %lu: %lu uploads for %d arrays", round, frame,
					uploads - uploads_before, OTHERS + 1);
				frame_end();
			}
		}
		return 0;
	}
	CASE("no-memory")
	{
		/* with no memory for another buffer, every draw writes the frame's own from its start: each pass uploads its
		indices, as none can be read there later */
		frame_draw(TRUE, &model_hits, &structure_hits);
		no_memory = TRUE;
		for (frame = 0; frame < 4; frame++)
			frame_draw(TRUE, &model_hits, &structure_hits);
		return 0;
	}
	CASE("memory-runs-out")
	{
		/* an array uploaded, then made again and drawn when there is no memory for another buffer: the draw after that
		reads the new indices, not the ones uploaded first. (Memory is asked for when the buffers of the arrays' size
		are all taken: another array of that size, made again and drawn until they are.) */
		enum { COUNT = 2000 };
		struct array first, other;
		struct web_chunks *chunks = NULL;
		int chunk_class;

		pool_used = 0;
		array_new(&first, COUNT);
		array_new(&other, COUNT);
		draw(&first);
		for (chunk_class = 0; chunk_class < WEB_CHUNK_CLASSES; chunk_class++)
		{
			if (web_chunks[1][device.buffer_ring][chunk_class].next)
				chunks = &web_chunks[1][device.buffer_ring][chunk_class];
		}
		CHECK(chunks && chunks->next == 1, "the first draw's indices are in a buffer of their own");
		while (chunks->next < chunks->capacity)
		{
			array_fill(&other);
			draw(&other);
		}
		no_memory = TRUE;
		array_fill(&first);
		draw(&first);
		CHECK(gl_bound == device.index_buffers[device.buffer_ring], "without memory, the draw wrote the frame's own buffer");
		draw(&first);
		return 0;
	}
	CASE("forgotten-without-memory")
	{
		/* an array just kept, some of the frames' buffers still without it, loses its place to a longer one that there
		is no memory to remember: it is forgotten whole, and the frames after that do not write it into their buffers */
		enum { COUNT = 100, LONGER = 200 };
		struct array same[INDEX_CACHE_PROBES], longer;
		unsigned long index, slot, free_from = pool_used, writes;

		for (index = 0; index < INDEX_CACHE_PROBES; index++)
		{
			pool_used = POOL - (index + 1) * INDEX_CACHE_SLOTS;
			array_new(&same[index], COUNT);
		}
		/* (the longer array begins at the others' slot: index_cache_get's own sum) */
		slot = (((unsigned long)same[0].indices >> 1) ^ (COUNT * 2654435761UL)) % INDEX_CACHE_SLOTS;
		for (pool_used = free_from; pool_used < free_from + INDEX_CACHE_SLOTS; pool_used++)
		{
			if ((((unsigned long)(pool + pool_used) >> 1) ^ (LONGER * 2654435761UL)) % INDEX_CACHE_SLOTS == slot)
				break;
		}
		CHECK(pool_used + LONGER <= POOL - INDEX_CACHE_PROBES * INDEX_CACHE_SLOTS, "room for the longer array");
		array_new(&longer, LONGER);
		/* seen, then kept: the first of them is not drawn after that, so it is the one drawn longest ago */
		for (frame = 0; frame < 2; frame++)
		{
			for (index = 0; index < INDEX_CACHE_PROBES; index++)
				draw(&same[index]);
			frame_end();
		}
		for (index = 1; index < INDEX_CACHE_PROBES; index++)
			draw(&same[index]);
		CHECK(cache_writes == INDEX_CACHE_PROBES, "the arrays kept are in one frame's buffer, written %lu times", cache_writes);
		no_memory = TRUE;
		draw(&longer);
		no_memory = FALSE;
		frame_end();
		for (index = 0; index < INDEX_CACHE_SLOTS; index++)
			CHECK(index_cache.entries[index].address != same[0].indices, "the first array has lost its place");
		writes = cache_writes;
		for (frame = 0; frame < STREAM_BUFFER_RING; frame++)
		{
			for (index = 1; index < INDEX_CACHE_PROBES; index++)
				CHECK(draw(&same[index]) || frame + 1 < STREAM_BUFFER_RING, "the arrays still kept are drawn from the buffers");
			frame_end();
		}
		CHECK(cache_writes - writes == (INDEX_CACHE_PROBES - 1) * (STREAM_BUFFER_RING - 1),
			"%lu writes into the buffers after the array was forgotten, for %d arrays still kept", cache_writes - writes,
			INDEX_CACHE_PROBES - 1);
		return 0;
	}
	CHECK(0, "unknown case %s", case_name);
	return 1;
}
