#ifndef VOXEL_GD_NOISE_RANGE_H
#define VOXEL_GD_NOISE_RANGE_H

#include "../godot/macros.h"
#include "../math/interval.h"

ZN_GODOT_FORWARD_DECLARE(class Noise)

namespace zylann {

// Range used for noise whose output is not known to be bounded. It is finite on purpose: infinite intervals turn into
// NaN through operations like `* 0`, which range analysis does not tolerate. It is large enough that no realistic
// generator output would be classified as uniform because of it.
inline math::Interval get_unknown_noise_range() {
	return math::Interval(-1e6f, 1e6f);
}

math::Interval get_range_2d(const Noise &noise, math::Interval x, math::Interval y);
math::Interval get_range_3d(const Noise &noise, math::Interval x, math::Interval y, math::Interval z);

} // namespace zylann

#endif // VOXEL_GD_NOISE_RANGE_H
