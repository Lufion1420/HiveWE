#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>

import std;
import Camera;
import EditorSkin;
import MathOperations;
import MDX;
import ModelCatalog;
import ModelFolder;
import SkeletalModelInstance;
import Utilities;
import <glm/glm.hpp>;
import <glm/gtc/matrix_transform.hpp>;
import <glm/gtc/quaternion.hpp>;

namespace fs = std::filesystem;

// Asana "Storm VFX R2: billboards to the editor camera, large skeletons". The rules are WarMash's (SkeletalNode, MdxComplexInstance,
// SetupGeosets), re-implemented in SkeletalModelInstance and EditorSkin; the expected values below are worked out by hand.

namespace {
	/// Counts global operator new calls on this thread while `counting` is set (the "no allocation per update" check).
	thread_local bool counting = false;
	thread_local std::size_t allocations = 0;
}

void* operator new(const std::size_t size) {
	if (counting) {
		++allocations;
	}
	if (void* memory = std::malloc(size == 0 ? 1 : size)) {
		return memory;
	}
	throw std::bad_alloc();
}

void operator delete(void* memory) noexcept {
	std::free(memory);
}

void operator delete(void* memory, std::size_t) noexcept {
	std::free(memory);
}

namespace {
	constexpr float tolerance = 1e-4f;

	struct NodeSpec {
		int id;
		int parent;
		int flags = 0x100;
		glm::vec3 translation = glm::vec3(0.f);
		std::optional<glm::quat> rotation;
	};

	std::shared_ptr<mdx::MDX> make_model(const std::vector<NodeSpec>& specs) {
		auto model = std::make_shared<mdx::MDX>();
		model->sequences.push_back({ "Stand", 0, 1000, 0.f, 0, 0.f, 0, {} });
		for (const NodeSpec& spec : specs) {
			auto& bone = model->bones.emplace_back();
			bone.node.name = std::format("n{}", spec.id);
			bone.node.id = spec.id;
			bone.node.parent_id = spec.parent;
			bone.node.flags = spec.flags;
			if (spec.translation != glm::vec3(0.f)) {
				bone.node.KGTR.id = model->unique_tracks++;
				bone.node.KGTR.tracks.push_back({ 0, spec.translation, spec.translation, spec.translation });
			}
			if (spec.rotation) {
				bone.node.KGRT.id = model->unique_tracks++;
				bone.node.KGRT.tracks.push_back({ 0, *spec.rotation, *spec.rotation, *spec.rotation });
			}
		}
		model->pivots.resize(specs.size(), glm::vec3(0.f));
		return model;
	}

	/// The view of the Model Editor's orbit camera (ModelEditorCamera::update) at yaw and pitch in degrees.
	glm::mat4 orbit_view(const float yaw, const float pitch) {
		const float h = glm::radians(yaw);
		const float v = glm::radians(pitch);
		const glm::vec3 direction = glm::normalize(glm::vec3(std::cos(v) * std::sin(h), std::cos(v) * std::cos(h), std::sin(v)));
		return glm::lookAt(-direction * 20.f, glm::vec3(0.f), glm::vec3(0.f, 0.f, 1.f));
	}

	glm::vec3 orbit_direction(const float yaw, const float pitch) {
		const float h = glm::radians(yaw);
		const float v = glm::radians(pitch);
		return glm::normalize(glm::vec3(std::cos(v) * std::sin(h), std::cos(v) * std::cos(h), std::sin(v)));
	}

	/// The drawn rotation and scale of node `index`: instance matrix times world matrix.
	glm::mat3 drawn(const SkeletalModelInstance& skeleton, const std::size_t index) {
		return glm::mat3(skeleton.matrix) * glm::mat3(skeleton.world_matrices[index]);
	}

	void check_near(const glm::vec3& got, const glm::vec3& wanted) {
		CAPTURE(got.x);
		CAPTURE(got.y);
		CAPTURE(got.z);
		CAPTURE(wanted.x);
		CAPTURE(wanted.y);
		CAPTURE(wanted.z);
		CHECK(glm::length(got - wanted) < tolerance);
	}

	void pose(SkeletalModelInstance& skeleton, const glm::quat& instance = glm::quat(1.f, 0.f, 0.f, 0.f)) {
		skeleton.update_location(glm::vec3(0.f), instance, glm::vec3(1.f));
		skeleton.update(0.0, false, false);
	}

	/// Sets the global map camera for a test and puts it back afterwards.
	struct MapCamera {
		glm::mat4 saved = camera.view_inverse;
		explicit MapCamera(const glm::mat4& view) {
			camera.view_inverse = glm::inverse(view);
		}
		~MapCamera() {
			camera.view_inverse = saved;
		}
	};

	mdx::MDX minimal_model() {
		auto parsed = mdx::MDX::from_mdl(read_text_file(fs::path(MDL_FIXTURES_DIR) / "minimal_v800.mdl"));
		REQUIRE(parsed.has_value());
		return std::move(parsed.value());
	}

	const glm::quat quarter_turn_x = glm::angleAxis(glm::half_pi<float>(), glm::vec3(1.f, 0.f, 0.f));
}

TEST_CASE("billboard: the camera basis of a view and of a look direction agree") {
	for (const auto [yaw, pitch] : { std::pair { -90.f, -56.f }, std::pair { 0.f, -20.f } }) {
		const glm::mat3 from_view = camera_basis_from_view(orbit_view(yaw, pitch));
		const glm::mat3 from_direction = camera_basis_from_direction(orbit_direction(yaw, pitch));
		for (int column = 0; column < 3; ++column) {
			check_near(from_view[column], from_direction[column]);
		}
		check_near(from_view[2], -orbit_direction(yaw, pitch)); // back: toward the eye
	}
}

TEST_CASE("billboard: a full billboard turns +X to the camera, +Y right and +Z up, at two cameras") {
	const auto model = make_model({ { 0, -1, 0x108 } });
	for (const auto [yaw, pitch] : { std::pair { -90.f, -56.f }, std::pair { 0.f, -20.f } }) {
		CAPTURE(yaw);
		SkeletalModelInstance skeleton(model);
		skeleton.camera_basis = camera_basis_from_view(orbit_view(yaw, pitch));
		pose(skeleton);
		const glm::mat3 basis = *skeleton.camera_basis;
		const glm::mat3 world = drawn(skeleton, 0);
		check_near(world[0], basis[2]);
		check_near(world[1], basis[0]);
		check_near(world[2], basis[1]);
		REQUIRE(skeleton.billboard_facing(0).has_value());
		CHECK(*skeleton.billboard_facing(0) > 0.9999f);
	}
}

TEST_CASE("billboard: the local rotation of a full billboard applies in its camera frame") {
	const auto model = make_model({ { 0, -1, 0x108, glm::vec3(0.f), quarter_turn_x } });
	SkeletalModelInstance skeleton(model);
	skeleton.camera_basis = camera_basis_from_view(orbit_view(0.f, -20.f));
	pose(skeleton);
	const glm::mat3 facing(glm::vec3(0.f, 0.f, 1.f), glm::vec3(1.f, 0.f, 0.f), glm::vec3(0.f, 1.f, 0.f));
	const glm::mat3 wanted = *skeleton.camera_basis * facing * glm::mat3_cast(quarter_turn_x);
	const glm::mat3 world = drawn(skeleton, 0);
	for (int column = 0; column < 3; ++column) {
		check_near(world[column], wanted[column]);
	}
	// +X is not turned by a rotation about X: still toward the camera.
	CHECK(*skeleton.billboard_facing(0) > 0.9999f);
}

TEST_CASE("billboard: a billboard under a rotating parent and a rotated instance faces the camera as a root does") {
	const glm::quat parent_turn = glm::angleAxis(glm::radians(45.f), glm::normalize(glm::vec3(0.f, 1.f, 1.f)));
	const auto model = make_model({ { 0, -1, 0x100, glm::vec3(0.f, 0.f, 5.f), parent_turn }, { 1, 0, 0x108 } });
	const glm::quat instance = glm::angleAxis(glm::radians(30.f), glm::vec3(0.f, 0.f, 1.f));
	SkeletalModelInstance skeleton(model);
	skeleton.camera_basis = camera_basis_from_view(orbit_view(-90.f, -56.f));
	pose(skeleton, instance);
	const glm::mat3 basis = *skeleton.camera_basis;
	const glm::mat3 world = drawn(skeleton, 1);
	check_near(world[0], basis[2]);
	check_near(world[1], basis[0]);
	check_near(world[2], basis[1]);
}

TEST_CASE("billboard: children of a billboarded helper turn with it after one update (Pein BlackBurst layout)") {
	// Plain bones 0 and 1 hang below the billboarded helper 2 (child ids below the parent id).
	const auto model = make_model({ { 0, 2, 0x100, glm::vec3(1.f, 0.f, 0.f) }, { 1, 2, 0x100, glm::vec3(0.f, 1.f, 0.f) }, { 2, -1, 0x8 } });
	SkeletalModelInstance once(model);
	once.camera_basis = camera_basis_from_view(orbit_view(0.f, -20.f));
	pose(once);
	const glm::mat3 basis = *once.camera_basis;
	// The child's offset (1, 0, 0) is turned by the billboard: +X goes to the back axis.
	check_near(glm::vec3(once.world_matrices[0][3]), basis[2]);
	check_near(glm::vec3(once.world_matrices[1][3]), basis[0]);
	check_near(drawn(once, 0)[0], basis[2]);

	SkeletalModelInstance settled(model);
	settled.camera_basis = once.camera_basis;
	settled.update_location(glm::vec3(0.f), glm::quat(1.f, 0.f, 0.f, 0.f), glm::vec3(1.f));
	for (int i = 0; i < 3; ++i) {
		settled.update(0.0, false, false);
	}
	for (std::size_t node = 0; node < 3; ++node) {
		for (int column = 0; column < 4; ++column) {
			check_near(glm::vec3(once.world_matrices[node][column]), glm::vec3(settled.world_matrices[node][column]));
		}
	}
}

TEST_CASE("billboard: a child whose parent has a higher id is posed after one update") {
	const auto model = make_model({ { 0, 2, 0x100, { 1.f, 0.f, 0.f } }, { 1, 2 }, { 2, -1, 0x100, { 0.f, 0.f, 10.f } } });
	SkeletalModelInstance once(model);
	pose(once);
	const glm::vec3 child = glm::vec3(once.world_matrices[0][3]);
	CHECK(child.x == doctest::Approx(1.f));
	CHECK(child.z == doctest::Approx(10.f));
}

TEST_CASE("billboard: lock axes turn about their own axis toward the camera, and the first set flag wins") {
	for (const auto [yaw, pitch] : { std::pair { -90.f, -56.f }, std::pair { 30.f, -20.f } }) {
		CAPTURE(yaw);
		const glm::mat3 basis = camera_basis_from_view(orbit_view(yaw, pitch));
		const glm::vec3 back = basis[2];
		// Lock Z (M006's view_lockZ bone, flags 0x140): Z stays up, X points at the camera seen from above.
		{
			SkeletalModelInstance skeleton(make_model({ { 0, -1, 0x140 } }));
			skeleton.camera_basis = basis;
			pose(skeleton);
			const glm::mat3 world = drawn(skeleton, 0);
			check_near(world[2], glm::vec3(0.f, 0.f, 1.f));
			check_near(world[0], glm::normalize(glm::vec3(back.x, back.y, 0.f)));
			CHECK(*skeleton.billboard_facing(0) > 0.9999f);
		}
		// Lock Y: Y stays, X points at the camera in the XZ plane.
		{
			SkeletalModelInstance skeleton(make_model({ { 0, -1, 0x120 } }));
			skeleton.camera_basis = basis;
			pose(skeleton);
			const glm::mat3 world = drawn(skeleton, 0);
			check_near(world[1], glm::vec3(0.f, 1.f, 0.f));
			check_near(world[0], glm::normalize(glm::vec3(back.x, 0.f, back.z)));
			CHECK(*skeleton.billboard_facing(0) > 0.9999f);
		}
		// Lock X: X stays, Y points at the camera in the YZ plane, and the node is mirrored along its own Z (WarMash's -Z scale).
		{
			SkeletalModelInstance skeleton(make_model({ { 0, -1, 0x110 } }));
			skeleton.camera_basis = basis;
			pose(skeleton);
			const glm::mat3 world = drawn(skeleton, 0);
			check_near(world[0], glm::vec3(1.f, 0.f, 0.f));
			check_near(world[1], glm::normalize(glm::vec3(0.f, back.y, back.z)));
			CHECK(glm::dot(world[2], glm::cross(world[0], world[1])) < -0.999f);
			CHECK(*skeleton.billboard_facing(0) > 0.9999f);
		}
	}
	CHECK(billboard_mode(0x8 | 0x10 | 0x20 | 0x40) == BillboardMode::full);
	CHECK(billboard_mode(0x10 | 0x20 | 0x40) == BillboardMode::lock_x);
	CHECK(billboard_mode(0x20 | 0x40) == BillboardMode::lock_y);
	CHECK(billboard_mode(0x40) == BillboardMode::lock_z);
	CHECK(billboard_mode(0x100 | 0x80 | 0x7) == BillboardMode::none);
}

TEST_CASE("billboard: the mirror of a lock X node keeps its pivot in place") {
	const glm::vec3 pivot(1.f, 2.f, 3.f);
	glm::mat4 local;
	from_rotation_translation_scale_origin(glm::angleAxis(0.7f, glm::vec3(1.f, 0.f, 0.f)), glm::vec3(0.f), glm::vec3(1.f), local, pivot);
	glm::mat4 mirrored = local;
	mirror_own_z(mirrored, pivot);
	const glm::mat4 wanted = local * glm::translate(glm::mat4(1.f), pivot) * glm::scale(glm::mat4(1.f), glm::vec3(1.f, 1.f, -1.f))
		* glm::translate(glm::mat4(1.f), -pivot);
	for (int column = 0; column < 4; ++column) {
		check_near(glm::vec3(mirrored[column]), glm::vec3(wanted[column]));
	}
}

// Instances without a camera basis (map units, items and doodads, brush previews) follow WarMash's rules with the map camera.
TEST_CASE("billboard: a placed instance without a camera basis faces the map camera under WarMash's rules") {
	const glm::quat parent_turn = glm::angleAxis(glm::radians(45.f), glm::normalize(glm::vec3(1.f, 0.f, 1.f)));
	const glm::quat local_turn = glm::angleAxis(glm::radians(40.f), glm::vec3(0.f, 0.f, 1.f));
	// Node 1: a full billboard with a local rotation under a rotating parent. Nodes 2 to 4: lock X, Y, Z.
	const auto model = make_model({
		{ 0, -1, 0x100, glm::vec3(0.f, 0.f, 4.f), parent_turn },
		{ 1, 0, 0x108, glm::vec3(1.f, 0.f, 0.f), local_turn },
		{ 2, -1, 0x110 },
		{ 3, -1, 0x120 },
		{ 4, 0, 0x140 },
	});
	const glm::quat object_turn = glm::angleAxis(glm::radians(20.f), glm::vec3(0.f, 0.f, 1.f));
	SkeletalModelInstance skeleton(model);
	for (const auto [yaw, pitch] : { std::pair { 30.f, -40.f }, std::pair { -120.f, -56.f } }) {
		CAPTURE(yaw);
		const MapCamera map_camera(orbit_view(yaw, pitch));
		skeleton.update_map_location(glm::vec3(3.f, 4.f, 1.f), object_turn, glm::vec3(SkeletalModelInstance::map_units_per_model_unit));
		skeleton.update(0.0, false, false);
		REQUIRE(!skeleton.camera_basis);
		for (std::size_t node = 1; node < 5; ++node) {
			CAPTURE(node);
			const auto facing = skeleton.billboard_facing(node);
			REQUIRE(facing.has_value());
			CHECK(*facing > 0.999f);
		}
		// The local rotation applies in the camera frame: model +X to the back axis, +Y to right, +Z to up, then the local turn.
		const glm::mat3 frame(glm::vec3(0.f, 0.f, 1.f), glm::vec3(1.f, 0.f, 0.f), glm::vec3(0.f, 1.f, 0.f));
		const glm::mat3 wanted = glm::mat3(camera.view_inverse) * frame * glm::mat3_cast(local_turn);
		const glm::mat3 full = drawn(skeleton, 1);
		for (int column = 0; column < 3; ++column) {
			check_near(glm::normalize(full[column]), wanted[column]);
		}
	}
}

TEST_CASE("billboard: a model without billboard flags poses as plain translation, rotation and scale, parents first") {
	const MapCamera map_camera(orbit_view(30.f, -40.f));
	const glm::quat turn = glm::angleAxis(glm::radians(50.f), glm::normalize(glm::vec3(1.f, 2.f, 3.f)));
	const glm::vec3 scaling(2.f, 0.5f, 1.5f);
	// Node 0 hangs below node 1, so the order matters.
	const auto model = make_model({ { 0, 1, 0x100, glm::vec3(1.f, 0.f, 0.f), quarter_turn_x }, { 1, -1, 0x100, glm::vec3(0.f, 5.f, 0.f), turn } });
	model->bones[1].node.KGSC.id = model->unique_tracks++;
	model->bones[1].node.KGSC.tracks.push_back({ 0, scaling, scaling, scaling });
	model->pivots = { glm::vec3(1.f, 2.f, 3.f), glm::vec3(-2.f, 0.f, 1.f) };

	glm::mat4 child;
	glm::mat4 parent;
	from_rotation_translation_scale_origin(quarter_turn_x, glm::vec3(1.f, 0.f, 0.f), glm::vec3(1.f), child, model->pivots[0]);
	from_rotation_translation_scale_origin(turn, glm::vec3(0.f, 5.f, 0.f), scaling, parent, model->pivots[1]);
	const std::array<glm::mat4, 2> wanted = { parent * child, parent };

	for (const bool with_basis : { false, true }) {
		CAPTURE(with_basis);
		SkeletalModelInstance skeleton(model);
		if (with_basis) {
			skeleton.camera_basis = camera_basis_from_view(orbit_view(0.f, -20.f));
		}
		pose(skeleton, glm::angleAxis(glm::radians(20.f), glm::vec3(0.f, 0.f, 1.f)));
		for (std::size_t node = 0; node < wanted.size(); ++node) {
			CAPTURE(node);
			for (int column = 0; column < 4; ++column) {
				check_near(glm::vec3(skeleton.world_matrices[node][column]), glm::vec3(wanted[node][column]));
			}
		}
	}
}

TEST_CASE("billboard: updating the nodes allocates nothing, with and without a camera basis") {
	const auto model = make_model({ { 0, 2, 0x108 }, { 1, 0, 0x110 }, { 2, -1, 0x140 } });
	SkeletalModelInstance skeleton(model);
	pose(skeleton);

	// First: the counter sees an allocation at all.
	allocations = 0;
	counting = true;
	auto probe = std::make_unique<std::vector<int>>(1000);
	counting = false;
	REQUIRE(allocations >= 1);
	probe.reset();
	for (const bool with_basis : { false, true }) {
		CAPTURE(with_basis);
		if (with_basis) {
			skeleton.camera_basis = camera_basis_from_view(orbit_view(0.f, -20.f));
		}
		allocations = 0;
		counting = true;
		for (int i = 0; i < 10; ++i) {
			skeleton.update_nodes();
		}
		counting = false;
		CHECK(allocations == 0);
	}
}

TEST_CASE("billboard: parent cycles and self-parents terminate in the skeleton and are refused by render_problem") {
	// Self-parent (node 0), a 2-node cycle (1 <-> 2), a parent past the nodes (3), a normal child of the cycle (4).
	const auto model = make_model({ { 0, 0 }, { 1, 2 }, { 2, 1 }, { 3, 99 }, { 4, 1, 0x108 } });
	SkeletalModelInstance skeleton(model);
	std::vector<std::uint32_t> order = skeleton.update_order;
	std::ranges::sort(order);
	CHECK(order == std::vector<std::uint32_t> { 0, 1, 2, 3, 4 });
	CHECK(skeleton.parents == std::vector<std::int32_t> { -1, 2, 1, -1, 1 });
	skeleton.camera_basis = camera_basis_from_view(orbit_view(0.f, -20.f));
	for (int i = 0; i < 5; ++i) {
		pose(skeleton);
	}
	skeleton.camera_basis.reset();
	pose(skeleton);
	// Roots 0 and 2 (its parent 5 is past the list), then breadth first: 1 under 0, 3 under 2, 4 under 1.
	CHECK(parent_first_order({ -1, 0, 5, 2, 1 }) == std::vector<std::uint32_t> { 0, 2, 1, 3, 4 });

	const mdx::MDX good = minimal_model();
	REQUIRE(!good.render_problem());
	mdx::MDX self = good;
	self.help_bones[0].parent_id = self.help_bones[0].id;
	CHECK(self.render_problem().has_value());
	mdx::MDX loop = good;
	loop.bones[0].node.parent_id = loop.help_bones[0].id; // the helper's parent is bone 0
	CHECK(loop.render_problem().has_value());
	MESSAGE(loop.render_problem().value_or("none"));
}

TEST_CASE("billboard: a node id past the slots is skipped by the skeleton, not written past them") {
	const auto model = make_model({ { 0, -1 }, { 7, 0 } });
	SkeletalModelInstance skeleton(model);
	REQUIRE(skeleton.render_nodes.size() == 2);
	CHECK(skeleton.render_nodes[1].node == nullptr);
	pose(skeleton);
	CHECK(model->render_problem().has_value());
}

TEST_CASE("billboard: SD matrix groups keep up to 8 nodes with repeats, HD skin keeps its indices and weights") {
	mdx::Geoset sd;
	sd.vertices.assign(3, glm::vec3(0.f));
	sd.matrix_groups = { 8, 9, 1 };
	sd.matrix_indices = { 1, 2, 2, 3, 3, 3, 4, 500, /* group 1 */ 0, 1, 2, 3, 4, 5, 6, 7, 999, /* group 2 */ 6 };
	sd.vertex_groups = { 0, 1, 2 };
	const auto packed = editor_skin::pack(sd, 501);
	REQUIRE(packed.size() == 3);
	CHECK(packed[0].indices == std::array<std::uint16_t, 8> { 1, 2, 2, 3, 3, 3, 4, 500 });
	CHECK(packed[0].weights == std::array<std::uint8_t, 8> { 1, 1, 1, 1, 1, 1, 1, 1 });
	CHECK(packed[1].indices == std::array<std::uint16_t, 8> { 0, 1, 2, 3, 4, 5, 6, 7 }); // the 9th node (999) is not used
	CHECK(packed[2].indices == std::array<std::uint16_t, 8> { 6, 0, 0, 0, 0, 0, 0, 0 });
	CHECK(packed[2].weights == std::array<std::uint8_t, 8> { 1, 0, 0, 0, 0, 0, 0, 0 });

	mdx::Geoset hd;
	hd.vertices.assign(1, glm::vec3(0.f));
	hd.skin = { 300, 2, 0, 0, 200, 55, 0, 0 };
	const auto hd_packed = editor_skin::pack(hd, 301);
	CHECK(hd_packed[0].indices == std::array<std::uint16_t, 8> { 300, 2, 0, 0, 0, 0, 0, 0 });
	CHECK(hd_packed[0].weights == std::array<std::uint8_t, 8> { 200, 55, 0, 0, 0, 0, 0, 0 });

	// A geoset without vertex groups follows node 0.
	mdx::Geoset loose;
	loose.vertices.assign(2, glm::vec3(0.f));
	CHECK(editor_skin::pack(loose, 1)[1].weights[0] == 1);
}

TEST_CASE("billboard: skinning that would read past the bone buffer is refused by the mesh rules and by render_problem") {
	mdx::Geoset sd;
	sd.vertices.assign(1, glm::vec3(0.f));
	sd.matrix_groups = { 2 };
	sd.matrix_indices = { 0, 4 };
	sd.vertex_groups = { 0 };
	CHECK(!editor_skin::geoset_problem(sd, 5));
	CHECK_THROWS_AS(editor_skin::pack(sd, 4), std::runtime_error); // index 4 is the node count
	mdx::Geoset hd;
	hd.vertices.assign(1, glm::vec3(0.f));
	hd.skin = { 3, 0, 0, 0, 256, 0, 0, 0 };
	CHECK_THROWS_AS(editor_skin::pack(hd, 4), std::runtime_error); // weight above 255
	hd.skin[4] = 255;
	CHECK_THROWS_AS(editor_skin::pack(hd, 3), std::runtime_error); // index 3 of 3 nodes
	hd.skin.pop_back();
	CHECK_THROWS_AS(editor_skin::pack(hd, 4), std::runtime_error); // not 8 entries per vertex
	CHECK_THROWS_AS(editor_skin::pack(sd, 65537), std::runtime_error); // more nodes than u16 indices name
	mdx::Geoset groups = sd;
	groups.matrix_groups = { 3 };
	CHECK_THROWS_AS(editor_skin::pack(groups, 5), std::runtime_error); // groups past MATS
	groups.matrix_groups = { 0, 2 };
	CHECK_THROWS_AS(editor_skin::pack(groups, 5), std::runtime_error); // an empty group
	groups.matrix_groups = { 2 };
	groups.vertex_groups = { 1 };
	CHECK_THROWS_AS(editor_skin::pack(groups, 5), std::runtime_error); // GNDX past MTGC
	groups.vertex_groups.clear();
	groups.vertices.assign(2, glm::vec3(0.f));
	groups.vertex_groups = { 0 };
	CHECK_THROWS_AS(editor_skin::pack(groups, 5), std::runtime_error); // fewer vertex groups than vertices

	// The same refusals through render_problem (the minimal fixture has 12 nodes).
	const mdx::MDX good = minimal_model();
	{
		mdx::MDX damaged = good;
		damaged.geosets[0].matrix_indices[0] = 12;
		CHECK(damaged.render_problem().has_value());
	}
	{
		mdx::MDX damaged = good;
		auto& geoset = damaged.geosets[0];
		geoset.vertex_groups.clear();
		geoset.skin.clear();
		for (std::size_t v = 0; v < geoset.vertices.size(); ++v) {
			for (const std::uint16_t entry : { 11, 0, 0, 0, 255, 0, 0, 0 }) {
				geoset.skin.push_back(entry);
			}
		}
		CHECK(!damaged.render_problem());
		geoset.skin[0] = 12;
		CHECK(damaged.render_problem().has_value());
		geoset.skin[0] = 11;
		geoset.skin[4] = 256;
		CHECK(damaged.render_problem().has_value());
	}
	{
		mdx::MDX damaged = good;
		for (int i = 0; i < 65525; ++i) {
			mdx::Node helper;
			helper.id = 12 + i;
			helper.parent_id = -1;
			helper.flags = 0;
			damaged.help_bones.push_back(helper);
		}
		damaged.pivots.resize(65537, glm::vec3(0.f));
		CHECK(damaged.render_problem().has_value());
		damaged.help_bones.pop_back();
		damaged.pivots.pop_back();
		CHECK(!damaged.render_problem());
	}
}

TEST_CASE("billboard: HD skin indices above 255 that name a node are drawn") {
	mdx::MDX model = minimal_model();
	for (int i = 0; i < 300; ++i) {
		mdx::Node helper;
		helper.name = std::format("extra{}", i);
		helper.id = 12 + i;
		helper.parent_id = -1;
		helper.flags = 0;
		model.help_bones.push_back(helper);
	}
	model.pivots.resize(312, glm::vec3(0.f));
	mdx::Geoset& geoset = model.geosets[0];
	geoset.vertex_groups.clear();
	geoset.matrix_groups.clear();
	geoset.matrix_indices.clear();
	geoset.skin.clear();
	for (std::size_t v = 0; v < geoset.vertices.size(); ++v) {
		for (const std::uint16_t entry : { 300, 0, 0, 0, 255, 0, 0, 0 }) {
			geoset.skin.push_back(entry);
		}
	}
	CHECK(!model.render_problem());
	CHECK_NOTHROW((void)editor_skin::pack(geoset, skeleton_node_count(model)));
	geoset.skin[0] = 312; // past the nodes
	CHECK(model.render_problem().has_value());
}

// Optional sweep: set HIVEWE_STORM_VFX_DIR to the Storm_VFX folder (read only; _ folders are left out, as the browser does). Every
// model loads, passes render_problem, packs its skin, and every camera-facing node faces the camera at both test cameras.
TEST_CASE("billboard: every Storm VFX model in HIVEWE_STORM_VFX_DIR is skinned and faces the camera") {
#pragma warning(suppress : 4996) // getenv: read once on a single-threaded test.
	const char* root = std::getenv("HIVEWE_STORM_VFX_DIR");
	if (!root || !*root) {
		return;
	}
	const ModelFolderScan scan = scan_model_folder(fs::path(root));
	std::size_t checked = 0;
	std::size_t nodes = 0;
	std::size_t skipped = 0;
	std::size_t largest = 0;
	for (const ModelEntry& entry : scan.models) {
		if (is_underscore_folder(entry.path.parent_path()) || model_catalog_key(utf8_from_path(entry.path.extension())) != ".mdx") {
			continue;
		}
		CAPTURE(utf8_from_path(entry.path));
		const auto loaded = load_model_from_disk(fs::path(root) / entry.path);
		REQUIRE_MESSAGE(loaded.has_value(), loaded.error());
		const auto& model = loaded->mdx;
		const std::size_t node_count = skeleton_node_count(*model);
		largest = std::max(largest, node_count);
		for (const mdx::Geoset& geoset : model->geosets) {
			if (geoset.lod == 0) {
				CHECK_NOTHROW((void)editor_skin::pack(geoset, node_count));
			}
		}
		for (const auto [yaw, pitch] : { std::pair { -90.f, -56.f }, std::pair { 0.f, -20.f } }) {
			SkeletalModelInstance skeleton(model);
			skeleton.camera_basis = camera_basis_from_view(orbit_view(yaw, pitch));
			skeleton.update_location(glm::vec3(0.f), glm::quat(1.f, 0.f, 0.f, 0.f), glm::vec3(1.f));
			for (int step = 0; step < 4; ++step) {
				skeleton.update(0.1);
				for (std::size_t i = 0; i < skeleton.render_nodes.size(); ++i) {
					if (!skeleton.render_nodes[i].node || billboard_mode(skeleton.render_nodes[i].node->flags) == BillboardMode::none) {
						continue;
					}
					const auto facing = skeleton.billboard_facing(i);
					if (!facing) {
						++skipped;
						continue;
					}
					++nodes;
					CAPTURE(i);
					CHECK(*facing > 0.999f);
				}
			}
		}
		++checked;
	}
	MESSAGE("storm models checked: " << checked << ", camera-facing node poses checked: " << nodes << ", skipped (scaled unevenly or "
									 << "to nothing): " << skipped << ", most nodes: " << largest);
	CHECK(checked > 0);
}
