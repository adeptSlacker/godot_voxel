#include "test_priority_dependency.h"
#include "../../engine/priority_dependency.h"
#include "../../util/memory/memory.h"
#include "../../util/testing/test_macros.h"

namespace zylann::voxel::tests {

namespace {

// Coarse LODs, because finer ones already reach the lowest distance priority well before the old 1000 unit cap
constexpr uint8_t COARSE_LOD = 6;

TaskPriority evaluate_at(
		const std::shared_ptr<PriorityDependency::ViewersData> &viewers,
		Vector3f block_position,
		float &out_distance_sq
) {
	PriorityDependency dep;
	dep.shared = viewers;
	dep.world_position = block_position;
	dep.drop_distance_squared = 0.f;
	return dep.evaluate(COARSE_LOD, 0, &out_distance_sq);
}

} // namespace

// Blocks further than 1000 units from every viewer used to all report the same distance, so their priorities were
// equal, and tasks with a longer drop distance were never dropped however far they got.
void test_priority_dependency_far_distances() {
	std::shared_ptr<PriorityDependency::ViewersData> viewers = make_shared_instance<PriorityDependency::ViewersData>();
	viewers->viewers.resize(2);
	viewers->viewers[0] = Vector3f(0, 0, 0);
	viewers->viewers[1] = Vector3f(100000, 0, 0);
	viewers->viewers_count = 1;

	float near_distance_sq;
	float far_distance_sq;
	float farther_distance_sq;
	const TaskPriority near_priority = evaluate_at(viewers, Vector3f(1500, 0, 0), near_distance_sq);
	const TaskPriority far_priority = evaluate_at(viewers, Vector3f(5000, 0, 0), far_distance_sq);
	const TaskPriority farther_priority = evaluate_at(viewers, Vector3f(30000, 0, 0), farther_distance_sq);

	ZN_TEST_ASSERT(Math::is_equal_approx(near_distance_sq, 1500.f * 1500.f));
	ZN_TEST_ASSERT(Math::is_equal_approx(far_distance_sq, 5000.f * 5000.f));
	ZN_TEST_ASSERT(Math::is_equal_approx(farther_distance_sq, 30000.f * 30000.f));
	ZN_TEST_ASSERT(near_priority.band0 > far_priority.band0);
	ZN_TEST_ASSERT(far_priority.band0 > farther_priority.band0);

	// The closest viewer counts, including ones beyond the old cap
	viewers->viewers_count = 2;
	float second_viewer_distance_sq;
	evaluate_at(viewers, Vector3f(98000, 0, 0), second_viewer_distance_sq);
	ZN_TEST_ASSERT(Math::is_equal_approx(second_viewer_distance_sq, 2000.f * 2000.f));

	// Huge distances don't overflow the priority
	float huge_distance_sq;
	const TaskPriority huge_priority = evaluate_at(viewers, Vector3f(1.0e18f, 0, 0), huge_distance_sq);
	ZN_TEST_ASSERT(huge_distance_sq > 1.0e30f);
	ZN_TEST_ASSERT(huge_priority.band0 == 0);

	// Without viewers, a fixed distance is still reported, so tasks with long drop distances aren't cancelled while
	// the viewer list is empty for a frame
	viewers->viewers_count = 0;
	float no_viewer_distance_sq;
	evaluate_at(viewers, Vector3f(5000, 0, 0), no_viewer_distance_sq);
	ZN_TEST_ASSERT(no_viewer_distance_sq == 999999.f);
}

} // namespace zylann::voxel::tests
