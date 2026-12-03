module;

// #include instead of `import std`, like wmpack.ixx: Qt .cpp files import this module.
#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>

export module WmProtected;

namespace fs = std::filesystem;

// Detects protected WarMash files so HiveWE can refuse them (WarMash docs/formats/protection.md). HiveWE reads only the 16 byte WMPK
// envelope (magic, u16 major, u16 minor, u32 header size, u32 flags); everything past it is for the `wmprotect` program.

export struct ProtectedSniff {
	/// WMPK, major 1, flags bit 0 (encrypted).
	bool is_protected = false;
	/// The file is named .wmbak. A hint only: a source backup and a map have the same envelope.
	bool backup_hint = false;
};

/// Reads the first 16 bytes of `path`. A shorter file is not protected. nullopt when the file cannot be read (missing, locked, a folder).
export std::optional<ProtectedSniff> sniff_protected(const fs::path& path) {
	std::ifstream file(path, std::ios::binary);
	if (!file) {
		return std::nullopt;
	}
	std::array<char, 16> header {};
	file.read(header.data(), header.size());
	if (file.bad()) {
		return std::nullopt;
	}

	ProtectedSniff sniff;
	const auto byte = [&header](const std::size_t i) {
		return static_cast<unsigned char>(header[i]);
	};
	sniff.is_protected = file.gcount() == static_cast<std::streamsize>(header.size()) && std::memcmp(header.data(), "WMPK", 4) == 0
		&& byte(4) == 1 && byte(5) == 0 && (byte(12) & 1) != 0;

	std::wstring extension = path.extension().wstring();
	std::ranges::transform(extension, extension.begin(), [](const wchar_t c) {
		return c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c - L'A' + L'a') : c;
	});
	sniff.backup_hint = extension == L".wmbak";
	return sniff;
}

/// What the user is told when a protected file is refused (mockups O1 and O2).
export std::string protected_refusal_text(const ProtectedSniff& sniff) {
	if (sniff.backup_hint) {
		return "This is a source backup of a protected WarMash map. HiveWE cannot open it as a map. Restore it to get the map's source files "
			   "back.";
	}
	return "This is a protected WarMash map. HiveWE cannot open protected maps; open the map's source folder instead.";
}
