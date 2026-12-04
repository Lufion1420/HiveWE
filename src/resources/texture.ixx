module;

// Headers, not import std: .cpp files that include std headers import this module (C2374 in mocs_compilation otherwise).
#include <vector>
#include <filesystem>
#include <stdexcept>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <bit>
#include <span>
#include <string_view>

// Linked into soil2 (SOIL2.c holds the stb_image implementation), but SOIL2.h does not declare it.
extern "C" int stbi_info_from_memory(const unsigned char* buffer, int length, int* width, int* height, int* channels);

export module Texture;

import Hierarchy;
import BLP;
import BinaryReader;
import ResourceManager;
import <soil2/SOIL2.h>;

namespace fs = std::filesystem;
using std::size_t;
using std::uint8_t;

/// True when `bytes` (anything but BLP) may be given to SOIL. Its decoders trust the header, so a damaged one overruns buffers.
/// `direct_upload`: a DDS for SOIL_FLAG_DDS_LOAD_DIRECT, whose 8 and 16 bit formats hold fewer bytes than the CPU decoder reads. The
/// size check then only covers the direct upload: when that fails, SOIL falls back to the CPU decoder, which may read past the end of
/// the data (it leaves pixels unset, it does not overrun).
export bool image_header_is_safe(const std::span<const uint8_t> bytes, bool direct_upload = false) {
	constexpr uint32_t max_side = 16384;
	constexpr uint64_t max_decoded_bytes = uint64_t(1) << 30;

	const auto u32_at = [&](const size_t offset) {
		uint32_t value = 0;
		if (offset + 4 <= bytes.size()) {
			std::memcpy(&value, bytes.data() + offset, 4);
		}
		return value;
	};
	const auto starts_with = [&](const std::string_view magic) {
		return bytes.size() >= magic.size() && std::memcmp(bytes.data(), magic.data(), magic.size()) == 0;
	};

	// SOIL picks the decoder from the bytes. Warcraft uses none of these: the PKM and PVR decoders check no sizes, and the QOI
	// decoder writes past its buffer on a damaged run.
	const bool pvr = u32_at(0) == 52 && u32_at(44) == 0x21525650;
	if (bytes.size() > 0x7FFFFFFF || pvr || starts_with("PKM ") || starts_with("qoif")) {
		return false;
	}

	if (starts_with("DDS ")) {
		if (bytes.size() < 128 || u32_at(4) != 124) {
			return false;
		}
		const uint32_t height = u32_at(12);
		const uint32_t width = u32_at(16);
		const uint32_t mip_count = u32_at(28);
		const uint32_t format_flags = u32_at(80);
		const uint32_t four_cc = u32_at(84);
		const uint32_t bit_count = u32_at(88);
		const bool has_mipmaps = (u32_at(108) & 0x400000) != 0 && mip_count > 1;
		const bool cubemap = (u32_at(112) & 0x200) != 0;

		if (width < 1 || height < 1 || width > max_side || height > max_side) {
			return false;
		}
		const uint64_t faces = cubemap && width == height ? 6 : 1;
		if (uint64_t(width) * height * 4 * faces > max_decoded_bytes) {
			return false;
		}
		if (has_mipmaps && mip_count > static_cast<uint32_t>(std::bit_width(std::max(width, height)))) {
			return false;
		}

		direct_upload = direct_upload && !cubemap; // SOIL hands cubemaps to the CPU decoder
		const size_t header_size = direct_upload && four_cc == 0x30315844 ? 148 : 128; // "DX10" has a second header

		uint64_t top_level = 0;
		if (format_flags & 0x4) { // FourCC: block compressed
			const uint64_t block_size = (four_cc >> 24) == '1' ? 8 : 16;
			top_level = uint64_t((width + 3) / 4) * ((height + 3) / 4) * block_size;
		} else {
			uint64_t pixel_size = (format_flags & 0x1) ? 4 : 3;
			if (direct_upload && (bit_count == 8 || bit_count == 16)) {
				pixel_size = bit_count / 8;
			}
			top_level = uint64_t(width) * height * pixel_size;
		}
		return bytes.size() >= header_size && top_level * faces <= bytes.size() - header_size;
	}

	// A colour mapped TGA with an empty palette. stb_image refuses it too; this only does so earlier.
	if (bytes.size() >= 7 && bytes[1] == 1 && (bytes[2] == 1 || bytes[2] == 9) && bytes[5] == 0 && bytes[6] == 0) {
		return false;
	}

	// SOIL resizes huge images with int arithmetic.
	int width = 0;
	int height = 0;
	int channels = 0;
	if (!stbi_info_from_memory(bytes.data(), static_cast<int>(bytes.size()), &width, &height, &channels)) {
		return false;
	}
	// For a BMP stbi reports the stored height, which is negative when the rows run top down.
	const int64_t rows = starts_with("BM") ? std::abs(static_cast<int64_t>(height)) : height;
	return width >= 1 && rows >= 1 && width <= static_cast<int>(max_side) && rows <= max_side;
}

/// GroundTexture reads 4x4 tiles of height / 4 pixels from rows of `width` pixels.
export bool ground_atlas_size_ok(const int width, const int height) {
	return height >= 4 && width >= height;
}

/// Decodes a BLP1 (picked by content: an alias can answer a .blp request with .dds bytes) or anything SOIL reads into `pixels`,
/// always as tightly packed RGBA (`channels` is 4). `file_channels`, if given, gets the channel count the decoder reports: the file's
/// for TGA, PNG, BMP and JPEG, but 4 for a DDS, whatever it stores, and for a BLP.
/// Returns false, with `pixels` empty, when the bytes cannot be decoded.
export bool decode_image(BinaryReader& reader, int& width, int& height, int& channels, std::vector<uint8_t>& pixels, int* file_channels = nullptr) {
	width = 0;
	height = 0;
	channels = 0;
	pixels.clear();

	if (blp::has_blp1_magic(reader)) {
		uint8_t* image_data = nullptr;
		try {
			image_data = blp::load(reader, width, height, channels);
		} catch (const std::exception&) {
			// A cut or corrupt header: out_of_range from the reader, bad_alloc for an absurd size.
			return false;
		}
		const bool valid = image_data != nullptr && width > 0 && height > 0 && channels == 4;
		if (valid) {
			pixels.assign(image_data, image_data + static_cast<size_t>(width) * height * channels);
			if (file_channels) {
				*file_channels = channels;
			}
		}
		delete[] image_data;
		return valid;
	}

	if (!image_header_is_safe(reader.buffer)) {
		return false;
	}

	// Callers index four channels and tightly packed rows. `stored_channels` stays the file's count whatever is requested.
	int stored_channels = 0;
	uint8_t* image_data = SOIL_load_image_from_memory(
		reader.buffer.data(), static_cast<int>(reader.buffer.size()), &width, &height, &stored_channels, SOIL_LOAD_RGBA
	);
	const bool valid = image_data != nullptr && width > 0 && height > 0;
	if (valid) {
		channels = 4;
		pixels.assign(image_data, image_data + static_cast<size_t>(width) * height * channels);
		if (file_channels) {
			*file_channels = stored_channels;
		}
	}
	std::free(image_data); // stb_image allocates with malloc
	return valid;
}

/// A 64x64 opaque magenta RGBA image.
void magenta_image(int& width, int& height, int& channels, std::vector<uint8_t>& pixels) {
	width = 64;
	height = 64;
	channels = 4;
	pixels.assign(static_cast<size_t>(width) * height * channels, 255);
	for (size_t i = 0; i < pixels.size(); i += 4) {
		pixels[i + 1] = 0; // green off: magenta
	}
}

/// The image used for a file that exists but cannot be decoded: the same Textures/btntempw.dds a missing texture gets, or, if that
/// cannot be read either, a 64x64 opaque magenta RGBA image. 64x64 is also a valid ground tile atlas (4x4 tiles of 16 pixels).
export void placeholder_image(int& width, int& height, int& channels, std::vector<uint8_t>& pixels) {
	if (auto reader = hierarchy.open_file("Textures/btntempw.dds"); reader && decode_image(*reader, width, height, channels, pixels)) {
		return;
	}
	magenta_image(width, height, channels, pixels);
}

/// placeholder_image for GroundTexture: a map can override Textures/btntempw.dds with an image the tile upload cannot read, which
/// is replaced by the generated magenta one.
export void ground_placeholder_image(int& width, int& height, int& channels, std::vector<uint8_t>& pixels) {
	placeholder_image(width, height, channels, pixels);
	if (!ground_atlas_size_ok(width, height)) {
		magenta_image(width, height, channels, pixels);
	}
}

export class Texture : public Resource {
  public:
	int width;
	int height;
	int channels;
	std::vector<uint8_t> data;

	static constexpr const char* name = "Texture";

	explicit Texture() = default;
	explicit Texture(const fs::path& path) {
		fs::path new_path = path;

		if (hierarchy.hd) {
			new_path.replace_filename(path.stem().string() + "_diffuse");
		}

		new_path.replace_extension(".tga");
		BinaryReader reader = hierarchy.open_file(new_path)
			.or_else([&](const std::string&) {
				new_path.replace_extension(".blp");
				return hierarchy.open_file(new_path);
			})
			.or_else([&](const std::string&) {
				new_path.replace_extension(".dds");
				return hierarchy.open_file(new_path);
			})
			.or_else([&](const std::string&) {
				std::println("Error loading texture {}", new_path.string());
				new_path = "Textures/btntempw.dds";
				return hierarchy.open_file(new_path);
			})
			.value();

		// Many callers take .value(), so an undecodable file must not become an error: it gets a placeholder, like a missing one.
		if (!decode_image(reader, width, height, channels, data)) {
			std::println("Could not decode texture {}, using a placeholder", new_path.string());
			placeholder_image(width, height, channels, data);
		}
	}
};
