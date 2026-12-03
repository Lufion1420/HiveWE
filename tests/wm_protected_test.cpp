// Detection of protected WarMash files (WMPK with the encrypted flag) and the Map Protector's refusal of them.
#define __STORMLIB_NO_STATIC_LINK__
#include "StormLib.h"
#define DOCTEST_CONFIG_USE_STD_HEADERS
#include <doctest/doctest.h>

import std;
import ProtectionPipeline;
import WmProtected;

namespace fs = std::filesystem;

namespace {
	fs::path scratch(const std::wstring& name) {
		const fs::path dir = fs::temp_directory_path() / "hivewe_wm_protected_test" / name;
		std::error_code ec;
		fs::remove_all(dir, ec);
		fs::create_directories(dir, ec);
		return dir;
	}

	void write_bytes(const fs::path& path, const std::string& bytes) {
		std::ofstream(path, std::ios::binary | std::ios::trunc) << bytes;
	}

	/// The 16 byte WMPK envelope: magic, u16 major, u16 minor, u32 header size, u32 flags, little-endian.
	std::string envelope(const std::uint16_t major = 1, const std::uint32_t flags = 1, const std::string_view magic = "WMPK") {
		std::string bytes(magic);
		bytes += static_cast<char>(major & 0xFF);
		bytes += static_cast<char>(major >> 8);
		bytes.append(2, '\0');
		bytes.append(4, '\0');
		for (int i = 0; i < 4; ++i) {
			bytes += static_cast<char>((flags >> (8 * i)) & 0xFF);
		}
		return bytes;
	}
} // namespace

TEST_CASE("prepare_source_path refuses a protected WarMash file and writes nothing") {
	const fs::path dir = scratch(L"pipeline");
	const fs::path temp = scratch(L"pipeline_temp");
	for (const std::wstring name : { L"map.wmmap", L"backup.wmbak", L"renamed.w3x" }) {
		write_bytes(dir / name, envelope() + std::string(200, 'x'));
		const SyncSaveResult result = prepare_source_path(dir / name, temp, ProtectionOptions {});
		CHECK_FALSE(result.success);
		CHECK_MESSAGE(result.error.find("protected WarMash map") != std::string::npos, result.error);
		CHECK(fs::is_empty(temp));
	}
}

TEST_CASE("sniff_protected accepts the encrypted effect pack vectors and a bare 16 byte envelope") {
	const fs::path dir = scratch(L"protected");
	write_bytes(dir / "bare.wmmap", envelope());
	write_bytes(dir / "more_flags.wmmap", envelope(1, 0x00010003) + std::string(100, 'x'));
	for (const fs::path& path : { fs::path(WMPACK_FIXTURES_DIR) / "encrypted_flag.wmpack", fs::path(WMPACK_FIXTURES_DIR) / "encrypted_opaque.wmpack",
								  dir / "bare.wmmap", dir / "more_flags.wmmap" }) {
		CAPTURE(path.filename().string());
		const auto sniff = sniff_protected(path);
		REQUIRE(sniff.has_value());
		CHECK(sniff->is_protected);
		CHECK_FALSE(sniff->backup_hint);
	}
}

TEST_CASE("sniff_protected does not call short or other files protected") {
	const fs::path dir = scratch(L"other");
	const auto check_plain = [&dir](const std::string& bytes) {
		write_bytes(dir / "file.wmmap", bytes);
		const auto sniff = sniff_protected(dir / "file.wmmap");
		REQUIRE(sniff.has_value());
		CHECK_FALSE(sniff->is_protected);
	};
	for (std::size_t length = 0; length < 16; ++length) {
		CAPTURE(length);
		check_plain(envelope().substr(0, length));
	}
	check_plain(envelope(2));
	check_plain(envelope(0));
	check_plain(envelope(0x0101)); // the high byte of the major counts
	check_plain(envelope(1, 0));
	check_plain(envelope(1, 2));
	check_plain(envelope(1, 0x01000000));
	check_plain(envelope(1, 1, "WMPC"));
	check_plain(envelope(1, 1, "HM3W"));
	check_plain(std::string(64, '\0'));
}

TEST_CASE("sniff_protected cannot read a missing file, a folder or a locked file") {
	const fs::path dir = scratch(L"unreadable");
	CHECK_FALSE(sniff_protected(dir / "missing.wmmap").has_value());
	CHECK_FALSE(sniff_protected(dir).has_value());
	CHECK_FALSE(sniff_protected(fs::path()).has_value());

	write_bytes(dir / "locked.wmmap", envelope());
	const HANDLE lock = CreateFileW((dir / "locked.wmmap").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	REQUIRE(lock != INVALID_HANDLE_VALUE);
	CHECK_FALSE(sniff_protected(dir / "locked.wmmap").has_value());
	CloseHandle(lock);
	CHECK(sniff_protected(dir / "locked.wmmap").has_value());
}

TEST_CASE("the .wmbak name only changes the wording, also on a non-ANSI path") {
	const fs::path dir = scratch(L"имя_日本_\U0001F9EA");
	for (const std::wstring name : { L"карта.wmbak", L"карта.WmBak" }) {
		write_bytes(dir / name, envelope());
		const auto sniff = sniff_protected(dir / name);
		REQUIRE(sniff.has_value());
		CHECK(sniff->is_protected);
		CHECK(sniff->backup_hint);
		CHECK(protected_refusal_text(*sniff).starts_with("This is a source backup of a protected WarMash map."));
	}
	write_bytes(dir / L"карта.wmmap", envelope());
	const auto map = sniff_protected(dir / L"карта.wmmap");
	REQUIRE(map.has_value());
	CHECK(map->is_protected);
	CHECK_FALSE(map->backup_hint);
	CHECK(protected_refusal_text(*map).starts_with("This is a protected WarMash map."));

	// A plain file named .wmbak is not protected.
	write_bytes(dir / "plain.wmbak", "HM3W");
	CHECK_FALSE(sniff_protected(dir / "plain.wmbak")->is_protected);
}
