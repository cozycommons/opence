/* A slow link must not delay collecting the other links in the batch. */
#include "harness.h"

typedef unsigned long long Uint64;
typedef unsigned GLuint;
typedef int GLint;
typedef int BOOL;
struct program_entry { GLuint program; };
enum { GL_LINK_STATUS = 1, WEB_LINK_SKIP_MILLISECONDS = 1000 };
static unsigned extension, delays, checked, initialized, deleted;
#define emscripten_webgl_enable_extension(context, name) extension
#define platform_log(...) printf(__VA_ARGS__)
#define SDL_GetTicks() (delays * 16u)

static void glGetProgramiv(GLuint program, unsigned key, GLint *value)
{
	if (key == GL_LINK_STATUS)
	{
		CHECK(!extension || program != 1 || delays, "blocked on the first link");
		*value = program != 3;
	}
	else
	{
		CHECK(extension && key == 0x91B1, "unsupported completion query");
		checked |= 1u << program;
		*value = program != 1 || (extension == 1 && delays);
	}
}

static void program_initialize(struct program_entry *entry, BOOL plasma, BOOL shadow)
{
	CHECK(entry->program && plasma == (entry->program == 2), "wrong program or flags");
	initialized++;
}

static void glDeleteProgram(GLuint program)
{
	CHECK(program == 3, "deleted a good program");
	deleted++;
}

static void SDL_Delay(unsigned ms)
{
	CHECK(checked == 14 && initialized == 1 && deleted == 1, "slept before collecting ready links");
	CHECK(++delays <= (extension == 1 ? 1 : 63), "unbounded waiting for completion");
}

#include "under_test.inc"

int main(void)
{
	for (extension = 0; extension <= 2; extension++)
	{
		struct program_entry entries[3] = { { 1 }, { 2 }, { 3 } };
		unsigned i;

		delays = checked = initialized = deleted = 0;
		for (i = 0; i < 3; i++)
			web_queue_prepared_program(&entries[i], i + 1, i == 1, FALSE);
		web_finish_prepared_programs();
		CHECK(initialized == 2 && deleted == 1 && !entries[2].program, "link results");
		CHECK(!web_prepared && !web_prepared_count && !web_prepared_capacity, "retained batch");
		CHECK(delays == (extension == 2 ? 63 : extension), "unexpected waits");
	}
	return 0;
}
