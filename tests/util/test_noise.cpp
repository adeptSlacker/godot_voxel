#include "test_noise.h"
#include "../../util/godot/core/packed_arrays.h"
#include "../../util/math/vector3d.h"
#include "../../util/noise/fast_noise_lite/fast_noise_lite.h"
#include "../../util/noise/fast_noise_lite/fast_noise_lite_range.h"
#include "../../util/noise/spot_noise_gd.h"
#include "../../util/testing/test_macros.h"

namespace zylann::tests {

void test_fnl_range() {
	Ref<ZN_FastNoiseLite> noise;
	noise.instantiate();
	noise->set_noise_type(ZN_FastNoiseLite::TYPE_OPEN_SIMPLEX_2S);
	noise->set_fractal_type(ZN_FastNoiseLite::FRACTAL_NONE);
	// noise->set_fractal_type(ZN_FastNoiseLite::FRACTAL_FBM);
	noise->set_fractal_octaves(1);
	noise->set_fractal_lacunarity(2.0);
	noise->set_fractal_gain(0.5);
	noise->set_period(512);
	noise->set_seed(0);

	const Vector3i min_pos(-1074, 1838, 5587);
	// const Vector3i max_pos(-1073, 1839, 5588);
	const Vector3i max_pos(-1058, 1854, 5603);

	const math::Interval x_range(min_pos.x, max_pos.x - 1);
	const math::Interval y_range(min_pos.y, max_pos.y - 1);
	const math::Interval z_range(min_pos.z, max_pos.z - 1);

	const math::Interval analytic_range = get_fnl_range_3d(**noise, x_range, y_range, z_range);

	math::Interval empiric_range;
	bool first_value = true;
	for (int z = min_pos.z; z < max_pos.z; ++z) {
		for (int y = min_pos.y; y < max_pos.y; ++y) {
			for (int x = min_pos.x; x < max_pos.x; ++x) {
				const float n = noise->get_noise_3d(x, y, z);
				if (first_value) {
					empiric_range.min = n;
					empiric_range.max = n;
					first_value = false;
				} else {
					empiric_range.min = math::min<real_t>(empiric_range.min, n);
					empiric_range.max = math::max<real_t>(empiric_range.max, n);
				}
			}
		}
	}

	ZN_TEST_ASSERT(analytic_range.contains(empiric_range));
}

// 3D OpenSimplex2 used to jump where the nearest lattice corners change. Terrain that scales the noise up a lot shows
// these jumps as long straight steps in the ground.
void test_fnl_open_simplex_2_continuity() {
	fast_noise_lite::FastNoiseLite fn(77);
	fn.SetFractalType(fast_noise_lite::FastNoiseLite::FractalType_None);
	fn.SetNoiseType(fast_noise_lite::FastNoiseLite::NoiseType_OpenSimplex2);
	fn.SetFrequency(1.f);

	const double step = 0.0005;
	double max_jump = 0.0;
	for (int line = 0; line < 500; ++line) {
		// Any set of lines works, as long as they cross many cells in different directions
		// Positions are always doubles: in single-precision builds, rounding them would look like jumps.
		const Vector3d origin(line * 1.37 - 300.0, line * 0.73 + 11.0, line * 2.11 - 90.0);
		Vector3d dir(Math::sin(line * 1.1), Math::cos(line * 2.3), Math::sin(line * 0.7 + 1.0));
		dir = dir * (1.0 / Math::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z));
		double n0 = 0.0;
		double n1 = 0.0;
		double n2 = 0.0;
		for (int i = 0; i < 2000; ++i) {
			const Vector3d pos = origin + dir * (i * step);
			const double n = fn.GetNoise<double>(pos.x, pos.y, pos.z);
			if (i > 2) {
				// The third difference of a smooth function is tiny at this step, so what remains is a jump
				max_jump = math::max(max_jump, Math::abs(n - 3.0 * n2 + 3.0 * n1 - n0));
			}
			n0 = n1;
			n1 = n2;
			n2 = n;
		}
	}
	ZN_TEST_ASSERT(max_jump < 0.0001);
}

void test_spot_noise() {
	Ref<ZN_SpotNoise> noise;
	noise.instantiate();
	const float cell_size = 42.f;
	noise->set_cell_size(cell_size);
	noise->set_jitter(0.6f);
	const Rect2 rect(200.f, -20.f, 100.f, 150.f);
	// This wasn't working outside of the (0,0) cell, reported on Discord by Phoenix
	const PackedVector2Array positions = noise->get_spot_positions_in_area_2d(rect);

	// Get cells that we know will generate in the rectangle
	const Vector2i cmin = Vector2i((rect.position / cell_size).ceil());
	const Vector2i cmax = Vector2i(((rect.position + rect.size) / cell_size).floor());
	const Vector2i csize = cmax - cmin;

	const int minimum_expected_spot_count = csize.x * csize.y;
	const int obtained_spot_count = positions.size();
	ZN_TEST_ASSERT(obtained_spot_count >= minimum_expected_spot_count);
}

} // namespace zylann::tests
