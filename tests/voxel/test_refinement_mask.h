#ifndef VOXEL_TEST_REFINEMENT_MASK_H
#define VOXEL_TEST_REFINEMENT_MASK_H

namespace zylann::voxel::tests {

void test_refinement_mask_grading();
void test_refinement_mask_empty();
void test_lod_distance_for_pixel_error();
#ifdef VOXEL_ENABLE_SMOOTH_MESHING
void test_refinement_detail_texture_settings();
#endif

} // namespace zylann::voxel::tests

#endif // VOXEL_TEST_REFINEMENT_MASK_H
