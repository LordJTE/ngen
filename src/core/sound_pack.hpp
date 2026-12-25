// The sounds of an engine as one file to download: its loops, how to use them in a game, the engine itself, and
// who to thank when a recording is in them.
#pragma once
#include <string>
#include <vector>

#include "loops.hpp"

namespace ngen {

struct PackedFile {
	std::string name, bytes;
};

// 16 bit, and stereo with right. A loop says so in the file, for the programs that look for that.
std::string wav_file(const std::vector<float> &sound, int rate, bool loop = false, const std::vector<float> &right = {});

// What the engine is called in the names of files: subaru_impreza_wrx, or 5_6_v8_turbo for one of one's own.
std::string pack_name(const EngineSpec &spec);
// All that goes with the loops: README.txt, engine.json and, only when a recording is heard, CREDITS.txt.
std::vector<PackedFile> pack_papers(const EngineSpec &spec, const Heard &heard);
// A zip file with these in one folder. They aren't squeezed, because sound hardly gets smaller by that.
std::string zip_file(const std::string &folder, const std::vector<PackedFile> &files);
// All of it at once.
std::string pack_sounds(const EngineSpec &spec, const Heard &heard, const std::vector<Loop> &loops, int rate);

} // namespace ngen
