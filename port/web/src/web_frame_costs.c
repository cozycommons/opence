/*
WEB_FRAME_COSTS.C

What each frame spent its time on and what it had to do, for the page
(frame_costs.h): the game thread's time by section, the renderer's calls
that can hold a frame up, and the GPU's own time where the browser gives it
(EXT_disjoint_timer_query_webgl2). A ring of records in the shared memory,
written in place: nothing is allocated, sent or logged.
*/

#include "platform.h"
#include "gl.h"
#include "frame_costs.h"
#include "web_shared.h"

#include <emscripten.h>
#include <emscripten/html5.h>
#include <stdint.h>
#include <string.h>

#ifdef HALO_FRAME_COSTS

#define GPU_TIME_ELAPSED 0x88BF /* GL_TIME_ELAPSED_EXT */
#define GPU_DISJOINT 0x8FBB /* GL_GPU_DISJOINT_EXT */

enum
{
	MAXIMUM_SECTION_DEPTH = 32,
	GPU_QUERIES = 8,
	GPU_NOT_MEASURED = -1,
	GPU_PENDING = -2,
};

typedef char frame_cost_times_fit[NUMBER_OF_FRAME_COSTS <= WEB_FRAME_COST_COUNTS - WEB_FRAME_COST_TIMES ? 1 : -1];
typedef char frame_cost_counts_fit[NUMBER_OF_FRAME_COUNTS <= WEB_FRAME_COST_WORDS - WEB_FRAME_COST_COUNTS ? 1 : -1];

static volatile int32_t records[WEB_FRAME_RING][WEB_FRAME_COST_WORDS];

/* only ever set on the game's thread, within one of the browser's frames:
the others' file reads and the like are not a frame's */
static _Thread_local int recording;

static struct
{
	double times[NUMBER_OF_FRAME_COSTS];
	uint32_t counts[NUMBER_OF_FRAME_COUNTS];
	double since;
	int cost;
	int depth;
	signed char stack[MAXIMUM_SECTION_DEPTH];
	uint32_t events;
	int32_t tick;
	int32_t match;
	/* a frame shown whose record waits for the rest of its work */
	int shown;
	uint32_t frame;
	double frame_time;
	double late;
} costs;

static struct
{
	int ready; /* 0 not looked for, 1 the browser has it, -1 it does not */
	int running;
	int asked; /* this frame's time was taken */
	GLuint queries[GPU_QUERIES];
	uint32_t frames[GPU_QUERIES];
	unsigned int first, next;
} gpu;

/* ---------- sections */

static const struct
{
	const char *name;
	int cost;
} section_costs[] =
{
	{ "input", _frame_cost_input },
	{ "platform_events", _frame_cost_input },
	{ "network_start_frame", _frame_cost_network },
	{ "network_end_frame", _frame_cost_network },
	{ "network_distributed_tick", _frame_cost_network },
	{ "ui_update", _frame_cost_interface },
	{ "game_tick.hud", _frame_cost_interface },
	{ "game_tick.ai", _frame_cost_ai },
	{ "game_tick.actors_drive", _frame_cost_ai },
	{ "game_tick.objects", _frame_cost_objects },
	{ "game_tick.hs", _frame_cost_scripts },
	{ "game_tick.recorded_animations", _frame_cost_scripts },
	{ "game_tick.effects", _frame_cost_effects },
	{ "game_frame", _frame_cost_effects },
	{ "render_interpolation_tick", _frame_cost_simulation },
	{ "throttle", _frame_cost_throttle },
	{ "present", _frame_cost_present },
};

static void change_cost(int cost)
{
	double now = emscripten_get_now();

	costs.times[costs.cost] += now - costs.since;
	costs.since = now;
	costs.cost = cost;
}

void frame_cost_enter(int cost)
{
	if (!recording)
		return;
	if (costs.depth < MAXIMUM_SECTION_DEPTH)
		costs.stack[costs.depth] = (signed char)costs.cost;
	costs.depth++;
	if (cost != costs.cost)
		change_cost(cost);
}

void frame_cost_exit(void)
{
	int cost;

	if (!recording || costs.depth <= 0)
		return;
	costs.depth--;
	cost = costs.depth < MAXIMUM_SECTION_DEPTH ? costs.stack[costs.depth] : costs.cost;
	if (cost != costs.cost)
		change_cost(cost);
}

static int section_cost(struct frame_cost_section *section)
{
	if (!section->known)
	{
		unsigned int index;

		section->cost = -1;
		for (index = 0; index < sizeof(section_costs) / sizeof(section_costs[0]); index++)
		{
			if (!strcmp(section->name, section_costs[index].name))
				section->cost = (signed char)section_costs[index].cost;
		}
		section->known = 1;
	}
	return section->cost;
}

void frame_cost_section_enter(struct frame_cost_section *section)
{
	int cost = section_cost(section);

	if (cost >= 0)
		frame_cost_enter(cost);
}

void frame_cost_section_exit(struct frame_cost_section *section)
{
	if (section_cost(section) >= 0)
		frame_cost_exit();
}

void frame_count_add(int count, unsigned long amount)
{
	if (recording)
		costs.counts[count] += (uint32_t)amount;
}

/* ---------- the GPU's time */

static void gpu_time_read(void)
{
	while (gpu.first != gpu.next)
	{
		unsigned int slot = gpu.first % GPU_QUERIES;
		volatile int32_t *record = records[gpu.frames[slot] % WEB_FRAME_RING];
		GLuint available = 0, nanoseconds = 0;
		GLint disjoint = 0;

		if (gpu.running && gpu.first + 1 == gpu.next)
			return;
		glGetQueryObjectuiv(gpu.queries[slot], GL_QUERY_RESULT_AVAILABLE, &available);
		if (!available)
			return;
		glGetQueryObjectuiv(gpu.queries[slot], GL_QUERY_RESULT, &nanoseconds);
		glGetIntegerv(GPU_DISJOINT, &disjoint);
		if (record[_web_cost_frame] == (int32_t)(gpu.frames[slot] + 1))
		{
			__atomic_store_n(&record[_web_cost_gpu],
				disjoint ? GPU_NOT_MEASURED : (int32_t)(nanoseconds / 1000), __ATOMIC_RELAXED);
		}
		gpu.first++;
	}
}

static void gpu_time_begin(void)
{
	if (!gpu.ready)
	{
		EMSCRIPTEN_WEBGL_CONTEXT_HANDLE context = emscripten_webgl_get_current_context();

		if (!context || !halo_glGenQueries)
			return;
		gpu.ready = emscripten_webgl_enable_extension(context, "EXT_disjoint_timer_query_webgl2") ? 1 : -1;
		if (gpu.ready > 0)
			glGenQueries(GPU_QUERIES, gpu.queries);
		__atomic_store_n(&web_shared[_web_gpu_timed], gpu.ready > 0, __ATOMIC_RELAXED);
	}
	if (gpu.ready < 0)
		return;
	gpu_time_read();
	if (gpu.running || gpu.next - gpu.first >= GPU_QUERIES)
		return;
	glBeginQuery(GPU_TIME_ELAPSED, gpu.queries[gpu.next % GPU_QUERIES]);
	gpu.next++;
	gpu.running = 1;
}

static void gpu_time_end(uint32_t frame)
{
	if (!gpu.running)
		return;
	glEndQuery(GPU_TIME_ELAPSED);
	gpu.frames[(gpu.next - 1) % GPU_QUERIES] = frame;
	gpu.running = 0;
	gpu.asked = 1;
}

/* ---------- frames */

static int32_t microseconds(double milliseconds)
{
	return milliseconds < 0 ? -1 : milliseconds > 2000000 ? INT32_MAX : (int32_t)(milliseconds * 1000.0 + 0.5);
}

static void record_frame(void)
{
	volatile int32_t *record = records[costs.frame % WEB_FRAME_RING];
	int index;

	change_cost(costs.cost);
	record[_web_cost_frame] = 0;
	record[_web_cost_time] = (int32_t)(uint32_t)(uint64_t)(costs.frame_time * 1000.0);
	record[_web_cost_late] = microseconds(costs.late);
	record[_web_cost_gpu] = gpu.asked ? GPU_PENDING : GPU_NOT_MEASURED;
	record[_web_cost_events] = (int32_t)costs.events;
	record[_web_cost_tick] = costs.tick;
	record[_web_cost_match] = web_shared[_web_scene_map] ? costs.match : 0;
	for (index = 0; index < NUMBER_OF_FRAME_COSTS; index++)
		record[WEB_FRAME_COST_TIMES + index] = microseconds(costs.times[index]);
	for (index = 0; index < NUMBER_OF_FRAME_COUNTS; index++)
		record[WEB_FRAME_COST_COUNTS + index] = (int32_t)costs.counts[index];
	record[_web_cost_frame] = (int32_t)(costs.frame + 1);
	__atomic_store_n(&web_shared[_web_frame_costs_recorded], (int32_t)(costs.frame + 1), __ATOMIC_RELEASE);
	memset(costs.times, 0, sizeof(costs.times));
	memset(costs.counts, 0, sizeof(costs.counts));
	costs.events = 0;
	costs.shown = 0;
	gpu.asked = 0;
}

void frame_costs_begin(void)
{
	recording = !__atomic_load_n(&web_shared[_web_frame_costs_off], __ATOMIC_RELAXED);
	if (!recording)
		return;
	web_shared[_web_frame_cost_words] = WEB_FRAME_COST_WORDS;
	__atomic_store_n(&web_shared[_web_frame_costs], (int32_t)(uintptr_t)records, __ATOMIC_RELAXED);
	costs.depth = 0;
	costs.cost = _frame_cost_other;
	costs.since = emscripten_get_now();
	gpu_time_begin();
}

void frame_costs_shown(unsigned long frame, double frame_time, double late)
{
	if (!recording)
		return;
	/* (a loading screen shows several from one of the browser's) */
	if (costs.shown)
		record_frame();
	gpu_time_end((uint32_t)frame);
	costs.shown = 1;
	costs.frame = (uint32_t)frame;
	costs.frame_time = frame_time;
	costs.late = late;
}

void frame_costs_end(void)
{
	if (!recording)
		return;
	if (costs.shown)
		record_frame();
	else
		change_cost(costs.cost);
	recording = 0;
}

/* ---------- what is played (port/linux/game/frame_scene.c) */

void frame_scene_set(unsigned long events, long tick)
{
	costs.events |= (uint32_t)events;
	costs.tick = (int32_t)tick;
}

void frame_scene_match(const char *map, int again, int mode, int players, int bots, int local_players)
{
	char name[WEB_SCENE_MAP_WORDS * 4];

	memset(name, 0, sizeof(name));
	strncpy(name, map, sizeof(name) - 1);
	if (again || mode != web_shared[_web_scene_mode] || memcmp(name, (void *)&web_shared[_web_scene_map], sizeof(name)))
		costs.match++;
	memcpy((void *)&web_shared[_web_scene_map], name, sizeof(name));
	web_shared[_web_scene_mode] = mode;
	web_shared[_web_scene_players] = players;
	web_shared[_web_scene_bots] = bots;
	web_shared[_web_scene_local_players] = local_players;
}

/* ---------- the renderer's calls */

static struct
{
	__typeof__(halo_glShaderSource) ShaderSource;
	__typeof__(halo_glCompileShader) CompileShader;
	__typeof__(halo_glLinkProgram) LinkProgram;
	__typeof__(halo_glGetShaderiv) GetShaderiv;
	__typeof__(halo_glGetProgramiv) GetProgramiv;
	__typeof__(halo_glGetUniformLocation) GetUniformLocation;
	__typeof__(halo_glTexImage2D) TexImage2D;
	__typeof__(halo_glTexImage3D) TexImage3D;
	__typeof__(halo_glTexSubImage2D) TexSubImage2D;
	__typeof__(halo_glCompressedTexImage2D) CompressedTexImage2D;
	__typeof__(halo_glCompressedTexImage3D) CompressedTexImage3D;
	__typeof__(halo_glGenerateMipmap) GenerateMipmap;
	__typeof__(halo_glBufferData) BufferData;
	__typeof__(halo_glBufferSubData) BufferSubData;
	__typeof__(halo_glGenVertexArrays) GenVertexArrays;
	__typeof__(halo_glDeleteVertexArrays) DeleteVertexArrays;
	__typeof__(halo_glReadPixels) ReadPixels;
	__typeof__(halo_glGetError) GetError;
	__typeof__(halo_glCheckFramebufferStatus) CheckFramebufferStatus;
	__typeof__(halo_glDrawArrays) DrawArrays;
	__typeof__(halo_glDrawElements) DrawElements;
} gl;

/* the bytes of a pixel as the game gives it, 0 for one it never uses */
static uint32_t pixel_bytes(GLenum format, GLenum type)
{
	uint32_t channels = format == GL_RED || format == GL_RED_INTEGER || format == GL_DEPTH_COMPONENT || format == GL_ALPHA ||
		format == GL_LUMINANCE ? 1 : format == GL_RG || format == GL_LUMINANCE_ALPHA ? 2 : format == GL_RGB ? 3 : 4;

	switch (type)
	{
	case GL_BYTE:
	case GL_UNSIGNED_BYTE:
		return channels;
	case GL_SHORT:
	case GL_UNSIGNED_SHORT:
	case GL_HALF_FLOAT:
		return channels * 2;
	case GL_INT:
	case GL_UNSIGNED_INT:
	case GL_FLOAT:
		return channels * 4;
	case GL_UNSIGNED_SHORT_5_6_5:
	case GL_UNSIGNED_SHORT_4_4_4_4:
	case GL_UNSIGNED_SHORT_5_5_5_1:
		return 2;
	case GL_UNSIGNED_INT_2_10_10_10_REV:
	case GL_UNSIGNED_INT_24_8:
		return 4;
	default:
		return 0;
	}
}

static void count_texture(uint32_t bytes)
{
	frame_count_add(_frame_count_textures, 1);
	frame_count_add(_frame_count_texture_bytes, bytes);
}

static void count_buffer(GLsizeiptr bytes)
{
	frame_count_add(_frame_count_buffers, 1);
	frame_count_add(_frame_count_buffer_bytes, (unsigned long)bytes);
}

static void count_draw(GLenum mode, GLsizei count)
{
	if (!recording)
		return;
	costs.counts[_frame_count_draws]++;
	if (mode == GL_TRIANGLES)
		costs.counts[_frame_count_triangles] += (uint32_t)count / 3;
	else if ((mode == GL_TRIANGLE_STRIP || mode == GL_TRIANGLE_FAN) && count > 2)
		costs.counts[_frame_count_triangles] += (uint32_t)count - 2;
}

/* several threads can add to the same total, which wraps at 32 bits */
static void add_web_total(int word, uint32_t amount)
{
	__atomic_fetch_add((volatile uint32_t *)&web_shared[word], amount, __ATOMIC_RELAXED);
}

/* (a shader's text, a compile and a link also add to running totals in the
page's words, whether or not the frames are recorded: the record keeps only
the last frames, and what matters is whether any came after the loading) */
static void counted_ShaderSource(GLuint shader, GLsizei count, const GLchar *const *strings, const GLint *lengths)
{
	GLsizei index;

	for (index = 0; index < count; index++)
	{
		uint32_t bytes = lengths && lengths[index] >= 0 ? (uint32_t)lengths[index] : (uint32_t)strlen(strings[index]);

		add_web_total(_web_shader_source_bytes, bytes);
	}
	gl.ShaderSource(shader, count, strings, lengths);
}

static void counted_CompileShader(GLuint shader)
{
	add_web_total(_web_shaders_compiled, 1);
	frame_count_add(_frame_count_shaders_compiled, 1);
	frame_cost_scope(_frame_cost_shaders, gl.CompileShader(shader);)
}

static void counted_LinkProgram(GLuint program)
{
	add_web_total(_web_programs_linked, 1);
	frame_count_add(_frame_count_shaders_linked, 1);
	frame_cost_scope(_frame_cost_shaders, gl.LinkProgram(program);)
}

/* (a program's answers wait until it is linked) */
static void counted_GetShaderiv(GLuint shader, GLenum name, GLint *value)
{
	frame_cost_scope(_frame_cost_shaders, gl.GetShaderiv(shader, name, value);)
}

static void counted_GetProgramiv(GLuint program, GLenum name, GLint *value)
{
	frame_cost_scope(_frame_cost_shaders, gl.GetProgramiv(program, name, value);)
}

static GLint counted_GetUniformLocation(GLuint program, const GLchar *name)
{
	GLint location;

	frame_cost_scope(_frame_cost_shaders, location = gl.GetUniformLocation(program, name);)
	return location;
}

static void counted_TexImage2D(GLenum target, GLint level, GLint internal, GLsizei width, GLsizei height, GLint border,
	GLenum format, GLenum type, const void *pixels)
{
	if (pixels)
		count_texture((uint32_t)width * (uint32_t)height * pixel_bytes(format, type));
	frame_cost_scope(_frame_cost_textures,
		gl.TexImage2D(target, level, internal, width, height, border, format, type, pixels);)
}

static void counted_TexImage3D(GLenum target, GLint level, GLint internal, GLsizei width, GLsizei height, GLsizei depth,
	GLint border, GLenum format, GLenum type, const void *pixels)
{
	if (pixels)
		count_texture((uint32_t)width * (uint32_t)height * (uint32_t)depth * pixel_bytes(format, type));
	frame_cost_scope(_frame_cost_textures,
		gl.TexImage3D(target, level, internal, width, height, depth, border, format, type, pixels);)
}

static void counted_TexSubImage2D(GLenum target, GLint level, GLint x, GLint y, GLsizei width, GLsizei height,
	GLenum format, GLenum type, const void *pixels)
{
	count_texture((uint32_t)width * (uint32_t)height * pixel_bytes(format, type));
	frame_cost_scope(_frame_cost_textures,
		gl.TexSubImage2D(target, level, x, y, width, height, format, type, pixels);)
}

static void counted_CompressedTexImage2D(GLenum target, GLint level, GLenum internal, GLsizei width, GLsizei height,
	GLint border, GLsizei size, const void *data)
{
	count_texture((uint32_t)size);
	frame_cost_scope(_frame_cost_textures,
		gl.CompressedTexImage2D(target, level, internal, width, height, border, size, data);)
}

static void counted_CompressedTexImage3D(GLenum target, GLint level, GLenum internal, GLsizei width, GLsizei height,
	GLsizei depth, GLint border, GLsizei size, const void *data)
{
	count_texture((uint32_t)size);
	frame_cost_scope(_frame_cost_textures,
		gl.CompressedTexImage3D(target, level, internal, width, height, depth, border, size, data);)
}

static void counted_GenerateMipmap(GLenum target)
{
	frame_cost_scope(_frame_cost_textures, gl.GenerateMipmap(target);)
}

static void counted_BufferData(GLenum target, GLsizeiptr size, const void *data, GLenum usage)
{
	if (data)
		count_buffer(size);
	gl.BufferData(target, size, data, usage);
}

static void counted_BufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, const void *data)
{
	count_buffer(size);
	gl.BufferSubData(target, offset, size, data);
}

/* the browser answers these once the GPU's process has reached them */
static void counted_ReadPixels(GLint x, GLint y, GLsizei width, GLsizei height, GLenum format, GLenum type, void *pixels)
{
	frame_count_add(_frame_count_gpu_waits, 1);
	frame_cost_scope(_frame_cost_gpu_wait, gl.ReadPixels(x, y, width, height, format, type, pixels);)
}

static GLenum counted_GetError(void)
{
	GLenum error;

	frame_count_add(_frame_count_gpu_waits, 1);
	frame_cost_scope(_frame_cost_gpu_wait, error = gl.GetError();)
	return error;
}

static GLenum counted_CheckFramebufferStatus(GLenum target)
{
	GLenum status;

	frame_count_add(_frame_count_gpu_waits, 1);
	frame_cost_scope(_frame_cost_gpu_wait, status = gl.CheckFramebufferStatus(target);)
	return status;
}

/* (not in the frame's record, which has no room: running totals in the
page's words, whether or not the frames are recorded) */
static void counted_GenVertexArrays(GLsizei count, GLuint *arrays)
{
	add_web_total(_web_vertex_arrays_made, (uint32_t)count);
	gl.GenVertexArrays(count, arrays);
}

static void counted_DeleteVertexArrays(GLsizei count, const GLuint *arrays)
{
	add_web_total(_web_vertex_arrays_deleted, (uint32_t)count);
	gl.DeleteVertexArrays(count, arrays);
}

static void counted_DrawArrays(GLenum mode, GLint first, GLsizei count)
{
	count_draw(mode, count);
	gl.DrawArrays(mode, first, count);
}

static void counted_DrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices)
{
	count_draw(mode, count);
	gl.DrawElements(mode, count, type, indices);
}

void frame_costs_wrap_gl(void)
{
#define COUNT(name) \
	gl.name = halo_gl##name; \
	halo_gl##name = counted_##name;
	COUNT(ShaderSource)
	COUNT(CompileShader)
	COUNT(LinkProgram)
	COUNT(GetShaderiv)
	COUNT(GetProgramiv)
	COUNT(GetUniformLocation)
	COUNT(TexImage2D)
	COUNT(TexImage3D)
	COUNT(TexSubImage2D)
	COUNT(CompressedTexImage2D)
	COUNT(CompressedTexImage3D)
	COUNT(GenerateMipmap)
	COUNT(BufferData)
	COUNT(BufferSubData)
	COUNT(GenVertexArrays)
	COUNT(DeleteVertexArrays)
	COUNT(ReadPixels)
	COUNT(GetError)
	COUNT(CheckFramebufferStatus)
	COUNT(DrawArrays)
	COUNT(DrawElements)
#undef COUNT
}

#endif
