#include "harness.h"

#include <float.h>
#include <math.h>
#include <stdint.h>

struct real_matrix4x3
{
	real scale;
	real n[4][3];
};
typedef struct real_matrix4x3 real_matrix4x3;

#include "under_test.inc"

static uint32_t seed = 12345;

static uint32_t next(void)
{
	seed = seed * 1664525u + 1013904223u;
	return seed ^ (seed >> 15);
}

/* the scalar rows the game multiplied by, each element (b0 a0 + b1 a1) + b2 a2 */
static void reference(real_matrix4x3 const *a, real_matrix4x3 const *b, real_matrix4x3 *result)
{
	real_matrix4x3 product;
	int row, column;

	for (row = 0; row < 4; row++)
	{
		for (column = 0; column < 3; column++)
		{
			real value = b->n[row][0] * a->n[0][column] + b->n[row][1] * a->n[1][column] +
				b->n[row][2] * a->n[2][column];

			if (row == 3)
				value = value * a->scale + a->n[3][column];
			product.n[row][column] = value;
		}
	}
	product.scale = a->scale * b->scale;
	*result = product;
}

/* what an element is made of */
enum { ORDINARY, ANY_BITS, EDGES };

/* the values arithmetic treats specially, as their bits: zeros, ones, the
smallest and the largest subnormals, FLT_MIN and FLT_MAX, infinities, each
of both signs, and a quiet NaN; and a half, which makes a subnormal of
FLT_MIN */
static uint32_t const edges[] = { 0x00000000, 0x80000000, 0x3F800000, 0xBF800000, 0x00000001, 0x80000001, 0x007FFFFF,
	0x807FFFFF, 0x00800000, 0x80800000, 0x7F7FFFFF, 0xFF7FFFFF, 0x7F800000, 0xFF800000, 0x7FC00000, 0x3F000000 };
enum { EDGES_COUNT = sizeof(edges) / sizeof(edges[0]) };

static void matrix_random(real_matrix4x3 *matrix, int kind)
{
	real *elements = &matrix->scale;
	int index;

	for (index = 0; index < 13; index++)
	{
		if (kind == EDGES)
			/* (half of them zeros and ones, or nearly every sum is a NaN) */
			memcpy(&elements[index], &edges[next() % (next() % 2 ? 4 : EDGES_COUNT)], sizeof(edges[0]));
		else if (kind == ANY_BITS)
		{
			/* any float: subnormals, infinities and NaNs too */
			uint32_t bits = next();

			memcpy(&elements[index], &bits, sizeof(bits));
		}
		else
			elements[index] = (real)((int32_t)next()) / (real)(1u << (next() % 31));
	}
}

static void compare(real_matrix4x3 const *result, real_matrix4x3 const *expected, char const *what)
{
	real const *x = &result->scale, *y = &expected->scale;
	int index;

	for (index = 0; index < 13; index++)
		CHECK((isnan(x[index]) && isnan(y[index])) || !memcmp(&x[index], &y[index], sizeof(real)),
			"%s, element %d: %.9g, not %.9g", what, index, x[index], y[index]);
}

static void multiply_all_ways(int kind)
{
	/* (guards at each end: thirteen elements are written and no more) */
	struct { uint32_t before; real_matrix4x3 matrix; uint32_t after; } guarded;
	real_matrix4x3 a, b, expected;

	matrix_random(&a, kind);
	matrix_random(&b, kind);
	reference(&a, &b, &expected);
	guarded.before = guarded.after = 0xDEADBEEF;
	matrix4x3_multiply(&a, &b, &guarded.matrix);
	compare(&guarded.matrix, &expected, "apart");
	guarded.matrix = a;
	matrix4x3_multiply(&guarded.matrix, &b, &guarded.matrix);
	compare(&guarded.matrix, &expected, "into a");
	guarded.matrix = b;
	matrix4x3_multiply(&a, &guarded.matrix, &guarded.matrix);
	compare(&guarded.matrix, &expected, "into b");
	reference(&a, &a, &expected);
	guarded.matrix = a;
	matrix4x3_multiply(&guarded.matrix, &guarded.matrix, &guarded.matrix);
	compare(&guarded.matrix, &expected, "squared in place");
	CHECK(guarded.before == 0xDEADBEEF && guarded.after == 0xDEADBEEF, "written beside the matrix");
}

int main(int argc, char **argv)
{
	const char *case_name = argv[1];
	int i;

	CASE("matrices")
	{
		for (i = 0; i < 200000; i++)
			multiply_all_ways(ORDINARY);
		return 0;
	}
	CASE("any bits")
	{
		for (i = 0; i < 200000; i++)
			multiply_all_ways(ANY_BITS);
		return 0;
	}
	CASE("edges")
	{
		real smallest, largest;

		memcpy(&smallest, &edges[8], sizeof(smallest));
		memcpy(&largest, &edges[10], sizeof(largest));
		CHECK(smallest == FLT_MIN && largest == FLT_MAX, "%g, %g", smallest, largest);
		/* (as the game runs: subnormals are not taken for zero) */
		CHECK((*(volatile real *)&smallest) * 0.5f > 0.0f, "subnormals are zero here");
		/* each value on its own, everywhere, by each other */
		for (i = 0; i < EDGES_COUNT * EDGES_COUNT * 13; i++)
		{
			real_matrix4x3 a, b, expected, result;
			int index;

			for (index = 0; index < 13; index++)
			{
				memcpy(&(&a.scale)[index], &edges[i % EDGES_COUNT], sizeof(real));
				memcpy(&(&b.scale)[index], &edges[index == i / (EDGES_COUNT * EDGES_COUNT) ?
					i / EDGES_COUNT % EDGES_COUNT : 0], sizeof(real));
			}
			reference(&a, &b, &expected);
			matrix4x3_multiply(&a, &b, &result);
			compare(&result, &expected, "one value");
			reference(&b, &a, &expected);
			matrix4x3_multiply(&b, &a, &result);
			compare(&result, &expected, "by one value");
		}
		for (i = 0; i < 200000; i++)
			multiply_all_ways(EDGES);
		return 0;
	}
	CASE("time")
	{
		/* a chain, as a model's nodes are: each multiply takes the last's result */
		real_matrix4x3 bones[16], nodes[16];
		clock_t start;
		int j;

		for (i = 0; i < 16; i++)
		{
			memset(&bones[i], 0, sizeof(bones[i]));
			bones[i].scale = 1.0f;
			bones[i].n[0][0] = bones[i].n[2][1] = 1.0f;
			bones[i].n[1][2] = -1.0f;
			bones[i].n[3][0] = 0.001f * (real)i;
		}
		nodes[0] = bones[0];
		start = clock();
		for (j = 0; j < 4000000; j++)
		{
			for (i = 1; i < 16; i++)
				matrix4x3_multiply(&nodes[(i - 1) / 2], &bones[i], &nodes[i]);
			nodes[0].n[3][0] = nodes[15].n[3][1] * 0.5f;
		}
		printf("%.2f ns a multiply (%g)\n", (double)(clock() - start) / CLOCKS_PER_SEC * 1.0e9 / (4000000.0 * 15.0),
			nodes[15].n[3][0]);
		return 0;
	}
	return 2;
}
