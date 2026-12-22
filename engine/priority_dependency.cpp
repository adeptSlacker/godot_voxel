#include "priority_dependency.h"
#include "../constants/voxel_constants.h"
#include "../util/math/funcs.h"
#include <limits>

namespace zylann::voxel {

TaskPriority PriorityDependency::evaluate(uint8_t lod_index, uint8_t band2_priority, float *out_closest_distance_sq) {
	TaskPriority priority;
	ZN_ASSERT_RETURN_V(shared != nullptr, priority);

	const StdVector<Vector3f> &viewer_positions = shared->viewers;
	const unsigned int viewer_count = shared->viewers_count;
	ZN_ASSERT_RETURN_V(viewer_count <= viewer_positions.size(), priority);

	const Vector3f block_position = world_position;

	// When there are no viewers, we can't really prioritize by distance, so a fixed distance is reported. Tasks whose
	// drop distance is shorter get cancelled. That list can also be empty for a frame when viewers are created at the
	// same time as the first terrain (see `PriorityDependency`), so tasks with longer drop distances must not be
	// cancelled because of it.
	static constexpr float NO_VIEWER_DISTANCE_SQ = 999999.f;
	float closest_distance_sq = NO_VIEWER_DISTANCE_SQ;

	if (viewer_count > 0) {
		// Not starting from the no-viewer distance: blocks further than it from every viewer must report their real
		// distance, otherwise they all share the same priority, and tasks for blocks left far behind (after a
		// teleport, or fast travel) are never dropped.
		closest_distance_sq = std::numeric_limits<float>::max();
		for (unsigned int i = 0; i < viewer_count; ++i) {
			const float d = math::distance_squared(viewer_positions[i], block_position);
			if (d < closest_distance_sq) {
				closest_distance_sq = d;
			}
		}
	}

	if (out_closest_distance_sq != nullptr) {
		*out_closest_distance_sq = closest_distance_sq;
	}

	// TODO Any way to optimize out the sqrt? Maybe with a fast integer version?
	// I added it because the LOD modifier was not working with squared distances,
	// which led blocks to subdivide too much compared to their neighbors, making cracks more likely to happen
	// Clamped before conversion, so huge distances don't overflow. Priority bottoms out long before that.
	const int distance = static_cast<int>(math::min(Math::sqrt(closest_distance_sq), 1.0e9f));

	// TODO Prioritizing LOD makes generation slower... but not prioritizing makes cracks more likely to appear...
	// This could be fixed by allowing the volume to preemptively request blocks of the next LOD?
	//
	// Higher lod indexes come first to allow the octree to subdivide.
	// Then comes distance, which is modified by how much in view the block is
	// priority += (constants::MAX_LOD - lod_index) * 10000;

	// Closer is higher priority. Decreases over distance.
	// Scaled by LOD because we segment priority by LOD too in band 1.
	priority.band0 = math::max(TaskPriority::BAND_MAX - math::arithmetic_rshift(distance, 4 + lod_index), 0);
	// Note: in the past, making lower LOD indices (aka closer detailed ones) have higher priority made cracks between
	// meshes more likely to appear somehow, so for a while I had it inverted. But that priority makes sense so I
	// changed it back. Will see later if that really causes any issue.
	priority.band1 = constants::MAX_LOD - lod_index;
	priority.band2 = band2_priority;
	priority.band3 = constants::TASK_PRIORITY_BAND3_DEFAULT;

	return priority;
}

} // namespace zylann::voxel
