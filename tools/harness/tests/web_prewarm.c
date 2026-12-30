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
#define SDL_GetTicks() (extension == 3 ? 0u : delays * 16u)
static int refuse_growth;
#define realloc(p, n) (refuse_growth ? NULL : realloc(p, n))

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
	CHECK(++delays <= WEB_LINK_SKIP_MILLISECONDS, "unbounded waiting for completion");
}

#include "under_test.inc"

int main(int argc, char **argv)
{
	const char *case_name = argv[1];

	CASE("no-memory")
	{
		struct program_entry good = { 2 }, bad = { 3 };
		refuse_growth = 1;
		web_queue_prepared_program(&good, 2, TRUE, FALSE);
		web_queue_prepared_program(&bad, 3, FALSE, FALSE);
		web_finish_prepared_programs();
		CHECK(initialized == 1 && deleted == 1 && !bad.program && good.program == 2, "lost links on allocation failure");
		return 0;
	}
	for (extension = 0; extension <= 3; extension++)
	{
		struct program_entry entries[3] = { { 1 }, { 2 }, { 3 } };
		unsigned i;

		delays = checked = initialized = deleted = 0;
		for (i = 0; i < 3; i++)
			web_queue_prepared_program(&entries[i], i + 1, i == 1, FALSE);
		web_finish_prepared_programs();
		CHECK(initialized == 2 && deleted == 1 && !entries[2].program, "link results");
		CHECK(!web_prepared && !web_prepared_count && !web_prepared_capacity, "retained batch");
		CHECK(delays == (extension == 3 ? WEB_LINK_SKIP_MILLISECONDS : extension == 2 ? 63 : extension),
			"unexpected waits");
	}
	return 0;
}
