/* The web build's running totals of the shaders it compiles, the bytes of their text and the programs it links
(web_frame_costs.c: counted_ShaderSource, counted_CompileShader, counted_LinkProgram), in the words the page reads
(web_shared.h). */
#include "harness.h"
#include <stdint.h>
#include <string.h>

typedef unsigned int GLuint;
typedef int GLsizei;
typedef int GLint;
typedef char GLchar;

/* the words' numbers, from web_shared.h */
#include "shared.inc"

static volatile int32_t web_shared[WEB_SHARED_WORDS];

/* the frame's record, which counts the same calls for the frame they are in */
enum { _frame_cost_shaders, _frame_count_shaders_compiled, _frame_count_shaders_linked, FRAME_COUNTS };
static unsigned long frame_counts[FRAME_COUNTS];
static void frame_count_add(int count, unsigned long amount) { frame_counts[count] += amount; }
#define frame_cost_scope(cost, statement) { (void)(cost); statement }

static unsigned long source_calls, source_strings, compile_calls, link_calls;
static GLuint last_shader, last_program;

static void real_ShaderSource(GLuint shader, GLsizei count, const GLchar *const *strings, const GLint *lengths)
{
	(void)strings;
	(void)lengths;
	source_calls++;
	source_strings += (unsigned long)count;
	last_shader = shader;
}

static void real_CompileShader(GLuint shader)
{
	compile_calls++;
	last_shader = shader;
}

static void real_LinkProgram(GLuint program)
{
	link_calls++;
	last_program = program;
}

static struct
{
	void (*ShaderSource)(GLuint shader, GLsizei count, const GLchar *const *strings, const GLint *lengths);
	void (*CompileShader)(GLuint shader);
	void (*LinkProgram)(GLuint program);
} gl = { real_ShaderSource, real_CompileShader, real_LinkProgram };

#include "under_test.inc"

/* a program made as the renderer makes one: two shaders' text, two compiles, a link */
static void make_program(GLuint name, const char *vertex, const char *fragment)
{
	counted_ShaderSource(name, 1, &vertex, NULL);
	counted_CompileShader(name);
	counted_ShaderSource(name + 1, 1, &fragment, NULL);
	counted_CompileShader(name + 1);
	counted_LinkProgram(name + 2);
}

int main(int argc, char **argv)
{
	const char *case_name = argc == 2 ? argv[1] : "";
	static const char vertex[] = "void main() { gl_Position = vec4(0.0); }";
	static const char fragment[] = "void main() {}";
	unsigned long word;

	CASE("counted")
	{
		const char *both[2] = { vertex, fragment };
		GLint lengths[2] = { 9, -1 };

		counted_ShaderSource(3, 1, both, NULL);
		CHECK(source_calls == 1 && source_strings == 1 && last_shader == 3, "a shader's text reaches the GL");
		CHECK(web_shared[_web_shader_source_bytes] == (int32_t)strlen(vertex), "a text of %d bytes counts as %d",
			(int)strlen(vertex), (int)web_shared[_web_shader_source_bytes]);
		/* (a length given is the text's, and one below 0 says that the text ends with a 0) */
		counted_ShaderSource(4, 2, both, lengths);
		CHECK(source_strings == 3, "all of a call's texts reach the GL");
		CHECK(web_shared[_web_shader_source_bytes] == (int32_t)(strlen(vertex) + 9 + strlen(fragment)),
			"texts of %d, 9 and %d bytes count as %d", (int)strlen(vertex), (int)strlen(fragment),
			(int)web_shared[_web_shader_source_bytes]);
		counted_CompileShader(3);
		counted_CompileShader(4);
		counted_CompileShader(5);
		CHECK(compile_calls == 3 && last_shader == 5, "a compile reaches the GL");
		CHECK(web_shared[_web_shaders_compiled] == 3, "3 shaders were compiled and %d counted",
			(int)web_shared[_web_shaders_compiled]);
		CHECK(web_shared[_web_programs_linked] == 0, "no program was linked and %d counted",
			(int)web_shared[_web_programs_linked]);
		counted_LinkProgram(8);
		counted_LinkProgram(9);
		CHECK(link_calls == 2 && last_program == 9, "a link reaches the GL");
		CHECK(web_shared[_web_programs_linked] == 2, "2 programs were linked and %d counted",
			(int)web_shared[_web_programs_linked]);
		CHECK(web_shared[_web_shaders_compiled] == 3, "a link counts no compile");
		/* (the frame's record still has them, for the frame they were in) */
		CHECK(frame_counts[_frame_count_shaders_compiled] == 3 && frame_counts[_frame_count_shaders_linked] == 2,
			"the frame's record counts %lu compiles and %lu links", frame_counts[_frame_count_shaders_compiled],
			frame_counts[_frame_count_shaders_linked]);
		/* (nothing else of the page's words is written) */
		for (word = 0; word < WEB_SHARED_WORDS; word++)
		{
			CHECK(word == _web_shaders_compiled || word == _web_shader_source_bytes || word == _web_programs_linked ||
				web_shared[word] == 0, "word %lu of the page's was written", word);
		}
		return 0;
	}
	CASE("play")
	{
		/* what a page does: the totals when the game is first playable, and again later */
		int32_t compiled, bytes, linked;

		make_program(10, vertex, fragment);
		make_program(20, vertex, fragment);
		compiled = web_shared[_web_shaders_compiled];
		bytes = web_shared[_web_shader_source_bytes];
		linked = web_shared[_web_programs_linked];
		CHECK(compiled == 4 && linked == 2 && bytes == (int32_t)(2 * (strlen(vertex) + strlen(fragment))),
			"the loading made %d shaders of %d bytes and %d programs", (int)compiled, (int)bytes, (int)linked);
		/* (the game is playable here; a draw then needs a program that the loading did not make) */
		make_program(30, vertex, fragment);
		CHECK(web_shared[_web_shaders_compiled] - compiled == 2, "2 shaders were compiled in play and %d seen",
			(int)(web_shared[_web_shaders_compiled] - compiled));
		CHECK(web_shared[_web_programs_linked] - linked == 1, "1 program was linked in play and %d seen",
			(int)(web_shared[_web_programs_linked] - linked));
		CHECK(web_shared[_web_shader_source_bytes] - bytes == (int32_t)(strlen(vertex) + strlen(fragment)),
			"%d bytes of text were compiled in play and %d seen", (int)(strlen(vertex) + strlen(fragment)),
			(int)(web_shared[_web_shader_source_bytes] - bytes));
		return 0;
	}
	CASE("words")
	{
		/* the page knows the words by their numbers: the new ones are the last, and the others where they were */
		CHECK(_web_frame_costs_off == 569 && _web_frame_costs == 570 && _web_frame_cost_words == 571 &&
			_web_frame_costs_recorded == 572 && _web_gpu_timed == 573 && _web_scene_mode == 574 && _web_scene_map == 578 &&
			_web_vertex_arrays_made == 586 && _web_vertex_arrays_deleted == 587,
			"a word the page reads has another number");
		CHECK(_web_shaders_compiled == 588 && _web_shader_source_bytes == 589 && _web_programs_linked == 590 &&
			WEB_SHARED_WORDS == 591, "the totals are words %d, %d and %d of %d", (int)_web_shaders_compiled,
			(int)_web_shader_source_bytes, (int)_web_programs_linked, (int)WEB_SHARED_WORDS);
		return 0;
	}
	CHECK(0, "unknown case %s", case_name);
	return 1;
}
