/* (the game's own data arrays, not the harness's) */
#define data_array harness_data_array
#define datum_header harness_datum_header
#define datum_get harness_datum_get
#include "harness.h"
#undef data_array
#undef datum_header
#undef datum_get
#undef match_assert

#include <stdarg.h>

#define HALO_RELEASE 1
#define TAG_STRING_LENGTH 31

static int asserted, reported;
static char last_report[256];

#define match_assert(file, line, condition) if (!(condition)) { asserted++; }
#define csprintf snprintf_message

static char *snprintf_message(char *buffer, char const *format, ...)
{
	va_list arguments;

	va_start(arguments, format);
	vsnprintf(buffer, 128, format, arguments);
	va_end(arguments);
	return buffer;
}

static void release_assert_failed(char const *information, char const *file, long line, boolean fatal)
{
	CHECK(line == 412 && fatal, "reported as line %ld", line);
	reported++;
	strcpy(last_report, information);
}

#include "under_test.inc"

enum { MAXIMUM = 40, SIZE = 12 };
static unsigned char storage[(MAXIMUM + 2) * SIZE];

/* what datum_get gives: the datum of the index in use, of the identifier asked for (or any, for none) */
static void *expected(struct data_array *data, long index)
{
	short identifier = (short)(index >> 16), absolute = (short)index;
	struct datum_header *header;

	if (absolute < 0 || absolute >= data->count)
		return NULL;
	header = (struct datum_header *)((unsigned char *)data->data + data->size * absolute);
	return header->identifier && (!identifier || identifier == header->identifier) ? header : NULL;
}

int main(int argc, char **argv)
{
	const char *case_name = argv[1];
	struct data_array data;
	long absolute, identifier;

	memset(&data, 0, sizeof(data));
	strcpy(data.name, "things");
	data.maximum_count = MAXIMUM;
	data.count = 30;
	data.size = SIZE;
	data.valid = TRUE;
	data.data = storage + SIZE;
	/* (every datum's memory looks used, before the first and past the last too: every fourth in the array is not) */
	for (absolute = -1; absolute <= MAXIMUM; absolute++)
		*(short *)(storage + SIZE + absolute * SIZE) = (short)(absolute >= 0 && absolute % 4 == 3 ? 0 : 0x7FF0 + absolute);

	CASE("every index")
	{
		for (absolute = -3; absolute < MAXIMUM + 3; absolute++)
		{
			for (identifier = 0x7FE0; identifier < 0x8040; identifier++)
			{
				long index = (long)(((unsigned long)(identifier == 0x7FE0 ? 0 : identifier) << 16) | (absolute & 0xFFFF));
				void *right = expected(&data, index);
				int before = reported;

				CHECK(datum_get(&data, index) == right, "index %08lx", (unsigned long)index);
				CHECK(reported == before + !right, "index %08lx reported %d times", (unsigned long)index, reported - before);
			}
		}
		CHECK(!asserted, "%d assertions", asserted);
		return 0;
	}
	CASE("what it says")
	{
		CHECK(!datum_get(&data, 0x12340003), "an unused datum was given");
		CHECK(!strncmp(last_report, "things index #3 (0x12340003) is unused or changed (asked from ", 62), "said: %s", last_report);
		data.identifier_zero_invalid = TRUE;
		CHECK(datum_get(&data, 1) && asserted == 1, "an index without an identifier passed");
		data.valid = FALSE;
		datum_get(&data, 0x7FF10001);
		CHECK(asserted == 2, "an array that is not valid passed");
		return 0;
	}
	return 2;
}
