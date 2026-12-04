#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>

import std;
import types;
import SLK;
import INI;
import Hierarchy;
import PathingTexture;
import Texture;
import ResourceManager;
import BinaryReader;
import no_init_allocator;

namespace fs = std::filesystem;

// Asana 1220364334409503: the stock 3.0.1 map (1)ForgottenHollow logged model and texture load errors.

namespace {
	/// Points hierarchy.map_directory at a fresh scratch folder and restores it, and the aliases, on every exit.
	struct ScratchMapDirectory {
		fs::path previous_directory = hierarchy.map_directory;
		decltype(hierarchy.aliases.json_data) previous_aliases = hierarchy.aliases.json_data;
		bool previous_hd = hierarchy.hd;
		fs::path dir;

		explicit ScratchMapDirectory(const std::string& name) {
			hierarchy.hd = false; // Texture adds _diffuse in HD
			dir = fs::temp_directory_path() / "hivewe_missing_asset_fallback_test" / name;
			std::error_code ec;
			fs::remove_all(dir, ec);
			fs::create_directories(dir, ec);
			hierarchy.map_directory = dir;
		}
		~ScratchMapDirectory() {
			hierarchy.map_directory = previous_directory;
			hierarchy.aliases.json_data = previous_aliases;
			hierarchy.hd = previous_hd;
			std::error_code ec;
			fs::remove_all(dir, ec);
		}
		ScratchMapDirectory(const ScratchMapDirectory&) = delete;
		ScratchMapDirectory& operator=(const ScratchMapDirectory&) = delete;
	};

	void write_bytes(const fs::path& path, const std::vector<u8>& bytes) {
		std::error_code ec;
		fs::create_directories(path.parent_path(), ec);
		std::ofstream out(path, std::ios::binary);
		out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	}

	void put_u32(std::vector<u8>& bytes, const u32 value) {
		for (int i = 0; i < 4; i++) {
			bytes.push_back(static_cast<u8>(value >> (8 * i)));
		}
	}

	/// A 4x4 DXT5 DDS whose one block is opaque pure red.
	std::vector<u8> make_dxt5_dds() {
		std::vector<u8> bytes = { 'D', 'D', 'S', ' ' };
		put_u32(bytes, 124);											// dwSize
		put_u32(bytes, 0x1 | 0x2 | 0x4 | 0x1000 | 0x20000 | 0x80000); // caps, height, width, pixelformat, mipmapcount, linearsize
		put_u32(bytes, 4);												// height
		put_u32(bytes, 4);												// width
		put_u32(bytes, 16);											// linear size
		put_u32(bytes, 0);												// depth
		put_u32(bytes, 1);												// mipmap count
		for (int i = 0; i < 11; i++) {
			put_u32(bytes, 0); // reserved
		}
		put_u32(bytes, 32);	 // pixel format size
		put_u32(bytes, 0x4); // DDPF_FOURCC
		bytes.insert(bytes.end(), { 'D', 'X', 'T', '5' });
		for (int i = 0; i < 5; i++) {
			put_u32(bytes, 0); // bit count and masks
		}
		put_u32(bytes, 0x1000); // DDSCAPS_TEXTURE
		for (int i = 0; i < 4; i++) {
			put_u32(bytes, 0); // caps2, caps3, caps4, reserved2
		}
		// DXT5 block: alpha 255/255 with index 0 everywhere, then color0 = color1 = 0xF800 (red) with index 0 everywhere.
		bytes.insert(bytes.end(), { 255, 255, 0, 0, 0, 0, 0, 0, 0x00, 0xF8, 0x00, 0xF8, 0, 0, 0, 0 });
		return bytes;
	}

	/// A 2x2 uncompressed 24-bit TGA.
	std::vector<u8> make_tga() {
		std::vector<u8> bytes = { 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 2, 0, 24, 0 };
		for (int i = 0; i < 4; i++) {
			bytes.insert(bytes.end(), { 0, 255, 0 });
		}
		return bytes;
	}

	/// A 2x2 paletted BLP1 without alpha whose pixels all use palette entry 0, pure red (stored BGRA).
	std::vector<u8> make_blp1() {
		std::vector<u8> bytes = { 'B', 'L', 'P', '1' };
		put_u32(bytes, 1); // paletted
		put_u32(bytes, 0); // alpha bits
		put_u32(bytes, 2); // width
		put_u32(bytes, 2); // height
		put_u32(bytes, 0); // extra
		put_u32(bytes, 0); // has mipmaps
		constexpr u32 pixels_offset = 28 + 16 * 4 + 16 * 4 + 256 * 4;
		put_u32(bytes, pixels_offset);
		for (int i = 1; i < 16; i++) {
			put_u32(bytes, 0);
		}
		put_u32(bytes, 4);
		for (int i = 1; i < 16; i++) {
			put_u32(bytes, 0);
		}
		put_u32(bytes, 0x00FF0000); // palette 0: B=0, G=0, R=255
		for (int i = 1; i < 256; i++) {
			put_u32(bytes, 0);
		}
		bytes.insert(bytes.end(), { 0, 0, 0, 0 });
		return bytes;
	}

	slk::SLK make_doodad_meta() {
		slk::SLK meta;
		meta.add_row("dfil");
		meta.set_shadow_data("field", "dfil", "file");
		meta.set_shadow_data("type", "dfil", "model");
		meta.set_shadow_data("data", "dfil", "0");
		meta.build_meta_map();
		return meta;
	}

	slk::SLK make_doodads(const std::vector<std::string>& ids) {
		slk::SLK data;
		for (const auto& id : ids) {
			data.add_row(id);
			data.base_data[id] = {};
		}
		return data;
	}
} // namespace

namespace {
	/// An uncompressed TGA: grey (8 bit), grey-alpha (16 bit) or RGB (24 bit). Every pixel byte is 200.
	std::vector<u8> make_flat_tga(const int width, const int height, const int bits) {
		std::vector<u8> bytes(18, 0);
		bytes[2] = bits == 24 ? 2 : 3;
		bytes[12] = static_cast<u8>(width);
		bytes[13] = static_cast<u8>(width >> 8);
		bytes[14] = static_cast<u8>(height);
		bytes[15] = static_cast<u8>(height >> 8);
		bytes[16] = static_cast<u8>(bits);
		bytes.resize(18 + static_cast<size_t>(width) * height * bits / 8, 200);
		return bytes;
	}
} // namespace

// Consumers index four channels and tightly packed rows (icons, terrain uploads, pathing).
TEST_CASE("grey, grey-alpha and odd-width RGB images decode to four channels") {
	ScratchMapDirectory scratch("four_channels");
	for (const int bits : { 8, 16, 24 }) {
		CAPTURE(bits);
		const std::vector<u8> tga = make_flat_tga(3, 5, bits);
		BinaryReader reader(std::vector<u8, default_init_allocator<u8>>(tga.begin(), tga.end()));
		int width = 0;
		int height = 0;
		int channels = 0;
		std::vector<u8> pixels;
		REQUIRE(decode_image(reader, width, height, channels, pixels));
		CHECK(width == 3);
		CHECK(height == 5);
		CHECK(channels == 4);
		REQUIRE(pixels.size() == 3 * 5 * 4);
		CHECK(pixels[0] == 200);
		CHECK(pixels[1] == (bits == 16 ? 200 : pixels[0]));

		const std::string name = std::format("HiveWEPathingTest/Flat{}.tga", bits);
		write_bytes(scratch.dir / name, tga);
		const PathingTexture texture(name);
		CHECK(texture.channels == 4);
		CHECK(texture.data.size() == 3 * 5 * 4);
		CHECK(texture.homogeneous);
	}
}

namespace {
	void set_u32(std::vector<u8>& bytes, const size_t offset, const u32 value) {
		for (int i = 0; i < 4; i++) {
			bytes[offset + i] = static_cast<u8>(value >> (8 * i));
		}
	}

	/// make_dxt5_dds with other header sizes. The data stays one block.
	std::vector<u8> make_forged_dds(const u32 width, const u32 height) {
		std::vector<u8> bytes = make_dxt5_dds();
		set_u32(bytes, 12, height);
		set_u32(bytes, 16, width);
		return bytes;
	}

	std::vector<u8> with_mipmaps(std::vector<u8> dds, const u32 count) {
		set_u32(dds, 28, count);
		set_u32(dds, 108, 0x400000 | 0x1000); // DDSCAPS_MIPMAP | DDSCAPS_TEXTURE
		return dds;
	}
} // namespace

TEST_CASE("image_header_is_safe accepts sound images") {
	CHECK(image_header_is_safe(make_dxt5_dds()));
	CHECK(image_header_is_safe(make_dxt5_dds(), true));
	CHECK(image_header_is_safe(make_tga()));
	for (const int bits : { 8, 16, 24 }) {
		CHECK(image_header_is_safe(make_flat_tga(3, 5, bits)));
	}
	std::vector<u8> mipped = with_mipmaps(make_dxt5_dds(), 3);
	mipped.resize(mipped.size() + 2 * 16);
	CHECK(image_header_is_safe(mipped, true));
	// A cut mip chain still loads: only the top level is decoded then.
	CHECK(image_header_is_safe(with_mipmaps(make_dxt5_dds(), 3), true));

	// 16 bit uncompressed: enough for the direct upload, too short for the CPU decoder, which reads 3 bytes per pixel.
	std::vector<u8> sixteen_bit = make_dxt5_dds();
	set_u32(sixteen_bit, 80, 0x40); // DDPF_RGB
	set_u32(sixteen_bit, 84, 0);
	set_u32(sixteen_bit, 88, 16);
	sixteen_bit.resize(128 + 4 * 4 * 2);
	CHECK(image_header_is_safe(sixteen_bit, true));
	CHECK_FALSE(image_header_is_safe(sixteen_bit));
}

TEST_CASE("image_header_is_safe refuses forged and unsupported headers") {
	for (const bool direct : { false, true }) {
		CAPTURE(direct);
		CHECK_FALSE(image_header_is_safe(make_forged_dds(32768, 32768), direct));
		CHECK_FALSE(image_header_is_safe(make_forged_dds(65536, 65536), direct)); // w * h * 4 wraps to 0 in 32 bits
		CHECK_FALSE(image_header_is_safe(make_forged_dds(0, 4), direct));
		CHECK_FALSE(image_header_is_safe(make_forged_dds(16, 16), direct)); // not enough data for the top level
		CHECK_FALSE(image_header_is_safe(with_mipmaps(make_dxt5_dds(), 4), direct));
		CHECK_FALSE(image_header_is_safe(with_mipmaps(make_dxt5_dds(), 0xFFFFFFFF), direct));

		std::vector<u8> cut = make_dxt5_dds();
		cut.resize(140);
		CHECK_FALSE(image_header_is_safe(cut, direct));
		cut.resize(40);
		CHECK_FALSE(image_header_is_safe(cut, direct));

		std::vector<u8> cubemap = make_forged_dds(16384, 16384); // 6 faces are over the 1 GiB budget
		set_u32(cubemap, 112, 0x200);
		CHECK_FALSE(image_header_is_safe(cubemap, direct));
		std::vector<u8> small_cubemap = make_dxt5_dds(); // one block where six faces are declared
		set_u32(small_cubemap, 112, 0x200);
		CHECK_FALSE(image_header_is_safe(small_cubemap, direct));
	}

	std::vector<u8> pkm = { 'P', 'K', 'M', ' ', '1', '0' };
	pkm.resize(64);
	CHECK_FALSE(image_header_is_safe(pkm));
	std::vector<u8> pvr(64, 0);
	set_u32(pvr, 0, 52);
	set_u32(pvr, 44, 0x21525650);
	CHECK_FALSE(image_header_is_safe(pvr));
	std::vector<u8> qoi = { 'q', 'o', 'i', 'f', 0, 0, 0, 1, 0, 0, 0, 1, 4, 0, 0xC0 };
	CHECK_FALSE(image_header_is_safe(qoi));

	std::vector<u8> huge_tga = make_flat_tga(3, 5, 8);
	huge_tga[12] = huge_tga[14] = 0x40;
	huge_tga[13] = huge_tga[15] = 0x9C; // 40000 x 40000
	CHECK_FALSE(image_header_is_safe(huge_tga));
	// Colour mapped, 8 bit indices, 24 bit palette with no entries.
	const std::vector<u8> empty_palette = { 0, 1, 1, 0, 0, 0, 0, 24, 0, 0, 0, 0, 1, 0, 1, 0, 8, 0, 0 };
	CHECK_FALSE(image_header_is_safe(empty_palette));
	CHECK_FALSE(image_header_is_safe(std::vector<u8>()));
	CHECK_FALSE(image_header_is_safe(std::vector<u8> { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13 }));
}

TEST_CASE("a damaged DDS makes decode_image fail and a pathing texture throw") {
	ScratchMapDirectory scratch("forged_dds");
	const std::vector<u8> dds = make_forged_dds(65536, 65536);
	BinaryReader reader(std::vector<u8, default_init_allocator<u8>>(dds.begin(), dds.end()));
	int width = 0;
	int height = 0;
	int channels = 0;
	std::vector<u8> pixels;
	CHECK_FALSE(decode_image(reader, width, height, channels, pixels));
	CHECK(pixels.empty());

	write_bytes(scratch.dir / "HiveWEBadTexture" / "Huge.dds", dds);
	CHECK_THROWS_AS(PathingTexture("HiveWEBadTexture/Huge.dds"), std::runtime_error);
}

TEST_CASE("a ground tile atlas needs four rows and a width of at least its height") {
	CHECK_FALSE(ground_atlas_size_ok(8, 1));
	CHECK_FALSE(ground_atlas_size_ok(8, 2));
	CHECK_FALSE(ground_atlas_size_ok(8, 3));
	CHECK(ground_atlas_size_ok(8, 4));
	CHECK(ground_atlas_size_ok(512, 256));
	CHECK_FALSE(ground_atlas_size_ok(4, 8));
}

// stbi reports the height of a top down BMP as negative.
TEST_CASE("a top down BMP is accepted and decodes with its first row on top") {
	std::vector<u8> bmp = { 'B', 'M' };
	put_u32(bmp, 54 + 16); // file size
	put_u32(bmp, 0);
	put_u32(bmp, 54); // pixel offset
	put_u32(bmp, 40); // info header size
	put_u32(bmp, 2); // width
	put_u32(bmp, static_cast<u32>(-2)); // height
	put_u32(bmp, 1 | (24 << 16)); // planes, bits per pixel
	for (int i = 0; i < 6; i++) {
		put_u32(bmp, 0);
	}
	// Rows of two BGR pixels, padded to four bytes: red, then blue.
	bmp.insert(bmp.end(), { 0, 0, 255, 0, 0, 255, 0, 0, 255, 0, 0, 255, 0, 0, 0, 0 });
	CHECK(image_header_is_safe(bmp));

	BinaryReader reader(std::vector<u8, default_init_allocator<u8>>(bmp.begin(), bmp.end()));
	int width = 0;
	int height = 0;
	int channels = 0;
	std::vector<u8> pixels;
	REQUIRE(decode_image(reader, width, height, channels, pixels));
	CHECK(width == 2);
	CHECK(height == 2);
	CHECK(pixels[0] == 255);
	CHECK(pixels[2 * 4 + 2] == 255);

	set_u32(bmp, 22, 0x80000000); // INT_MIN
	CHECK_FALSE(image_header_is_safe(bmp));
	set_u32(bmp, 22, static_cast<u32>(-20000));
	CHECK_FALSE(image_header_is_safe(bmp));
}

// A map can override the placeholder file itself.
TEST_CASE("the ground placeholder stays a valid atlas when the map overrides btntempw with a flat image") {
	ScratchMapDirectory scratch("placeholder_override");
	write_bytes(scratch.dir / "Textures" / "btntempw.dds", make_flat_tga(8, 1, 24));

	int width = 0;
	int height = 0;
	int channels = 0;
	std::vector<u8> pixels;
	placeholder_image(width, height, channels, pixels);
	REQUIRE(height == 1); // the override is what gets decoded

	ground_placeholder_image(width, height, channels, pixels);
	CHECK(width == 64);
	CHECK(height == 64);
	CHECK(channels == 4);
	CHECK(pixels.size() == 64 * 64 * 4);
}

TEST_CASE("INI merge matches a section that differs from the row id only in letter case when asked to") {
	const slk::SLK meta = make_doodad_meta();
	ini::INI skins;
	skins.ini_data["YCgd"]["file"] = { "Doodads/X" };

	slk::SLK exact_only = make_doodads({ "Ycgd" });
	exact_only.merge(skins, meta);
	CHECK(exact_only.data("file", "Ycgd").empty());

	slk::SLK doodads = make_doodads({ "Ycgd" });
	doodads.merge(skins, meta, true);
	CHECK(doodads.data("file", "Ycgd") == "Doodads/X");
	CHECK_FALSE(doodads.base_data.contains("YCgd"));
}

TEST_CASE("INI merge keeps the exact section when a case-only section also names the row") {
	const slk::SLK meta = make_doodad_meta();
	ini::INI skins;
	// The exact section is inserted first, so the case-only one comes later in iteration and would overwrite it.
	skins.ini_data["Ycgd"]["file"] = { "Doodads/Exact" };
	skins.ini_data["YCGD"]["file"] = { "Doodads/Other" };

	slk::SLK doodads = make_doodads({ "Ycgd" });
	doodads.merge(skins, meta, true);
	CHECK(doodads.data("file", "Ycgd") == "Doodads/Exact");
}

TEST_CASE("INI merge merges nothing when a section matches several rows only by letter case") {
	const slk::SLK meta = make_doodad_meta();
	ini::INI skins;
	skins.ini_data["abcd"]["file"] = { "Doodads/X" };

	slk::SLK doodads = make_doodads({ "Abcd", "ABCD" });
	doodads.merge(skins, meta, true);
	CHECK(doodads.data("file", "Abcd").empty());
	CHECK(doodads.data("file", "ABCD").empty());
}

TEST_CASE("alias_candidates tries the alias target, then its .dds twin") {
	CHECK(alias_candidates("Textures\\Cliff0Legacy.blp") == std::vector<std::string> { "Textures\\Cliff0Legacy.blp", "Textures\\Cliff0Legacy.dds" });
	CHECK(alias_candidates("Textures\\Ghost2.TGA") == std::vector<std::string> { "Textures\\Ghost2.TGA", "Textures\\Ghost2.dds" });
	CHECK(alias_candidates("Textures\\Upper.BLP") == std::vector<std::string> { "Textures\\Upper.BLP", "Textures\\Upper.dds" });
	CHECK(alias_candidates("Textures\\Already.DDS") == std::vector<std::string> { "Textures\\Already.DDS" });
	// Non-texture targets never get the .dds retry, so they cannot receive texture bytes.
	CHECK(alias_candidates("Textures\\NoExtension") == std::vector<std::string> { "Textures\\NoExtension" });
	CHECK(alias_candidates("Units\\Footman.mdx") == std::vector<std::string> { "Units\\Footman.mdx" });
	CHECK(alias_candidates("Sound\\Hit.wav") == std::vector<std::string> { "Sound\\Hit.wav" });
	CHECK(alias_candidates("Units\\UnitData.slk") == std::vector<std::string> { "Units\\UnitData.slk" });
	CHECK(alias_candidates("Units\\UnitSkin.txt") == std::vector<std::string> { "Units\\UnitSkin.txt" });
}

TEST_CASE("an alias to a model whose .dds twin exists does not open the .dds") {
	ScratchMapDirectory scratch("alias_model");
	write_bytes(scratch.dir / "HiveWEAliasTest" / "Model.dds", make_dxt5_dds());
	hierarchy.aliases.json_data["hivewealiastest\\old.mdx"] = "HiveWEAliasTest\\Model.mdx";
	CHECK_FALSE(hierarchy.open_file("HiveWEAliasTest/Old.mdx").has_value());
	CHECK_FALSE(hierarchy.file_exists("HiveWEAliasTest/Old.mdx"));
}

TEST_CASE("an alias whose target exists only as .dds opens") {
	ScratchMapDirectory scratch("alias_dds");
	write_bytes(scratch.dir / "HiveWEAliasTest" / "Cliff0Legacy.dds", make_dxt5_dds());
	hierarchy.aliases.json_data["hivewealiastest\\cliff0.blp"] = "HiveWEAliasTest\\Cliff0Legacy.blp";

	const auto opened = hierarchy.open_file("HiveWEAliasTest/Cliff0.blp");
	REQUIRE(opened.has_value());
	CHECK(opened->buffer.size() == make_dxt5_dds().size());
	CHECK(hierarchy.file_exists("HiveWEAliasTest/Cliff0.blp"));

	const auto missing = hierarchy.open_file("HiveWEAliasTest/Missing.blp");
	CHECK_FALSE(missing.has_value());
}

TEST_CASE("a pathing texture named .tga loads from the .dds next to it") {
	ScratchMapDirectory scratch("pathing_dds");
	write_bytes(scratch.dir / "HiveWEPathingTest" / "Unpathable4x4.dds", make_dxt5_dds());

	const PathingTexture texture("HiveWEPathingTest/Unpathable4x4.tga");
	CHECK(texture.width == 4);
	CHECK(texture.height == 4);
	REQUIRE(texture.channels > 0);
	CHECK(texture.data.size() == static_cast<size_t>(16 * texture.channels));
	CHECK(texture.data[0] == 255); // red
	CHECK(texture.homogeneous);
}

TEST_CASE("a pathing texture prefers the exact file over another extension") {
	ScratchMapDirectory scratch("pathing_exact");
	write_bytes(scratch.dir / "HiveWEPathingTest" / "Both.dds", make_dxt5_dds());
	write_bytes(scratch.dir / "HiveWEPathingTest" / "Both.tga", make_tga());

	const PathingTexture texture("HiveWEPathingTest/Both.tga");
	CHECK(texture.width == 2);
	CHECK(texture.height == 2);
}

// The .blp probe of a texture loader now gets .dds bytes through the alias; decoding them as BLP crashed the stock map resave.
TEST_CASE("a texture whose .blp alias resolves to a .dds decodes the .dds") {
	ScratchMapDirectory scratch("texture_alias_dds");
	write_bytes(scratch.dir / "HiveWEAliasTest" / "Cliff0Legacy.dds", make_dxt5_dds());
	hierarchy.aliases.json_data["hivewealiastest\\cliff0.blp"] = "HiveWEAliasTest\\Cliff0Legacy.blp";

	const Texture texture("HiveWEAliasTest/Cliff0");
	CHECK(texture.width == 4);
	CHECK(texture.height == 4);
	REQUIRE(texture.channels > 0);
	CHECK(texture.data.size() == static_cast<size_t>(16 * texture.channels));
	CHECK(texture.data[0] == 255); // red
}

TEST_CASE("a pathing texture named .tga that holds BLP1 bytes decodes as BLP") {
	ScratchMapDirectory scratch("pathing_blp_named_tga");
	write_bytes(scratch.dir / "HiveWEPathingTest" / "Blp.tga", make_blp1());

	const PathingTexture texture("HiveWEPathingTest/Blp.tga");
	CHECK(texture.width == 2);
	CHECK(texture.height == 2);
	CHECK(texture.channels == 4);
	CHECK(texture.data[0] == 255); // red after the BGRA swap
}

namespace {
	/// Without CASC (as under ctest) the placeholder is the generated 64x64 magenta image.
	void check_generated_placeholder(const Texture& texture) {
		CHECK(texture.width == 64);
		CHECK(texture.height == 64);
		REQUIRE(texture.channels == 4);
		REQUIRE(texture.data.size() == 64 * 64 * 4);
		CHECK(texture.data[0] == 255);
		CHECK(texture.data[1] == 0);
		CHECK(texture.data[2] == 255);
		CHECK(texture.data[3] == 255);
	}
} // namespace

// SOIL returns nullptr for these. Texture callers take .value(), so the file gets a placeholder instead of an error (a garbage
// Lords_Blight.blp used to stop --resave of data/test map).
TEST_CASE("an undecodable texture loads as a placeholder through ResourceManager") {
	ScratchMapDirectory scratch("texture_undecodable");
	write_bytes(scratch.dir / "HiveWEBadTexture" / "Empty.blp", {});
	write_bytes(scratch.dir / "HiveWEBadTexture" / "Garbage.tga", { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13 });
	std::vector<u8> cut_blp = { 'B', 'L', 'P', '1', 1, 0, 0, 0 }; // BLP1 magic, header cut short
	write_bytes(scratch.dir / "HiveWEBadTexture" / "Cut.blp", cut_blp);
	std::vector<u8> bad_dds = make_dxt5_dds();
	bad_dds.resize(40); // header cut short
	write_bytes(scratch.dir / "HiveWEBadTexture" / "Broken.dds", bad_dds);
	hierarchy.aliases.json_data["hivewebadtexture\\aliased.blp"] = "HiveWEBadTexture\\Broken.blp";

	for (const char* name : { "HiveWEBadTexture/Empty", "HiveWEBadTexture/Garbage", "HiveWEBadTexture/Cut", "HiveWEBadTexture/Aliased" }) {
		CAPTURE(name);
		const auto texture = resource_manager.load<Texture>(name);
		REQUIRE(texture.has_value());
		check_generated_placeholder(**texture);
	}
}

TEST_CASE("decode_image refuses undecodable bytes without throwing and the placeholder is a valid ground tile atlas") {
	std::vector<u8> cut_blp = { 'B', 'L', 'P', '1', 1, 0, 0, 0 };
	BinaryReader reader(std::vector<u8, default_init_allocator<u8>>(cut_blp.begin(), cut_blp.end()));
	int width = -1;
	int height = -1;
	int channels = -1;
	std::vector<u8> pixels { 1 };
	CHECK_FALSE(decode_image(reader, width, height, channels, pixels));
	CHECK(pixels.empty());

	ScratchMapDirectory scratch("placeholder");
	placeholder_image(width, height, channels, pixels);
	// GroundTexture reads 4x4 tiles of height / 4 pixels from rows of `width` pixels with 3 or 4 channels.
	CHECK(width >= height);
	CHECK(height % 4 == 0);
	CHECK((channels == 3 || channels == 4));
	CHECK(pixels.size() == static_cast<size_t>(width) * height * channels);
}

TEST_CASE("an undecodable pathing texture still gives a ResourceManager error") {
	ScratchMapDirectory scratch("pathing_undecodable");
	write_bytes(scratch.dir / "HiveWEBadTexture" / "EmptyPathing.blp", {});

	const auto pathing = resource_manager.load<PathingTexture>("HiveWEBadTexture/EmptyPathing.blp");
	REQUIRE_FALSE(pathing.has_value());
	CHECK(pathing.error().find("EmptyPathing") != std::string::npos);
}

TEST_CASE("a missing pathing texture throws an error naming the file") {
	ScratchMapDirectory scratch("pathing_missing");
	try {
		const PathingTexture texture("HiveWEPathingTest/Nowhere.tga");
		FAIL("expected a throw");
	} catch (const std::runtime_error& e) {
		CHECK(std::string(e.what()).find("Nowhere.tga") != std::string::npos);
	}
}
