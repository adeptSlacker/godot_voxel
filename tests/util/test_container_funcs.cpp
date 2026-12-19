#include "test_container_funcs.h"
#include "../../util/containers/container_funcs.h"
#include "../../util/containers/small_vector.h"
#include "../../util/containers/std_vector.h"
#include "../../util/testing/test_macros.h"

namespace zylann::tests {

void test_unordered_remove_if() {
	struct L {
		static unsigned int count(const StdVector<int> &vec, int v) {
			unsigned int n = 0;
			for (size_t i = 0; i < vec.size(); ++i) {
				if (vec[i] == v) {
					++n;
				}
			}
			return n;
		}
	};
	// Remove one at beginning
	{
		StdVector<int> vec;
		vec.push_back(0);
		vec.push_back(1);
		vec.push_back(2);
		vec.push_back(3);

		unordered_remove_if(vec, [](int v) { return v == 0; });

		ZN_TEST_ASSERT(vec.size() == 3);
		ZN_TEST_ASSERT(
				L::count(vec, 0) == 0 && L::count(vec, 1) == 1 && L::count(vec, 2) == 1 && L::count(vec, 3) == 1
		);
	}
	// Remove one in middle
	{
		StdVector<int> vec;
		vec.push_back(0);
		vec.push_back(1);
		vec.push_back(2);
		vec.push_back(3);

		unordered_remove_if(vec, [](int v) { return v == 2; });

		ZN_TEST_ASSERT(vec.size() == 3);
		ZN_TEST_ASSERT(
				L::count(vec, 0) == 1 && L::count(vec, 1) == 1 && L::count(vec, 2) == 0 && L::count(vec, 3) == 1
		);
	}
	// Remove one at end
	{
		StdVector<int> vec;
		vec.push_back(0);
		vec.push_back(1);
		vec.push_back(2);
		vec.push_back(3);

		unordered_remove_if(vec, [](int v) { return v == 3; });

		ZN_TEST_ASSERT(vec.size() == 3);
		ZN_TEST_ASSERT(
				L::count(vec, 0) == 1 && L::count(vec, 1) == 1 && L::count(vec, 2) == 1 && L::count(vec, 3) == 0
		);
	}
	// Remove multiple
	{
		StdVector<int> vec;
		vec.push_back(0);
		vec.push_back(1);
		vec.push_back(2);
		vec.push_back(3);

		unordered_remove_if(vec, [](int v) { return v == 1 || v == 2; });

		ZN_TEST_ASSERT(vec.size() == 2);
		ZN_TEST_ASSERT(
				L::count(vec, 0) == 1 && L::count(vec, 1) == 0 && L::count(vec, 2) == 0 && L::count(vec, 3) == 1
		);
	}
	// Remove last
	{
		StdVector<int> vec;
		vec.push_back(0);

		unordered_remove_if(vec, [](int v) { return v == 0; });

		ZN_TEST_ASSERT(vec.size() == 0);
	}
}

void test_small_vector_resize_destroys_tail() {
	struct Counted {
		static int &live() {
			static int s_live = 0;
			return s_live;
		}
		int id = 0;
		Counted() {
			++live();
		}
		Counted(const Counted &other) : id(other.id) {
			++live();
		}
		~Counted() {
			// Destroying an element that was never constructed would also show up as a negative count
			--live();
			id = -1;
		}
	};

	Counted::live() = 0;
	{
		SmallVector<Counted, 8> vec;
		vec.resize(5);
		ZN_TEST_ASSERT(Counted::live() == 5);
		for (unsigned int i = 0; i < vec.size(); ++i) {
			vec[i].id = i;
		}
		vec.resize(2);
		ZN_TEST_ASSERT(Counted::live() == 2);
		ZN_TEST_ASSERT(vec[0].id == 0 && vec[1].id == 1);

		Counted proto;
		proto.id = 42;
		vec.resize(4, proto);
		ZN_TEST_ASSERT(Counted::live() == 5);
		vec.resize(1, proto);
		ZN_TEST_ASSERT(Counted::live() == 2);
		ZN_TEST_ASSERT(vec[0].id == 0);
	}
	ZN_TEST_ASSERT(Counted::live() == 0);
}

} // namespace zylann::tests
