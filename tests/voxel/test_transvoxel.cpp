#include "test_transvoxel.h"
#include "../../meshers/transvoxel/transvoxel.h"
#include "../../meshers/transvoxel/voxel_mesher_transvoxel.h"
#include "../../storage/mixel4.h"
#include "../../util/containers/std_vector.h"
#include "../../util/godot/classes/time.h"
#include "../../util/math/conv.h"
#include "../../util/math/funcs.h"
#include "../../util/string/format.h"
#include "../../util/testing/test_macros.h"
#include <algorithm>

namespace zylann::voxel::tests {

void test_transvoxel_issue772() {
	// There was a wrong assertion check on the values of component indices when texturing mode is SINGLE_S4

	VoxelBuffer voxels(VoxelBuffer::ALLOCATOR_DEFAULT);
	voxels.set_channel_depth(VoxelBuffer::CHANNEL_INDICES, VoxelBuffer::DEPTH_8_BIT);
	voxels.create(Vector3iUtil::create(8));
	{
		Vector3i pos;

		const float h = voxels.get_size().y / 2.f + 0.1f;

		for (pos.z = 0; pos.z < voxels.get_size().z; ++pos.z) {
			for (pos.x = 0; pos.x < voxels.get_size().x; ++pos.x) {
				for (pos.y = 0; pos.y < voxels.get_size().y; ++pos.y) {
					const float gy = pos.y;
					const float sd = gy - h;
					voxels.set_voxel_f(sd, pos, VoxelBuffer::CHANNEL_SDF);
					if (sd < 1.f) {
						const uint8_t material_index = (pos.x + pos.y + pos.z) & 0xff;
						voxels.set_voxel(material_index, pos, VoxelBuffer::CHANNEL_INDICES);
					}
				}
			}
		}
	}

	Ref<VoxelMesherTransvoxel> mesher;
	mesher.instantiate();
	mesher->set_texturing_mode(VoxelMesherTransvoxel::TEXTURES_SINGLE_S4);
	VoxelMesher::Output output;
	// Used to crash
	mesher->build(output, VoxelMesher::Input{ voxels, nullptr, Vector3i(), 0, false, false, false });

	ZN_TEST_ASSERT(!VoxelMesher::is_mesh_empty(output.surfaces));
}

namespace {

// Fills `voxels` with rolling hills plus some overhangs, so most cells are empty and a few thousand cross the surface,
// as in a typical terrain block.
void fill_bench_terrain(VoxelBuffer &voxels, Vector3i origin) {
	Vector3i pos;
	for (pos.z = 0; pos.z < voxels.get_size().z; ++pos.z) {
		for (pos.x = 0; pos.x < voxels.get_size().x; ++pos.x) {
			for (pos.y = 0; pos.y < voxels.get_size().y; ++pos.y) {
				const Vector3f wp = to_vec3f(pos + origin);
				const float height = 16.f + 6.f * Math::sin(wp.x * 0.11f) * Math::cos(wp.z * 0.07f) +
						3.f * Math::sin(wp.x * 0.31f + wp.z * 0.23f);
				const float cave = 4.f * Math::sin(wp.x * 0.2f) * Math::sin(wp.y * 0.25f) * Math::sin(wp.z * 0.2f);
				voxels.set_voxel_f(wp.y - height + cave, pos, VoxelBuffer::CHANNEL_SDF);
			}
		}
	}
}

} // namespace

// Times the Transvoxel regular mesh pass, and the whole `VoxelMesherTransvoxel::build`, on a 32^3 terrain block.
void bench_transvoxel_regular_mesh() {
	Ref<VoxelMesherTransvoxel> mesher;
	mesher.instantiate();
	const Vector3i size = Vector3iUtil::create(32 + mesher->get_minimum_padding() + mesher->get_maximum_padding());

	struct Case {
		const char *name;
		VoxelBuffer::Depth sdf_depth;
		VoxelMesherTransvoxel::TexturingMode texturing_mode;
	};
	const Case cases[] = {
		{ "sdf16", VoxelBuffer::DEPTH_16_BIT, VoxelMesherTransvoxel::TEXTURES_NONE },
		{ "sdf32", VoxelBuffer::DEPTH_32_BIT, VoxelMesherTransvoxel::TEXTURES_NONE },
		{ "sdf16_mixel4_uniform", VoxelBuffer::DEPTH_16_BIT, VoxelMesherTransvoxel::TEXTURES_MIXEL4_S4 },
	};

	const unsigned int block_count = 8;
	const unsigned int rounds = 30;

	for (const Case &c : cases) {
		StdVector<VoxelBuffer *> blocks;
		for (unsigned int i = 0; i < block_count; ++i) {
			VoxelBuffer *voxels = ZN_NEW(VoxelBuffer(VoxelBuffer::ALLOCATOR_DEFAULT));
			voxels->set_channel_depth(VoxelBuffer::CHANNEL_SDF, c.sdf_depth);
			voxels->create(size);
			fill_bench_terrain(*voxels, Vector3i(i * 32, 0, (i % 3) * 32));
			if (c.texturing_mode == VoxelMesherTransvoxel::TEXTURES_MIXEL4_S4) {
				// Uniform indices and weights, which is what a terrain without texturing data has
				voxels->set_channel_depth(VoxelBuffer::CHANNEL_INDICES, VoxelBuffer::DEPTH_16_BIT);
				voxels->set_channel_depth(VoxelBuffer::CHANNEL_WEIGHTS, VoxelBuffer::DEPTH_16_BIT);
				voxels->fill(mixel4::encode_indices_to_packed_u16(0, 1, 2, 3), VoxelBuffer::CHANNEL_INDICES);
				voxels->fill(mixel4::encode_weights_to_packed_u16_lossy(255, 0, 0, 0), VoxelBuffer::CHANNEL_WEIGHTS);
			}
			blocks.push_back(voxels);
		}
		mesher->set_texturing_mode(c.texturing_mode);

		StdVector<uint64_t> regular_times;
		StdVector<uint64_t> build_times;
		size_t vertex_count = 0;
		transvoxel::Cache cache;
		transvoxel::MeshArrays arrays;

		for (unsigned int round = 0; round < rounds; ++round) {
			uint64_t t0 = Time::get_singleton()->get_ticks_usec();
			for (const VoxelBuffer *voxels : blocks) {
				arrays.clear();
				transvoxel::build_regular_mesh(
						*voxels,
						VoxelBuffer::CHANNEL_SDF,
						0,
						static_cast<transvoxel::TexturingMode>(c.texturing_mode),
						cache,
						arrays,
						nullptr,
						mesher->get_edge_clamp_margin(),
						false
				);
				vertex_count = arrays.vertices.size();
			}
			const uint64_t t1 = Time::get_singleton()->get_ticks_usec();
			for (const VoxelBuffer *voxels : blocks) {
				VoxelMesher::Output output;
				mesher->build(output, VoxelMesher::Input{ *voxels, nullptr, Vector3i(), 0, false, true, false });
			}
			const uint64_t t2 = Time::get_singleton()->get_ticks_usec();
			regular_times.push_back(t1 - t0);
			build_times.push_back(t2 - t1);
		}

		std::sort(regular_times.begin(), regular_times.end());
		std::sort(build_times.begin(), build_times.end());

		print_line(
				format("bench_transvoxel_regular_mesh {}: regular mesh {} us/block, full build {} us/block (median of "
					   "{} rounds, {} vertices in the last block)",
					   c.name,
					   regular_times[rounds / 2] / block_count,
					   build_times[rounds / 2] / block_count,
					   rounds,
					   vertex_count)
		);

		for (VoxelBuffer *voxels : blocks) {
			ZN_DELETE(voxels);
		}
	}
}

} // namespace zylann::voxel::tests
