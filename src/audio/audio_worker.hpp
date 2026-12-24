// Plays the engine through the speakers. The sound card asks for the next bit of sound on a thread of
// its own, and that never waits for the window.
#pragma once
#include <array>
#include <atomic>
#include <memory>
#include <string>

#include "ngen/engine_sim.h"

struct ma_context;
struct ma_device;

namespace ngen {

class AudioWorker {
public:
	static constexpr int RATE = 48000;
	AudioWorker();
	~AudioWorker();
	// With silent it goes nowhere, for tests. False when there is no sound card, see problem.
	bool start(esim_handle_t *engine, bool silent);
	void stop();
	std::string problem;
	std::atomic<float> volume{ 0.8f };

	// The last sound, for a picture of it. The oldest comes first.
	static constexpr int SEEN = 4096;
	void look(std::array<float, SEEN> &to) const;

private:
	static void ask(ma_device *device, void *out, const void *in, unsigned int frames);
	esim_handle_t *sim = nullptr;
	std::unique_ptr<ma_context> context;
	std::unique_ptr<ma_device> device;
	bool has_context = false, has_device = false;
	float loud = 0; // The volume moves evenly, so that it doesn't crackle.
	std::array<std::atomic<float>, SEEN> seen{};
	std::atomic<unsigned> at{ 0 };
};

} // namespace ngen
