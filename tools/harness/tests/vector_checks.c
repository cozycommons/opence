/*
VECTOR_CHECKS.C (test)

The checks of a biped's and a unit's direction vectors (bipeds.c, units.c):
what a tick's checks log, the update's last one and those between its steps.
test_vector_checks.py takes the code (under_test.inc) from the sources.
*/

#include "harness.h"
#include <stdarg.h>

/* a biped, a unit: only whether their vectors are right */
static boolean valid = TRUE;
static int checks, logged;
static char last_state[64];

struct biped_datum
{
	long definition_index;
	struct { real_vector3d forward, up; unsigned long damage_flags; } object;
	struct { unsigned long flags; } biped;
};
struct biped_definition { struct { unsigned long flags; } biped; };
static struct biped_datum the_biped;
static struct biped_definition the_definition;
#define biped_get(index) (&the_biped)
#define biped_definition_get(index) (&the_definition)
#define tag_get_name(index) "biped"
#define tag_name_strip_path(name) (name)
enum { _biped_flying_bit, _biped_uses_player_physics_bit, _biped_climbs_anything_bit, _object_dead_bit,
	_biped_limp_body_physics_active_bit };
static char temporary[1024];
static char const *csprintf(char *buffer, char const *format, ...)
{
	va_list arguments;

	va_start(arguments, format);
	vsnprintf(buffer, 1024, format, arguments);
	va_end(arguments);
	return buffer;
}
#define valid_real_vector3d_axes2(forward, up) (checks++, valid)
/* (a release build's: logged, and the game goes on) */
#define match_vassert(file, line, condition, message) \
	do { if (!(condition)) { logged++; note_state(message); } } while (0)
static void note_state(char const *message)
{
	/* ("biped <name> (<kind>): <state> vector failure: ...") */
	char const *state = strstr(message, "): ");

	CHECK(state != NULL && sscanf(state + 3, "%63s", last_state) == 1, "%s", message);
}

#include "under_test.inc"

/* a tick's checks, as biped_update makes them; the vectors go bad in the
step named (NULL: none) */
static void tick(char const *bad_step)
{
	static char const *const steps[] = { "pre-update", "pre-turning", "post-turning", "post-moving" };
	int index;

	logged = 0;
	last_state[0] = 0;
	for (index = 0; index < 4; index++)
	{
		if (bad_step && !strcmp(bad_step, steps[index]))
			valid = FALSE;
		biped_verify_object_vectors(0, steps[index]);
		/* (the first the log names) */
		if (logged && bad_step && !last_state[0])
			break;
	}
	(biped_verify_object_vectors)(0, "post-update");
}

int main(int argc, char **argv)
{
	char const *name = argc > 1 ? argv[1] : "";

	if (!strcmp(name, "good"))
	{
		tick(NULL);
		tick(NULL);
		CHECK(logged == 0, "%d logged of good vectors", logged);
		CHECK(checks == 2 * CHECKS_A_TICK, "%d checks in 2 ticks", checks);
		return 0;
	}
	if (!strcmp(name, "bad"))
	{
		tick("post-turning");
		CHECK(logged == BAD_CHECKS_LOGGED && !strcmp(last_state, "post-update"), "%d logged, the last at %s", logged,
			last_state);
		/* from the next tick on every step is checked, though the vectors
		are right again in between */
		valid = TRUE;
		checks = 0;
		tick(NULL);
		CHECK(checks == 5 && logged == 0, "%d checks, %d logged", checks, logged);
		tick("post-moving");
		CHECK(logged == 2, "%d logged", logged);
		return 0;
	}
	fprintf(stderr, "no such case: %s\n", name);
	return 2;
}
