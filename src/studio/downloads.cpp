#include "downloads.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>

#include <SDL.h>

#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#endif

namespace fs = std::filesystem;

namespace ngen {

static fs::path downloads() {
#ifdef _WIN32
	PWSTR found = nullptr;
	fs::path folder;
	if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &found)))
		folder = found;
	CoTaskMemFree(found);
	return folder;
#else
	const char *home = getenv("HOME"), *config = getenv("XDG_CONFIG_HOME");
	if (!home)
		return {};
	// It has another name in other languages. The desktop writes that down as XDG_DOWNLOAD_DIR="$HOME/Nedlastinger".
	std::ifstream file((config && *config ? fs::path(config) : fs::path(home) / ".config") / "user-dirs.dirs");
	const std::string key = "XDG_DOWNLOAD_DIR=\"", from_home = "$HOME";
	std::error_code wrong;
	for (std::string line; std::getline(file, line);) {
		if (line.rfind(key, 0) != 0)
			continue;
		std::string path = line.substr(key.size(), line.rfind('"') - key.size());
		if (path.rfind(from_home, 0) == 0)
			path = home + path.substr(from_home.size());
		if (fs::is_directory(path, wrong))
			return path;
	}
	const fs::path usual = fs::path(home) / "Downloads";
	return fs::is_directory(usual, wrong) ? usual : fs::path(home);
#endif
}

std::string save_download(const std::string &folder, const std::string &name, const std::string &ending, const std::string &bytes) {
	const fs::path where = folder.empty() ? downloads() : fs::u8path(folder);
	std::error_code wrong;
	fs::path path = where / fs::u8path(name + ending);
	for (int i = 2; fs::exists(path, wrong); i++)
		path = where / fs::u8path(name + "_" + std::to_string(i) + ending);
	std::ofstream file(path, std::ios::binary);
	file.write(bytes.data(), std::streamsize(bytes.size()));
	file.close();
	if (!file)
		throw std::runtime_error("Can't save " + path.u8string() + ".");
	return path.u8string();
}

void open_folder_of(const std::string &path) {
	const std::string folder = fs::absolute(fs::u8path(path)).parent_path().generic_u8string();
	std::string address = folder.rfind('/', 0) == 0 ? "file://" : "file:///";
	for (char c : folder) {
		char text[4] = { c };
		if (!isalnum((unsigned char)c) && !strchr("/:-_.~", c))
			snprintf(text, sizeof text, "%%%02X", (unsigned char)c);
		address += text;
	}
	SDL_OpenURL(address.c_str());
}

} // namespace ngen
