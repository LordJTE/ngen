#include "sound_pack.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <initializer_list>
#include <utility>

namespace ngen {

// The lowest byte first, as all of these files want it.
static void put(std::string &to, uint32_t number, int size) {
	for (int i = 0; i < size; i++)
		to += char(number >> (8 * i) & 255);
}

std::string wav_file(const std::vector<float> &sound, int rate, bool loop, const std::vector<float> &right) {
	std::string bytes;
	const uint32_t ears = right.empty() ? 1 : 2, size = uint32_t(sound.size() * 2 * ears);
	bytes += "RIFF", put(bytes, 36 + size + (loop ? 68 : 0), 4), bytes += "WAVEfmt ";
	for (const auto &[number, wide] : std::initializer_list<std::pair<uint32_t, int>>{ { 16, 4 }, { 1, 2 }, { ears, 2 }, { uint32_t(rate), 4 }, { uint32_t(rate) * 2 * ears, 4 }, { 2 * ears, 2 }, { 16, 2 } })
		put(bytes, number, wide);
	bytes += "data", put(bytes, size, 4);
	for (size_t i = 0; i < sound.size(); i++)
		for (uint32_t ear = 0; ear < ears; ear++)
			put(bytes, uint16_t(int16_t(std::lround(std::clamp(ear ? right[i] : sound[i], -1.0f, 1.0f) * 32767))), 2);
	if (loop) {
		bytes += "smpl";
		for (uint32_t number : { 60u, 0u, 0u, 1000000000u / uint32_t(rate), 60u, 0u, 0u, 0u, 1u, 0u, 0u, 0u, 0u, uint32_t(sound.size() - 1), 0u, 0u })
			put(bytes, number, 4);
	}
	return bytes;
}

std::string pack_name(const EngineSpec &spec) {
	// One of one's own is always called the same, so what it is says more.
	const std::string from = spec.name.empty() || spec.name == "own" ? spec.about.substr(0, spec.about.find_first_of(",:")) : spec.name;
	std::string name;
	for (char c : from) {
		if (c >= 'A' && c <= 'Z')
			c = char(c - 'A' + 'a');
		if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
			name += c;
		else if (!name.empty() && name.back() != '_')
			name += '_';
	}
	while (!name.empty() && name.back() == '_')
		name.pop_back();
	return name.empty() ? "engine" : name.substr(0, 60);
}

std::vector<PackedFile> pack_papers(const EngineSpec &spec, const Heard &heard) {
	const bool recorded = heard.which == Sound::Recorded && heard.recordings > 0;
	std::string about = "Engine sounds made with Ngen, https://github.com/LordJTE/ngen\n\n" + spec.about + R"(

WHAT IS IN HERE
on_3000.wav is the engine at 3000 rpm with the gas pressed, and off_3000.wav without. There is one of each for
every step from idle to the limiter. Each file repeats without a seam.

HOW TO USE IT
1. Loop the files. Many programs see by themselves that they are loops. Switch looping on where yours doesn't,
   as in Unreal.
2. Play the two files around the revs of the car, each with the pitch at  rpm / rpm of the file.
3. Fade from one to the other as the revs move between them, and between on and off with the gas.

In Godot the node NgenLoops of Ngen's addon does all of this: give it this folder. In Unreal the component
Ngen Loops of the plugin does. engine.json is the engine itself, for the parts of Ngen that play it live.

The turbo, the tyres, the gears and the wind are not in these sounds.

MAY I USE IT?
Yes, in any game, also in one that you sell.
)";
	about += recorded ? "Put the text from CREDITS.txt in the credits of your game: other people recorded the echoes in\nthese sounds, and ask for that.\n" : "You don't have to credit anybody.\n";
	std::vector<PackedFile> files{ { "README.txt", about }, { "engine.json", to_json(spec) } };
	if (recorded) {
		static const char *const PLACES[] = { "a street", "a parking garage", "an underground station" };
		std::string thanks = "Put this in the credits of your game:\n\n";
		thanks += std::string("Echoes of ") + PLACES[int(heard.place)] + (heard.seat > 0 ? " and the inside of a car" : "") + R"(: MIT IR Survey by James Traer and Josh H. McDermott,
https://mcdermottlab.mit.edu/Reverb/IR_Survey.html
License: CC BY 4.0, https://creativecommons.org/licenses/by/4.0/
Changed: shortened, evened out, and mixed into the sound of a simulated engine.


A metal pipe recorded by newagesoup (https://freesound.org/s/369088/ and https://freesound.org/s/369086/) is in
these sounds too. It is CC0, so you may name it but don't have to.
)";
		files.push_back({ "CREDITS.txt", thanks });
	}
	return files;
}

static uint32_t checksum(const std::string &bytes) {
	static const std::array<uint32_t, 256> TABLE = [] {
		std::array<uint32_t, 256> table{};
		for (uint32_t i = 0; i < 256; i++) {
			uint32_t c = i;
			for (int bit = 0; bit < 8; bit++)
				c = c & 1 ? 0xEDB88320u ^ c >> 1 : c >> 1;
			table[i] = c;
		}
		return table;
	}();
	uint32_t sum = ~0u;
	for (char c : bytes)
		sum = TABLE[(sum ^ uint8_t(c)) & 255] ^ sum >> 8;
	return ~sum;
}

std::string zip_file(const std::string &folder, const std::vector<PackedFile> &files) {
	uint32_t day = 1 << 5 | 1, hour = 0; // The first of January 1980, where there is no clock.
	const std::time_t now = std::time(nullptr);
	if (const std::tm *t = std::localtime(&now); t && t->tm_year >= 80) {
		day = uint32_t((t->tm_year - 80) << 9 | (t->tm_mon + 1) << 5 | t->tm_mday);
		hour = uint32_t(t->tm_hour << 11 | t->tm_min << 5 | t->tm_sec / 2);
	}
	std::string bytes, list;
	for (const PackedFile &file : files) {
		const std::string name = folder + "/" + file.name;
		const uint32_t at = uint32_t(bytes.size()), size = uint32_t(file.bytes.size());
		std::string same; // What both the file and the list at the end say about it.
		put(same, 20, 2), put(same, 0, 2), put(same, 0, 2), put(same, hour, 2), put(same, day, 2);
		put(same, checksum(file.bytes), 4), put(same, size, 4), put(same, size, 4), put(same, uint32_t(name.size()), 2), put(same, 0, 2);
		put(bytes, 0x04034b50, 4), bytes += same + name + file.bytes;
		put(list, 0x02014b50, 4), put(list, 20, 2), list += same;
		put(list, 0, 2), put(list, 0, 2), put(list, 0, 2), put(list, 0, 4), put(list, at, 4), list += name;
	}
	const uint32_t at = uint32_t(bytes.size()), count = uint32_t(files.size());
	bytes += list;
	put(bytes, 0x06054b50, 4), put(bytes, 0, 4), put(bytes, count, 2), put(bytes, count, 2);
	put(bytes, uint32_t(list.size()), 4), put(bytes, at, 4), put(bytes, 0, 2);
	return bytes;
}

std::string pack_sounds(const EngineSpec &spec, const Heard &heard, const std::vector<Loop> &loops, int rate) {
	std::vector<PackedFile> files = pack_papers(spec, heard);
	for (const Loop &loop : loops)
		files.push_back({ loop.file, wav_file(loop.sound, rate, true) });
	return zip_file(pack_name(spec), files);
}

} // namespace ngen
