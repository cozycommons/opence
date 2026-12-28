/* The web build's counts of the vertex arrays the renderer makes and deletes (web_frame_costs.c: counted_GenVertexArrays,
counted_DeleteVertexArrays), running totals in the words the page reads (web_shared.h). */
#include "harness.h"
#include <stdint.h>

typedef unsigned int GLuint;
typedef int GLsizei;

/* the words' numbers, from web_shared.h */
#include "shared.inc"

static volatile int32_t web_shared[WEB_SHARED_WORDS];
static unsigned long made_calls, deleted_calls, last_made, last_deleted;

static void real_GenVertexArrays(GLsizei count, GLuint *arrays)
{
	GLsizei index;

	made_calls++;
	last_made = (unsigned long)count;
	for (index = 0; index < count; index++)
		arrays[index] = 7 + (GLuint)index;
}

static void real_DeleteVertexArrays(GLsizei count, const GLuint *arrays)
{
	(void)arrays;
	deleted_calls++;
	last_deleted = (unsigned long)count;
}

static struct
{
	void (*GenVertexArrays)(GLsizei count, GLuint *arrays);
	void (*DeleteVertexArrays)(GLsizei count, const GLuint *arrays);
} gl = { real_GenVertexArrays, real_DeleteVertexArrays };

#include "under_test.inc"

int main(int argc, char **argv)
{
	const char *case_name = argc == 2 ? argv[1] : "";
	GLuint arrays[3] = { 0, 0, 0 };
	unsigned long word;

	CASE("counted")
	{
		counted_GenVertexArrays(1, arrays);
		CHECK(arrays[0] == 7 && made_calls == 1 && last_made == 1, "the renderer's call reaches the GL");
		counted_GenVertexArrays(1, arrays);
		counted_GenVertexArrays(3, arrays);
		CHECK(arrays[2] == 9, "all of a call's vertex arrays are made");
		CHECK(web_shared[_web_vertex_arrays_made] == 5, "5 vertex arrays were made and %d counted",
			(int)web_shared[_web_vertex_arrays_made]);
		CHECK(web_shared[_web_vertex_arrays_deleted] == 0, "none was deleted and %d counted",
			(int)web_shared[_web_vertex_arrays_deleted]);
		counted_DeleteVertexArrays(1, arrays);
		counted_DeleteVertexArrays(2, arrays + 1);
		CHECK(deleted_calls == 2 && last_deleted == 2, "the renderer's call reaches the GL");
		CHECK(web_shared[_web_vertex_arrays_deleted] == 3, "3 vertex arrays were deleted and %d counted",
			(int)web_shared[_web_vertex_arrays_deleted]);
		CHECK(web_shared[_web_vertex_arrays_made] == 5, "deleting counts nothing made");
		/* (nothing else of the page's words is written) */
		for (word = 0; word < WEB_SHARED_WORDS; word++)
		{
			CHECK(word == _web_vertex_arrays_made || word == _web_vertex_arrays_deleted || web_shared[word] == 0,
				"word %lu of the page's was written", word);
		}
		return 0;
	}
	CASE("words")
	{
		/* the page knows the words by their numbers: the new ones are the last, and the others where they were */
		CHECK(_web_frame_costs_off == 569 && _web_frame_costs == 570 && _web_frame_cost_words == 571 &&
			_web_frame_costs_recorded == 572 && _web_gpu_timed == 573 && _web_scene_mode == 574 && _web_scene_map == 578,
			"a word the page reads has another number");
		CHECK(_web_vertex_arrays_made == 586 && _web_vertex_arrays_deleted == 587 && WEB_SHARED_WORDS == 588,
			"the counts are words %d and %d of %d", (int)_web_vertex_arrays_made, (int)_web_vertex_arrays_deleted,
			(int)WEB_SHARED_WORDS);
		return 0;
	}
	CHECK(0, "unknown case %s", case_name);
	return 1;
}
