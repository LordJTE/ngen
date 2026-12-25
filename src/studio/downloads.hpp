// The folder where a browser would put a download too.
#pragma once
#include <string>

namespace ngen {

// Saves it there, or in another folder when that isn't empty, and returns where it is. An older file with that
// name stays, and this one gets a number. Throws when it can't be saved. All paths are UTF-8.
std::string save_download(const std::string &folder, const std::string &name, const std::string &ending, const std::string &bytes);
void open_folder_of(const std::string &path);

} // namespace ngen
