#include "gd_noise_range.h"
#include "../godot/classes/fast_noise_lite.h"
#include "../godot/classes/noise.h"

namespace zylann {

// It is not possible to do the same level of range analysis with Godot's `FastNoiseLite`, because it does not expose
// the internal instance of FastNoiseLite, and the official library does not expose some internals either.
// Maybe we could create a temporary instance of our own version and piggyback on it?

namespace {

math::Interval get_range(const Noise &noise) {
	// TODO Implement Godot's Noise range analysis
	const FastNoiseLite *fnl = Object::cast_to<FastNoiseLite>(&noise);
	if (fnl == nullptr) {
		// Other implementations (NoiseTexture-backed, scripts, extensions...) can output anything
		return get_unknown_noise_range();
	}
	if (fnl->get_noise_type() == FastNoiseLite::TYPE_CELLULAR &&
		fnl->get_cellular_return_type() != FastNoiseLite::RETURN_CELL_VALUE) {
		// Cellular distances are not bounded to [-1, 1]
		return get_unknown_noise_range();
	}
	return { -1.f, 1.f };
}

} // namespace

math::Interval get_range_2d(const Noise &noise, math::Interval x, math::Interval y) {
	return get_range(noise);
}

math::Interval get_range_3d(const Noise &noise, math::Interval x, math::Interval y, math::Interval z) {
	return get_range(noise);
}

} // namespace zylann
