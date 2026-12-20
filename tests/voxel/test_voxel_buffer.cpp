#include "test_voxel_buffer.h"
#include "../../edition/voxel_tool_buffer.h"
#include "../../storage/metadata/voxel_metadata_factory.h"
#include "../../storage/metadata/voxel_metadata_variant.h"
#include "../../storage/voxel_buffer_gd.h"
#include "../../streams/voxel_block_serializer.h"
#include "../../util/containers/dynamic_bitset.h"
#include "../../util/godot/classes/time.h"
#include "../../util/godot/core/random_pcg.h"
#include "../../util/io/log.h"
#include "../../util/string/format.h"
#include "../../util/string/std_string.h"
#include "../../util/testing/test_macros.h"
#include "test_util.h"
#include <array>
#include <sstream>

namespace zylann::voxel::tests {

void test_voxel_buffer_create() {
	// This test was a repro for a memory corruption crash. The point of this test is to check it doesn't crash,
	// so there is no particular conditions to check.
	VoxelBuffer generated_voxels(VoxelBuffer::ALLOCATOR_DEFAULT);
	generated_voxels.create(Vector3i(5, 5, 5));
	generated_voxels.set_voxel_f(-0.7f, 3, 3, 3, VoxelBuffer::CHANNEL_SDF);
	generated_voxels.create(Vector3i(16, 16, 18));
	// This was found to cause memory corruption at this point because channels got re-allocated using the new size,
	// but were filled using the old size, which was greater, and accessed out of bounds memory.
	// The old size was used because the `_size` member was assigned too late in the process.
	// The corruption did not cause a crash here, but somewhere random where malloc was used shortly after.
	generated_voxels.create(Vector3i(1, 16, 18));
}

class CustomMetadataTest : public ICustomVoxelMetadata {
public:
	static const uint8_t ID = VoxelMetadata::TYPE_CUSTOM_BEGIN + 10;

	uint8_t a;
	uint8_t b;
	uint8_t c;

	size_t get_serialized_size() const override {
		// Note, `sizeof(CustomMetadataTest)` gives 16 here. Probably because of vtable
		return 3;
	}

	size_t serialize(Span<uint8_t> dst) const override {
		dst[0] = a;
		dst[1] = b;
		dst[2] = c;
		return get_serialized_size();
	}

	bool deserialize(Span<const uint8_t> src, uint64_t &out_read_size) override {
		a = src[0];
		b = src[1];
		c = src[2];
		out_read_size = get_serialized_size();
		return true;
	}

	ICustomVoxelMetadata *duplicate() override {
		CustomMetadataTest *d = ZN_NEW(CustomMetadataTest);
		*d = *this;
		return d;
	}

	bool operator==(const CustomMetadataTest &other) const {
		return a == other.a && b == other.b && c == other.c;
	}

	uint8_t get_type_index() const override {
		return ID;
	}

	bool equals(const ICustomVoxelMetadata &other) const override {
		if (other.get_type_index() != get_type_index()) {
			return false;
		}
#ifdef DEBUG_ENABLED
		ZN_ASSERT(dynamic_cast<const CustomMetadataTest *>(&other) != nullptr);
#endif
		const CustomMetadataTest &other_self = static_cast<const CustomMetadataTest &>(other);
		return (*this) == other_self;
	}
};

void test_voxel_buffer_metadata() {
	// Basic get and set
	{
		VoxelBuffer vb(VoxelBuffer::ALLOCATOR_DEFAULT);
		vb.create(10, 10, 10);

		VoxelMetadata *meta = vb.get_or_create_voxel_metadata(Vector3i(1, 2, 3));
		ZN_TEST_ASSERT(meta != nullptr);
		meta->set_u64(1234567890);

		const VoxelMetadata *meta2 = vb.get_voxel_metadata(Vector3i(1, 2, 3));
		ZN_TEST_ASSERT(meta2 != nullptr);
		ZN_TEST_ASSERT(meta2->get_type() == meta->get_type());
		ZN_TEST_ASSERT(meta2->get_u64() == meta->get_u64());
	}
	// Serialization
	{
		VoxelBuffer vb(VoxelBuffer::ALLOCATOR_DEFAULT);
		vb.create(10, 10, 10);

		{
			VoxelMetadata *meta0 = vb.get_or_create_voxel_metadata(Vector3i(1, 2, 3));
			ZN_TEST_ASSERT(meta0 != nullptr);
			meta0->set_u64(1234567890);
		}

		{
			VoxelMetadata *meta1 = vb.get_or_create_voxel_metadata(Vector3i(4, 5, 6));
			ZN_TEST_ASSERT(meta1 != nullptr);
			meta1->clear();
		}

		struct RemoveTypeOnExit {
			~RemoveTypeOnExit() {
				VoxelMetadataFactory::get_singleton().remove_constructor(CustomMetadataTest::ID);
			}
		};
		RemoveTypeOnExit rmtype;
		VoxelMetadataFactory::get_singleton().add_constructor_by_type<CustomMetadataTest>(CustomMetadataTest::ID);
		{
			VoxelMetadata *meta2 = vb.get_or_create_voxel_metadata(Vector3i(7, 8, 9));
			ZN_TEST_ASSERT(meta2 != nullptr);
			CustomMetadataTest *custom = ZN_NEW(CustomMetadataTest);
			custom->a = 10;
			custom->b = 20;
			custom->c = 30;
			meta2->set_custom(CustomMetadataTest::ID, custom);
		}

		BlockSerializer::SerializeResult sresult = BlockSerializer::serialize(vb);
		ZN_TEST_ASSERT(sresult.success);
		StdVector<uint8_t> bytes = sresult.data;

		VoxelBuffer rvb(VoxelBuffer::ALLOCATOR_DEFAULT);
		ZN_TEST_ASSERT(BlockSerializer::deserialize(to_span(bytes), rvb));

		const FlatMapMoveOnly<Vector3i, VoxelMetadata> &vb_meta_map = vb.get_voxel_metadata();
		const FlatMapMoveOnly<Vector3i, VoxelMetadata> &rvb_meta_map = rvb.get_voxel_metadata();

		ZN_TEST_ASSERT(vb_meta_map.size() == rvb_meta_map.size());

		for (auto it = vb_meta_map.begin(); it != vb_meta_map.end(); ++it) {
			const VoxelMetadata &meta = it->value;
			const VoxelMetadata *rmeta = rvb_meta_map.find(it->key);

			ZN_TEST_ASSERT(rmeta != nullptr);
			ZN_TEST_ASSERT(rmeta->get_type() == meta.get_type());

			switch (meta.get_type()) {
				case VoxelMetadata::TYPE_EMPTY:
					break;
				case VoxelMetadata::TYPE_U64:
					ZN_TEST_ASSERT(meta.get_u64() == rmeta->get_u64());
					break;
				case CustomMetadataTest::ID: {
					const CustomMetadataTest &custom = static_cast<const CustomMetadataTest &>(meta.get_custom());
					const CustomMetadataTest &rcustom = static_cast<const CustomMetadataTest &>(rmeta->get_custom());
					ZN_TEST_ASSERT(custom == rcustom);
				} break;
				default:
					ZN_TEST_ASSERT(false);
					break;
			}
		}
	}
}

void test_voxel_buffer_metadata_gd() {
	// Basic get and set (Godot)
	{
		Ref<godot::VoxelBuffer> vb;
		vb.instantiate();
		vb->create(10, 10, 10);

		Array meta;
		meta.push_back("Hello");
		meta.push_back("World");
		meta.push_back(42);

		vb->set_voxel_metadata(Vector3i(1, 2, 3), meta);

		Array read_meta = vb->get_voxel_metadata(Vector3i(1, 2, 3));
		ZN_TEST_ASSERT(read_meta.size() == meta.size());
		ZN_TEST_ASSERT(read_meta == meta);
	}
	// Comparison 1
	{
		Ref<godot::VoxelBuffer> vb1;
		vb1.instantiate();
		vb1->create(10, 10, 10);
		vb1->set_voxel_metadata(Vector3i(1, 2, 3), 42);

		Ref<godot::VoxelBuffer> vb2;
		vb2.instantiate();
		vb2->create(10, 10, 10);
		vb2->set_voxel_metadata(Vector3i(1, 2, 3), 42);

		ZN_TEST_ASSERT(vb1->get_buffer().equals(vb2->get_buffer()) == true);
	}
	// Comparison 2
	{
		Ref<godot::VoxelBuffer> vb1;
		vb1.instantiate();
		vb1->create(10, 10, 10);
		vb1->set_voxel_metadata(Vector3i(1, 2, 3), 42);

		Ref<godot::VoxelBuffer> vb2;
		vb2.instantiate();
		vb2->create(10, 10, 10);
		vb2->set_voxel_metadata(Vector3i(5, 6, 7), 42);

		ZN_TEST_ASSERT(vb1->get_buffer().equals(vb2->get_buffer()) == false);
	}
	// Duplication
	{
		Ref<godot::VoxelBuffer> vb1;
		vb1.instantiate();
		vb1->create(10, 10, 10);
		vb1->set_voxel_metadata(Vector3i(1, 2, 3), 42);

		Ref<godot::VoxelBuffer> vb2 = vb1->duplicate(true);

		ZN_TEST_ASSERT(vb1->get_buffer().equals(vb2->get_buffer()));

		vb2->set_voxel_metadata(Vector3i(1, 2, 3), 43);
		ZN_TEST_ASSERT(vb1->get_buffer().equals(vb2->get_buffer()) == false);
	}
	// Serialization (Godot)
	{
		Ref<godot::VoxelBuffer> vb;
		vb.instantiate();
		vb->create(10, 10, 10);

		{
			Array meta0;
			meta0.push_back("Hello");
			meta0.push_back("World");
			meta0.push_back(42);
			vb->set_voxel_metadata(Vector3i(1, 2, 3), meta0);
		}
		{
			Dictionary meta1;
			meta1["One"] = 1;
			meta1["Two"] = 2.5;
			meta1["Three"] = Basis();
			vb->set_voxel_metadata(Vector3i(4, 5, 6), meta1);
		}

		BlockSerializer::SerializeResult sresult = BlockSerializer::serialize(vb->get_buffer());
		ZN_TEST_ASSERT(sresult.success);
		StdVector<uint8_t> bytes = sresult.data;

		Ref<godot::VoxelBuffer> vb2;
		vb2.instantiate();

		ZN_TEST_ASSERT(BlockSerializer::deserialize(to_span(bytes), vb2->get_buffer()));

		ZN_TEST_ASSERT(vb2->get_buffer().equals(vb->get_buffer()));

		// `equals` does not compare metadata at the moment, mainly because it's not trivial and there is no use case
		// for it apart from this test, so do it manually

		const FlatMapMoveOnly<Vector3i, VoxelMetadata> &vb_meta_map = vb->get_buffer().get_voxel_metadata();
		const FlatMapMoveOnly<Vector3i, VoxelMetadata> &vb2_meta_map = vb2->get_buffer().get_voxel_metadata();

		ZN_TEST_ASSERT(vb_meta_map.size() == vb2_meta_map.size());

		for (auto it = vb_meta_map.begin(); it != vb_meta_map.end(); ++it) {
			const VoxelMetadata &meta = it->value;
			ZN_TEST_ASSERT(meta.get_type() == godot::METADATA_TYPE_VARIANT);

			const VoxelMetadata *meta2 = vb2_meta_map.find(it->key);
			ZN_TEST_ASSERT(meta2 != nullptr);
			ZN_TEST_ASSERT(meta2->get_type() == meta.get_type());

			const godot::VoxelMetadataVariant &metav =
					static_cast<const godot::VoxelMetadataVariant &>(meta.get_custom());
			const godot::VoxelMetadataVariant &meta2v =
					static_cast<const godot::VoxelMetadataVariant &>(meta2->get_custom());
			ZN_TEST_ASSERT(metav.data == meta2v.data);
		}
	}
}

namespace {

template <size_t N>
void load_from_array_litteral_xzy(
		VoxelBuffer &vb,
		const uint8_t channel_index,
		const uint8_t (&array)[N],
		const Vector3i size
) {
	vb.create(size);
	unsigned int i = 0;
	for (int y = 0; y < size.y; ++y) {
		for (int z = 0; z < size.z; ++z) {
			for (int x = 0; x < size.x; ++x) {
				ZN_ASSERT(i < N);
				vb.set_voxel(array[i], Vector3i(x, y, z), channel_index);
				++i;
			}
		}
	}
}

} // namespace

void test_voxel_buffer_paste_masked() {
	VoxelBuffer src(VoxelBuffer::ALLOCATOR_DEFAULT);
	VoxelBuffer dst(VoxelBuffer::ALLOCATOR_DEFAULT);

	// clang-format off
	const uint8_t src_values[] {
		0, 0, 0, 0, 0, //
		0, 1, 0, 0, 0, //
		0, 1, 1, 0, 0, //
		0, 1, 1, 1, 0, //
		//
		0, 0, 1, 1, 0, //
		0, 0, 1, 1, 0, //
		0, 0, 1, 1, 0, //
		0, 0, 1, 1, 0, //
		//
		0, 1, 1, 1, 0, //
		0, 0, 0, 0, 0, //
		0, 0, 0, 0, 0, //
		0, 1, 1, 1, 0, //
	};
	// clang-format on

	// const uint8_t src_values_pretransformed[] = {
	// 	0, 0, 0, 0, //
	// 	0, 0, 0, 0, //
	// 	1, 0, 0, 0, //
	// 	1, 1, 0, 0, //
	// 	1, 1, 1, 0, //
	// 	//
	// 	0, 0, 0, 0, //
	// 	0, 1, 1, 0, //
	// 	0, 1, 1, 0, //
	// 	0, 1, 1, 0, //
	// 	0, 1, 1, 0, //
	// 	//
	// 	0, 0, 0, 0, //
	// 	1, 1, 1, 0, //
	// 	0, 0, 0, 0, //
	// 	0, 0, 0, 0, //
	// 	1, 1, 1, 0, //
	// };

	// clang-format off
	const uint8_t dst_values[] {
		3, 3, 3, 3, //
		3, 3, 3, 3, //
		3, 3, 3, 3, //
		3, 3, 3, 3, //
		3, 3, 3, 3, //
		//
		2, 2, 2, 2, //
		2, 2, 2, 2, //
		3, 3, 3, 3, //
		3, 3, 3, 3, //
		3, 3, 3, 3, //
		//
		3, 3, 3, 3, //
		3, 2, 2, 3, //
		3, 2, 2, 3, //
		3, 3, 3, 3, //
		3, 3, 3, 3, //
		//
	};
	// clang-format on

	const Vector3i paste_dst_pos(-1, 0, 1);
	const uint8_t src_mask_value = 0;
	const uint8_t dst_mask_value = 3;

	// clang-format off
	const uint8_t expected_values[] = {
		3, 3, 3, 3, //
		3, 3, 3, 3, //
		1, 3, 3, 3, //
		1, 1, 3, 3, //
		1, 1, 1, 3, //
		//
		2, 2, 2, 2, //
		2, 2, 2, 2, //
		3, 1, 1, 3, //
		3, 1, 1, 3, //
		3, 1, 1, 3, //
		//
		3, 3, 3, 3, //
		1, 2, 2, 3, //
		3, 2, 2, 3, //
		3, 3, 3, 3, //
		1, 1, 1, 3, //
		//
	};
	// clang-format on

	const uint8_t copied_channel_index = VoxelBuffer::CHANNEL_TYPE;
	const uint8_t src_mask_channel_index = VoxelBuffer::CHANNEL_TYPE;
	const uint8_t dst_mask_channel_index = VoxelBuffer::CHANNEL_TYPE;

	load_from_array_litteral_xzy(src, copied_channel_index, src_values, Vector3i(5, 3, 4));
	load_from_array_litteral_xzy(dst, copied_channel_index, dst_values, Vector3i(4, 3, 5));

	paste_src_masked_dst_writable_value(
			to_single_element_span(copied_channel_index),
			src,
			src_mask_channel_index,
			src_mask_value,
			dst,
			paste_dst_pos,
			dst_mask_channel_index,
			dst_mask_value,
			true
	);

	VoxelBuffer expected(VoxelBuffer::ALLOCATOR_DEFAULT);
	expected.create(dst.get_size());
	load_from_array_litteral_xzy(expected, copied_channel_index, expected_values, expected.get_size());

	if (!dst.equals(expected)) {
		print_channel_as_ascii(dst, copied_channel_index, 0);
	}

	ZN_TEST_ASSERT(dst.equals(expected));
}

void test_voxel_buffer_paste_masked_metadata() {
	Ref<zylann::voxel::godot::VoxelBuffer> src_buffer;
	src_buffer.instantiate();
	src_buffer->create(3, 4, 5);

	src_buffer->set_voxel_metadata(Vector3i(1, 1, 1), 100);
	src_buffer->set_voxel_metadata(Vector3i(2, 1, 1), 101);
	src_buffer->set_voxel_metadata(Vector3i(1, 2, 1), 102);
	src_buffer->set_voxel_metadata(Vector3i(2, 2, 1), 103);
	src_buffer->set_voxel_metadata(Vector3i(1, 1, 2), 104);
	src_buffer->set_voxel_metadata(Vector3i(2, 1, 2), 105);
	src_buffer->set_voxel_metadata(Vector3i(1, 2, 2), 106);
	src_buffer->set_voxel_metadata(Vector3i(2, 2, 2), 107);

	// This should not get copied due to masking
	src_buffer->set_voxel_metadata(Vector3i(2, 2, 4), 200);

	const VoxelBuffer::ChannelId channel = VoxelBuffer::CHANNEL_TYPE;
	src_buffer->set_voxel(1, 0, 0, 0, channel); // Specifically to erase the metadata in dst_buffer
	src_buffer->set_voxel(1, 1, 1, 1, channel);
	src_buffer->set_voxel(1, 2, 1, 1, channel);
	src_buffer->set_voxel(1, 1, 2, 1, channel);
	src_buffer->set_voxel(1, 2, 2, 1, channel);
	src_buffer->set_voxel(1, 1, 1, 2, channel);
	src_buffer->set_voxel(1, 2, 1, 2, channel);
	src_buffer->set_voxel(1, 1, 2, 2, channel);
	src_buffer->set_voxel(1, 2, 2, 2, channel);

	Ref<zylann::voxel::godot::VoxelBuffer> dst_buffer;
	dst_buffer.instantiate();
	dst_buffer->create(8, 8, 8);
	const int dst_default_value = 2;
	dst_buffer->fill(dst_default_value, channel);
	// This metadata will get overwritten, since (0,0,0) has no metadata in src_buffer
	dst_buffer->set_voxel_metadata(Vector3i(1, 2, 3), 300);
	// This one will not get erased because out of range of the pasted area
	const Vector3i preserved_metadata_dst_pos(0, 2, 3);
	dst_buffer->set_voxel_metadata(preserved_metadata_dst_pos, 301);

	Ref<zylann::voxel::godot::VoxelBuffer> dst_buffer_original = dst_buffer->duplicate(true);

	Ref<VoxelTool> vt = dst_buffer->get_voxel_tool();
	const Vector3i dst_paste_origin(1, 2, 3);
	const int mask_value = 0;
	vt->paste_masked(dst_paste_origin, src_buffer, VoxelBuffer::ALL_CHANNELS_MASK, channel, mask_value);

	dst_buffer->get_buffer().check_voxel_metadata_integrity();

	for (int z = 0; z < dst_buffer->get_size().z; ++z) {
		for (int x = 0; x < dst_buffer->get_size().x; ++x) {
			for (int y = 0; y < dst_buffer->get_size().y; ++y) {
				const Vector3i dst_pos(x, y, z);

				const int dst_v = dst_buffer->get_voxel(x, y, z, channel);
				// 0 values must not have been copied
				ZN_TEST_ASSERT(dst_v != 0);

				if (dst_v == dst_default_value) {
					// All cells not pasted onto must have kept their original metadata
					const Variant dst_m = dst_buffer->get_voxel_metadata(dst_pos);
					const Variant dst_m_original = dst_buffer_original->get_voxel_metadata(dst_pos);
					ZN_TEST_ASSERT(dst_m == dst_m_original);
				}
			}
		}
	}

	// print_channel_as_ascii(dst_buffer->get_buffer(), channel);

	for (int z = 0; z < src_buffer->get_size().z; ++z) {
		for (int x = 0; x < src_buffer->get_size().x; ++x) {
			for (int y = 0; y < src_buffer->get_size().y; ++y) {
				const Vector3i src_pos(x, y, z);
				const Vector3i dst_pos = dst_paste_origin + src_pos;

				// Voxel values in the copied area must be equal
				const int src_v = src_buffer->get_voxel(src_pos.x, src_pos.y, src_pos.z, channel);
				const int dst_v = dst_buffer->get_voxel(dst_pos.x, dst_pos.y, dst_pos.z, channel);
				if (src_v == mask_value) {
					ZN_TEST_ASSERT(dst_v == dst_default_value);
				} else {
					ZN_TEST_ASSERT(dst_v == src_v);
				}

				// Metadata in copied area must be equal
				const Variant src_m = src_buffer->get_voxel_metadata(src_pos);
				const Variant dst_m = dst_buffer->get_voxel_metadata(dst_pos);
				if (src_v == mask_value) {
					// Preserved cell
					const Variant dst_m_original = dst_buffer_original->get_voxel_metadata(dst_pos);
					ZN_TEST_ASSERT(dst_m == dst_m_original);
				} else {
					// Overwritten
					ZN_TEST_ASSERT(dst_m == src_m);
				}
			}
		}
	}
}

void test_voxel_buffer_paste_masked_metadata_oob() {
	Ref<zylann::voxel::godot::VoxelBuffer> src_buffer;
	src_buffer.instantiate();
	src_buffer->create(3, 1, 1);

	src_buffer->set_voxel_metadata(Vector3i(0, 0, 0), 100);
	src_buffer->set_voxel_metadata(Vector3i(1, 0, 0), 101);
	src_buffer->set_voxel_metadata(Vector3i(2, 0, 0), 101);

	const VoxelBuffer::ChannelId channel = VoxelBuffer::CHANNEL_TYPE;
	src_buffer->set_voxel(1, 0, 0, 0, channel);
	src_buffer->set_voxel(1, 1, 0, 0, channel);
	src_buffer->set_voxel(1, 2, 0, 0, channel);

	Ref<zylann::voxel::godot::VoxelBuffer> dst_buffer;
	dst_buffer.instantiate();
	dst_buffer->create(4, 4, 4);
	dst_buffer->fill(2);

	// Paste it out of bounds, only one cell overlaps
	Ref<VoxelTool> vt = dst_buffer->get_voxel_tool();
	vt->paste_masked(Vector3i(3, 2, 2), src_buffer, (1 << VoxelBuffer::CHANNEL_TYPE), channel, 0);

	dst_buffer->get_buffer().check_voxel_metadata_integrity();

	const FlatMapMoveOnly<Vector3i, VoxelMetadata> &vm = dst_buffer->get_buffer().get_voxel_metadata();
	ZN_TEST_ASSERT(vm.size() == 1);

	const Variant dst_m = dst_buffer->get_voxel_metadata(Vector3i(3, 2, 2));
	ZN_TEST_ASSERT(dst_m == Variant(100));

	// for (FlatMapMoveOnly<Vector3i, VoxelMetadata>::ConstIterator it = vm.begin(); it != vm.end(); ++it) {
	// 	ZN_PRINT_VERBOSE(format("Metadata found at {}", it->key));
	// }
}

void test_voxel_buffer_set_channel_bytes() {
	// Set 8-bit non-empty data
	{
		Ref<godot::VoxelBuffer> vb;
		vb.instantiate();
		vb->create(3, 4, 5);
		const godot::VoxelBuffer::ChannelId channel = godot::VoxelBuffer::CHANNEL_TYPE;
		vb->set_channel_depth(channel, godot::VoxelBuffer::DEPTH_8_BIT);

		const uint64_t volume = Vector3iUtil::get_volume_u64(vb->get_size());

		PackedByteArray bytes;
		bytes.resize(volume);
		Span<uint8_t> bytes_s(bytes.ptrw(), bytes.size());
		for (unsigned int i = 0; i < bytes_s.size(); ++i) {
			bytes_s[0] = i;
		}

		vb->set_channel_from_byte_array(channel, bytes);

		{
			Vector3i pos;
			unsigned int i = 0;
			for (pos.z = 0; pos.z < vb->get_size().z; ++pos.z) {
				for (pos.x = 0; pos.x < vb->get_size().x; ++pos.x) {
					for (pos.y = 0; pos.y < vb->get_size().y; ++pos.y) {
						const int v = vb->get_voxel(pos.x, pos.y, pos.z, channel);
						const int expected_v = bytes[i];
						ZN_TEST_ASSERT(v == expected_v);
						++i;
					}
				}
			}
		}
	}
	// Set empty
	// Might error, but should not crash
	{
		Ref<godot::VoxelBuffer> vb;
		vb.instantiate();

		const godot::VoxelBuffer::ChannelId channel = godot::VoxelBuffer::CHANNEL_TYPE;
		vb->set_channel_from_byte_array(channel, PackedByteArray());
	}
}

void test_voxel_buffer_issue769() {
	// indices_to_bitarray was incorrect

	const uint8_t base_values[] = {
		// clang-format off
		0, 1,  2,  3, 
		4, 5,  6,  7, 
		8, 9, 10, 11
		// clang-format on
	};
	const uint8_t pasted_values[] = {
		// clang-format off
		12, 13, 14, 
		15, 16, 17,
		// clang-format on
	};
	const Vector3i pasting_pos(1, 0, 1);
	const std::array<uint8_t, 4> writable_values{ 5, 6, 7, 10 };
	const uint8_t expected_values[] = {
		// clang-format off
		0,  1,  2,  3, 
		4, 12, 13, 14, 
		8,  9, 16, 11
		// clang-format on
	};

	VoxelBuffer base_buffer(VoxelBuffer::ALLOCATOR_DEFAULT);
	VoxelBuffer pasted_buffer(VoxelBuffer::ALLOCATOR_DEFAULT);
	VoxelBuffer expected_buffer(VoxelBuffer::ALLOCATOR_DEFAULT);

	const uint8_t channel_id = VoxelBuffer::CHANNEL_TYPE;

	load_from_array_litteral_xzy(base_buffer, channel_id, base_values, Vector3i(4, 1, 3));
	load_from_array_litteral_xzy(pasted_buffer, channel_id, pasted_values, Vector3i(3, 1, 2));
	load_from_array_litteral_xzy(expected_buffer, channel_id, expected_values, Vector3i(4, 1, 3));

	DynamicBitset bitarray;
	indices_to_bitarray(to_span(writable_values), bitarray);

	// Check the bitarray
	for (const uint8_t v : writable_values) {
		ZN_TEST_ASSERT(v < bitarray.size());
		ZN_TEST_ASSERT(bitarray.get(v));
	}
	for (uint8_t v = 0; v < bitarray.size(); ++v) {
		if (!contains(to_span(writable_values), v)) {
			ZN_TEST_ASSERT(bitarray.get(v) == false);
		}
	}

	paste_src_masked_dst_writable_bitarray(
			to_single_element_span(channel_id),
			pasted_buffer,
			channel_id,
			99,
			base_buffer,
			pasting_pos,
			channel_id,
			bitarray,
			true
	);

#ifdef DEV_ENABLED
	if (!base_buffer.equals(expected_buffer)) {
		print_line("Result:");
		print_channel_as_ascii(base_buffer, channel_id, 1);
		print_line("Expected:");
		print_channel_as_ascii(expected_buffer, channel_id, 1);
	}
#endif
	ZN_TEST_ASSERT(base_buffer.equals(expected_buffer));
}

void test_voxel_buffer_get_channel_bytes() {
	{
		Ref<godot::VoxelBuffer> vb;
		vb.instantiate();

		vb->create(3, 2, 1);
		const godot::VoxelBuffer::ChannelId channel_id = godot::VoxelBuffer::CHANNEL_SDF;
		vb->set_channel_depth(channel_id, godot::VoxelBuffer::DEPTH_16_BIT);
		vb->fill(42, channel_id);
		const Vector3i res = vb->get_size();

		PackedByteArray pba = vb->get_channel_as_byte_array(channel_id);
		const uint64_t expected_len = Vector3iUtil::get_volume_u64(res) * sizeof(uint16_t);
		ZN_TEST_ASSERT(static_cast<uint64_t>(pba.size()) == expected_len);
	}
	{
		// Issue #825
		// `get_channel_as_bytes` was crashing due to missing resizing of the destination buffer.

		Ref<godot::VoxelBuffer> vb;
		vb.instantiate();

		vb->create(3, 2, 1);
		const godot::VoxelBuffer::ChannelId channel_id = godot::VoxelBuffer::CHANNEL_SDF;
		vb->set_channel_depth(channel_id, godot::VoxelBuffer::DEPTH_16_BIT);
		const Vector3i res = vb->get_size();
		int i = 0;
		for (int z = 0; z < res.z; ++z) {
			for (int y = 0; y < res.y; ++y) {
				for (int x = 0; x < res.x; ++x) {
					vb->set_voxel(i, x, y, z, channel_id);
				}
			}
		}

		PackedByteArray pba = vb->get_channel_as_byte_array(channel_id);
		const uint64_t expected_len = Vector3iUtil::get_volume_u64(res) * sizeof(uint16_t);
		ZN_TEST_ASSERT(static_cast<uint64_t>(pba.size()) == expected_len);
	}
}

void test_voxel_buffer_set_voxel_64bit() {
	// Values above 32 bits must survive the `Vector3i` overload of `set_voxel`, and LOD downscaling
	const uint64_t big_value = 0x123456789abcdef0ull;
	const unsigned int channel = VoxelBuffer::CHANNEL_DATA5;

	VoxelBuffer src(VoxelBuffer::ALLOCATOR_DEFAULT);
	src.create(Vector3i(8, 8, 8));
	src.set_channel_depth(channel, VoxelBuffer::DEPTH_64_BIT);
	src.set_voxel(big_value, Vector3i(2, 4, 6), channel);
	ZN_TEST_ASSERT(src.get_voxel(Vector3i(2, 4, 6), channel) == big_value);

	VoxelBuffer dst(VoxelBuffer::ALLOCATOR_DEFAULT);
	dst.create(Vector3i(4, 4, 4));
	dst.set_channel_depth(channel, VoxelBuffer::DEPTH_64_BIT);
	src.downscale_to(dst, Vector3i(), src.get_size(), Vector3i());
	ZN_TEST_ASSERT(dst.get_voxel(Vector3i(1, 2, 3), channel) == big_value);
	ZN_TEST_ASSERT(dst.get_voxel(Vector3i(0, 0, 0), channel) == 0);
}

void test_voxel_buffer_downscale() {
	// Checks the typed downscaling against a per-voxel reference, for every depth, with uniform and
	// non-uniform channels on both sides.
	const Vector3i src_size(10, 12, 14);
	const Vector3i dst_size(7, 8, 9);
	const Vector3i src_min(2, 0, 4);
	const Vector3i src_max(10, 12, 12);
	const Vector3i dst_min(1, 2, 0);

	const VoxelBuffer::Depth depths[] = {
		VoxelBuffer::DEPTH_8_BIT, VoxelBuffer::DEPTH_16_BIT, VoxelBuffer::DEPTH_32_BIT, VoxelBuffer::DEPTH_64_BIT
	};

	for (const VoxelBuffer::Depth depth : depths) {
		const unsigned int channel = VoxelBuffer::CHANNEL_DATA5;
		const uint64_t mask = depth == VoxelBuffer::DEPTH_64_BIT
				? ~uint64_t(0)
				: ((uint64_t(1) << VoxelBuffer::get_depth_bit_count(depth)) - 1);

		for (int src_uniform = 0; src_uniform < 2; ++src_uniform) {
			for (int dst_uniform = 0; dst_uniform < 2; ++dst_uniform) {
				VoxelBuffer src(VoxelBuffer::ALLOCATOR_DEFAULT);
				src.create(src_size);
				src.set_channel_depth(channel, depth);
				if (src_uniform) {
					src.fill(7, channel);
				} else {
					Vector3i pos;
					for (pos.z = 0; pos.z < src_size.z; ++pos.z) {
						for (pos.x = 0; pos.x < src_size.x; ++pos.x) {
							for (pos.y = 0; pos.y < src_size.y; ++pos.y) {
								const uint64_t v = (pos.x * 31 + pos.y * 17 + pos.z * 7 + 1) * 0x0101010101010101ull;
								src.set_voxel(v & mask, pos, channel);
							}
						}
					}
				}

				VoxelBuffer dst(VoxelBuffer::ALLOCATOR_DEFAULT);
				dst.create(dst_size);
				dst.set_channel_depth(channel, depth);
				dst.fill(3, channel);
				if (!dst_uniform) {
					dst.decompress_channel(channel);
				}

				VoxelBuffer expected(VoxelBuffer::ALLOCATOR_DEFAULT);
				expected.create(dst_size);
				expected.set_channel_depth(channel, depth);
				expected.fill(3, channel);

				const Vector3i dst_max = dst_min + ((src_max - src_min) >> 1);
				Vector3i pos;
				for (pos.z = dst_min.z; pos.z < dst_max.z; ++pos.z) {
					for (pos.x = dst_min.x; pos.x < dst_max.x; ++pos.x) {
						for (pos.y = dst_min.y; pos.y < dst_max.y; ++pos.y) {
							const Vector3i src_pos = src_min + ((pos - dst_min) << 1);
							expected.set_voxel(src.get_voxel(src_pos, channel), pos, channel);
						}
					}
				}

				src.downscale_to(dst, src_min, src_max, dst_min);

				for (pos.z = 0; pos.z < dst_size.z; ++pos.z) {
					for (pos.x = 0; pos.x < dst_size.x; ++pos.x) {
						for (pos.y = 0; pos.y < dst_size.y; ++pos.y) {
							ZN_TEST_ASSERT(dst.get_voxel(pos, channel) == expected.get_voxel(pos, channel));
						}
					}
				}
			}
		}
	}
}

void test_voxel_buffer_size_in_bytes_for_large_volume() {
	// 2048^3 voxels does not fit in a 32-bit int
	const size_t size = VoxelBuffer::get_size_in_bytes_for_volume(Vector3i(2048, 2048, 2048), VoxelBuffer::DEPTH_8_BIT);
	ZN_TEST_ASSERT(size == size_t(2048) * 2048 * 2048);
}

void test_voxel_buffer_default_sdf_32bit() {
	// A cleared 32-bit SDF channel must read as far outside, like 8-bit and 16-bit ones
	const VoxelBuffer::Depth depths[] = { VoxelBuffer::DEPTH_8_BIT,
										  VoxelBuffer::DEPTH_16_BIT,
										  VoxelBuffer::DEPTH_32_BIT };
	for (const VoxelBuffer::Depth depth : depths) {
		VoxelBuffer vb(VoxelBuffer::ALLOCATOR_DEFAULT);
		vb.set_channel_depth(VoxelBuffer::CHANNEL_SDF, depth);
		vb.create(Vector3i(4, 4, 4));
		const float sd = vb.get_voxel_f(Vector3i(1, 2, 3), VoxelBuffer::CHANNEL_SDF);
		ZN_TEST_ASSERT(sd > 0.5f);
		if (depth == VoxelBuffer::DEPTH_32_BIT) {
			ZN_TEST_ASSERT(sd == constants::SDF_FAR_OUTSIDE);
		}
	}
}

void test_voxel_buffer_paste_masked_dst_channel_order() {
	// The destination mask must be tested before it gets overwritten, whatever order channels are listed in
	const Vector3i size(4, 1, 1);
	const uint8_t type_channel = VoxelBuffer::CHANNEL_TYPE;
	const uint8_t color_channel = VoxelBuffer::CHANNEL_COLOR;

	VoxelBuffer src(VoxelBuffer::ALLOCATOR_DEFAULT);
	src.create(size);
	src.fill(5, type_channel);
	src.fill(7, color_channel);

	const uint8_t orders[2][2] = { { type_channel, color_channel }, { color_channel, type_channel } };

	for (unsigned int order_index = 0; order_index < 2; ++order_index) {
		VoxelBuffer dst(VoxelBuffer::ALLOCATOR_DEFAULT);
		dst.create(size);
		// Only voxels 1 and 3 are writable (type 0)
		dst.set_voxel(1, Vector3i(0, 0, 0), type_channel);
		dst.set_voxel(0, Vector3i(1, 0, 0), type_channel);
		dst.set_voxel(1, Vector3i(2, 0, 0), type_channel);
		dst.set_voxel(0, Vector3i(3, 0, 0), type_channel);

		paste_src_masked_dst_writable_value(
				Span<const uint8_t>(orders[order_index], 2),
				src,
				type_channel,
				0,
				dst,
				Vector3i(),
				type_channel,
				0,
				false
		);

		for (int x = 0; x < size.x; ++x) {
			const bool writable = (x == 1 || x == 3);
			ZN_TEST_ASSERT(dst.get_voxel(Vector3i(x, 0, 0), type_channel) == (writable ? 5 : 1));
			ZN_TEST_ASSERT(dst.get_voxel(Vector3i(x, 0, 0), color_channel) == (writable ? 7 : 0));
		}
	}
}

void test_voxel_tool_buffer_copy() {
	Ref<godot::VoxelBuffer> gd_buffer;
	gd_buffer.instantiate();
	gd_buffer->create(8, 8, 8);
	VoxelBuffer &vb = gd_buffer->get_buffer();
	vb.fill_f(-1.f, VoxelBuffer::CHANNEL_SDF);
	vb.set_voxel_f(0.5f, Vector3i(2, 3, 4), VoxelBuffer::CHANNEL_SDF);

	// SDF is quantized, so compare against what the source buffer returns rather than the exact values written
	const float matter_sd = vb.get_voxel_f(Vector3i(0, 0, 0), VoxelBuffer::CHANNEL_SDF);
	const float marked_sd = vb.get_voxel_f(Vector3i(2, 3, 4), VoxelBuffer::CHANNEL_SDF);
	ZN_TEST_ASSERT(marked_sd > 0.f && matter_sd < 0.f);

	Ref<VoxelToolBuffer> tool;
	tool = memnew(VoxelToolBuffer(gd_buffer));
	tool->set_channel(VoxelBuffer::CHANNEL_SDF);

	// Copy a box that sticks out of the buffer
	VoxelBuffer dst(VoxelBuffer::ALLOCATOR_DEFAULT);
	dst.create(Vector3i(4, 4, 4));
	tool->copy(Vector3i(1, 2, 3), dst, 1 << VoxelBuffer::CHANNEL_SDF, false);
	ZN_TEST_ASSERT(dst.get_voxel_f(Vector3i(1, 1, 1), VoxelBuffer::CHANNEL_SDF) == marked_sd);
	ZN_TEST_ASSERT(dst.get_voxel_f(Vector3i(0, 0, 0), VoxelBuffer::CHANNEL_SDF) == matter_sd);

	tool->copy(Vector3i(6, 6, 6), dst, 1 << VoxelBuffer::CHANNEL_SDF, false);
	ZN_TEST_ASSERT(dst.get_voxel_f(Vector3i(1, 1, 1), VoxelBuffer::CHANNEL_SDF) == matter_sd);
	// Outside the source buffer: default value (far outside)
	ZN_TEST_ASSERT(dst.get_voxel_f(Vector3i(3, 3, 3), VoxelBuffer::CHANNEL_SDF) > marked_sd);

	// Smoothing used to copy nothing and paste an empty buffer over the area
	tool->smooth_sphere(Vector3(4, 4, 4), 2.f, 1);
	ZN_TEST_ASSERT(vb.get_voxel_f(Vector3i(4, 4, 4), VoxelBuffer::CHANNEL_SDF) < 0.f);
	ZN_TEST_ASSERT(vb.get_voxel_f(Vector3i(5, 4, 4), VoxelBuffer::CHANNEL_SDF) < 0.f);
}

// Masked pastes have fast paths when channel depths match. Checks them against a plain per-voxel reference, with
// uniform and non-uniform buffers, and with the mask on the pasted channel or on another one.
void test_voxel_buffer_paste_masked_matches_reference() {
	const uint8_t type_channel = VoxelBuffer::CHANNEL_TYPE;
	const uint8_t other_channel = VoxelBuffer::CHANNEL_DATA5;
	const uint64_t src_mask_value = 0;
	const uint64_t dst_mask_value = 1;
	const Vector3i src_size(7, 9, 6);
	const Vector3i dst_size(10, 8, 11);
	const Vector3i paste_pos(5, -2, 3);

	RandomPCG rng;
	rng.seed(1234);

	const auto make_buffer = [&rng](Vector3i size, VoxelBuffer::Depth depth, bool uniform) {
		VoxelBuffer *b = ZN_NEW(VoxelBuffer(VoxelBuffer::ALLOCATOR_DEFAULT));
		b->set_channel_depth(type_channel, depth);
		b->set_channel_depth(other_channel, depth);
		b->create(size);
		if (uniform) {
			b->fill(1, type_channel);
			b->fill(0, other_channel);
		} else {
			Vector3i pos;
			for (pos.z = 0; pos.z < size.z; ++pos.z) {
				for (pos.x = 0; pos.x < size.x; ++pos.x) {
					for (pos.y = 0; pos.y < size.y; ++pos.y) {
						b->set_voxel(rng.rand() % 4, pos, type_channel);
						b->set_voxel(rng.rand() % 3, pos, other_channel);
					}
				}
			}
		}
		return b;
	};

	struct Case {
		VoxelBuffer::Depth depth;
		bool src_uniform;
		bool dst_uniform;
		uint8_t mask_channel;
		bool dst_mask;
	};

	StdVector<Case> cases;
	for (const VoxelBuffer::Depth depth : { VoxelBuffer::DEPTH_8_BIT, VoxelBuffer::DEPTH_16_BIT }) {
		for (const bool src_uniform : { false, true }) {
			for (const bool dst_uniform : { false, true }) {
				for (const uint8_t mask_channel : { type_channel, other_channel }) {
					for (const bool dst_mask : { false, true }) {
						cases.push_back(Case{ depth, src_uniform, dst_uniform, mask_channel, dst_mask });
					}
				}
			}
		}
	}

	const uint8_t channels_array[] = { type_channel, other_channel };
	const Span<const uint8_t> channels(channels_array, 2);

	for (const Case &c : cases) {
		VoxelBuffer *src = make_buffer(src_size, c.depth, c.src_uniform);
		VoxelBuffer *dst = make_buffer(dst_size, c.depth, c.dst_uniform);

		VoxelBuffer expected(VoxelBuffer::ALLOCATOR_DEFAULT);
		dst->copy_to(expected, false);

		// Reference: channels in the given order, except the destination mask channel goes last
		StdVector<uint8_t> channel_order;
		for (const uint8_t ch : channels) {
			if (!(c.dst_mask && ch == c.mask_channel)) {
				channel_order.push_back(ch);
			}
		}
		if (c.dst_mask) {
			channel_order.push_back(c.mask_channel);
		}
		for (const uint8_t ch : channel_order) {
			Vector3i pos;
			for (pos.z = 0; pos.z < dst_size.z; ++pos.z) {
				for (pos.x = 0; pos.x < dst_size.x; ++pos.x) {
					for (pos.y = 0; pos.y < dst_size.y; ++pos.y) {
						const Vector3i src_pos = pos - paste_pos;
						if (!Box3i(Vector3i(), src_size).contains(src_pos)) {
							continue;
						}
						if (src->get_voxel(src_pos, c.mask_channel) == src_mask_value) {
							continue;
						}
						if (c.dst_mask && expected.get_voxel(pos, c.mask_channel) != dst_mask_value) {
							continue;
						}
						const uint64_t v = src->get_voxel(src_pos, ch);
						// Like the paste functions, only write changes, so uniform channels stay uniform
						if (expected.get_voxel(pos, ch) != v) {
							expected.set_voxel(v, pos, ch);
						}
					}
				}
			}
		}

		if (c.dst_mask) {
			paste_src_masked_dst_writable_value(
					channels,
					*src,
					c.mask_channel,
					src_mask_value,
					*dst,
					paste_pos,
					c.mask_channel,
					dst_mask_value,
					false
			);
		} else {
			paste_src_masked(channels, *src, c.mask_channel, src_mask_value, *dst, paste_pos, false);
		}

		ZN_TEST_ASSERT(dst->equals(expected));

		ZN_DELETE(src);
		ZN_DELETE(dst);
	}
}

// Times masked pastes of a tree-like structure into terrain blocks, which is how blocky games place structures.
void bench_voxel_buffer_paste_masked() {
	const VoxelBuffer::ChannelId channel = VoxelBuffer::CHANNEL_TYPE;
	const uint8_t channel_u8 = channel;
	const uint64_t air = 0;
	const uint64_t leaves = 3;

	// 16x24x16 structure: a trunk and a ball of leaves, the rest is air (about 80% of it)
	VoxelBuffer src(VoxelBuffer::ALLOCATOR_DEFAULT);
	src.create(Vector3i(16, 24, 16));
	{
		Vector3i pos;
		for (pos.z = 0; pos.z < src.get_size().z; ++pos.z) {
			for (pos.x = 0; pos.x < src.get_size().x; ++pos.x) {
				for (pos.y = 0; pos.y < src.get_size().y; ++pos.y) {
					uint64_t v = air;
					if (pos.x == 8 && pos.z == 8 && pos.y < 18) {
						v = 2;
					} else if (Vector3(pos).distance_to(Vector3(8, 16, 8)) < 7.f) {
						v = leaves;
					}
					src.set_voxel(v, pos, channel);
				}
			}
		}
	}

	// Destination: a 32^3 block with ground in the lower half
	VoxelBuffer dst_template(VoxelBuffer::ALLOCATOR_DEFAULT);
	dst_template.create(Vector3iUtil::create(32));
	dst_template.fill_area(1, Vector3i(), Vector3i(32, 12, 32), channel);

	DynamicBitset writable;
	writable.resize_no_init(8);
	writable.fill(false);
	writable.set(air, true);
	writable.set(leaves, true);

	struct Case {
		const char *name;
		int mode;
		bool uniform_dst;
	};
	const Case cases[] = {
		{ "src_masked", 0, false },
		{ "src_masked_dst_writable_value", 1, false },
		{ "src_masked_dst_writable_bitarray", 2, false },
		{ "src_masked into uniform air block", 0, true },
	};

	const unsigned int iterations = 2000;
	const Vector3i paste_pos(8, 10, 8);

	for (const Case &c : cases) {
		VoxelBuffer dst(VoxelBuffer::ALLOCATOR_DEFAULT);
		uint64_t total_usec = 0;
		for (unsigned int i = 0; i < iterations; ++i) {
			if (c.uniform_dst) {
				dst.create(Vector3iUtil::create(32));
			} else {
				dst_template.copy_to(dst, false);
			}
			const uint64_t t0 = Time::get_singleton()->get_ticks_usec();
			switch (c.mode) {
				case 0:
					paste_src_masked(to_single_element_span(channel_u8), src, channel, air, dst, paste_pos, false);
					break;
				case 1:
					paste_src_masked_dst_writable_value(
							to_single_element_span(channel_u8), src, channel, air, dst, paste_pos, channel, air, false
					);
					break;
				case 2:
					paste_src_masked_dst_writable_bitarray(
							to_single_element_span(channel_u8),
							src,
							channel,
							air,
							dst,
							paste_pos,
							channel,
							writable,
							false
					);
					break;
			}
			total_usec += Time::get_singleton()->get_ticks_usec() - t0;
		}
		print_line(
				format("bench_voxel_buffer_paste_masked {}: {} ns per paste of 16x24x16",
					   c.name,
					   total_usec * 1000 / iterations)
		);
	}
}

} // namespace zylann::voxel::tests
