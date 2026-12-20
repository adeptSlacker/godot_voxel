#ifndef VOXEL_TEST_RAYCAST_H
#define VOXEL_TEST_RAYCAST_H

namespace zylann::voxel::tests {

void test_raycast_sdf();
void test_raycast_blocky();
void test_raycast_blocky_no_cache_graph();
void test_raycast_sdf_infinite_distance();
void test_raycast_world_scaled();

} // namespace zylann::voxel::tests

#endif // VOXEL_TEST_RAYCAST_H
