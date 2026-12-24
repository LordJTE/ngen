#define MA_NO_ENCODING
#define MA_NO_DECODING
#define MA_NO_GENERATION
#define MA_NO_ENGINE
#define MA_NO_NODE_GRAPH
#define MA_NO_RESOURCE_MANAGER
#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>

#include "audio_worker.hpp"

namespace ngen {

AudioWorker::AudioWorker() : context(std::make_unique<ma_context>()), device(std::make_unique<ma_device>()) {}

AudioWorker::~AudioWorker() { stop(); }

bool AudioWorker::start(esim_handle_t *engine, bool silent) {
	stop();
	sim = engine;
	const ma_backend nowhere = ma_backend_null;
	ma_result fine = ma_context_init(silent ? &nowhere : nullptr, silent ? 1 : 0, nullptr, context.get());
	has_context = fine == MA_SUCCESS;
	if (has_context) {
		ma_device_config wanted = ma_device_config_init(ma_device_type_playback);
		wanted.playback.format = ma_format_f32;
		wanted.playback.channels = 1;
		wanted.sampleRate = RATE;
		wanted.periodSizeInMilliseconds = 10;
		wanted.periods = 3;
		wanted.performanceProfile = ma_performance_profile_low_latency;
		wanted.dataCallback = ask;
		wanted.pUserData = this;
		wanted.playback.pDeviceID = nullptr;
		fine = ma_device_init(context.get(), &wanted, device.get());
		has_device = fine == MA_SUCCESS;
		if (has_device)
			fine = ma_device_start(device.get());
	}
	if (fine == MA_SUCCESS)
		return true;
	problem = ma_result_description(fine);
	stop();
	return false;
}

void AudioWorker::stop() {
	if (has_device)
		ma_device_uninit(device.get());
	if (has_context)
		ma_context_uninit(context.get());
	has_device = has_context = false;
}

void AudioWorker::ask(ma_device *device, void *out, const void *, unsigned int frames) {
	AudioWorker &self = *static_cast<AudioWorker *>(device->pUserData);
	float *sound = static_cast<float *>(out);
	esim_render_audio(self.sim, sound, int32_t(frames));
	const float wanted = self.volume;
	unsigned at = self.at.load(std::memory_order_relaxed);
	for (unsigned i = 0; i < frames; i++) {
		self.seen[at++ % SEEN].store(sound[i], std::memory_order_relaxed);
		self.loud += (wanted - self.loud) * 0.002f;
		sound[i] *= self.loud;
	}
	self.at.store(at, std::memory_order_release);
}

void AudioWorker::look(std::array<float, SEEN> &to) const {
	const unsigned from = at.load(std::memory_order_acquire);
	for (unsigned i = 0; i < SEEN; i++)
		to[i] = seen[(from + i) % SEEN].load(std::memory_order_relaxed);
}

} // namespace ngen
