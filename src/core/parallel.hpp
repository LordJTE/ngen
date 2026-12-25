// Runs jobs on all cores, for work beside the sound: dyno sweeps and loudness tuning.
#pragma once
#include <algorithm>
#include <atomic>
#include <thread>
#include <vector>

#ifndef __EMSCRIPTEN__
#include <xmmintrin.h>
#endif

namespace ngen {

#ifdef __EMSCRIPTEN__
// A browser can't flush them, and gives a page one thread unless its server allows more.
inline unsigned _mm_getcsr() { return 0; }
inline void _mm_setcsr(unsigned) {}
#endif

// Numbers close to nothing are slow to work with, and nobody hears them. (FTZ and DAZ.)
inline void flush_denormals() {
	_mm_setcsr(_mm_getcsr() | 0x8040);
}

// Flushes them for as long as it lives, on a thread that belongs to somebody else.
class DenormalGuard {
public:
	DenormalGuard() : before(_mm_getcsr()) { flush_denormals(); }
	~DenormalGuard() { _mm_setcsr(before); }
	DenormalGuard(const DenormalGuard &) = delete;
	DenormalGuard &operator=(const DenormalGuard &) = delete;

private:
	unsigned before;
};

// Calls job(0) to job(count - 1), and returns when all are done. A job must not throw. One core stays free for
// the sound and the window, which would stutter without it.
template <class Job>
void parallel_for(int count, Job job) {
#ifdef __EMSCRIPTEN__
	for (int i = 0; i < count; i++)
		job(i);
#else
	const int workers = std::min(count, std::max(1, int(std::thread::hardware_concurrency()) - 1));
	std::atomic<int> next{ 0 };
	auto work = [&] {
		flush_denormals();
		for (int i = next++; i < count; i = next++)
			job(i);
	};
	std::vector<std::thread> threads;
	for (int i = 0; i < workers; i++)
		threads.emplace_back(work);
	for (std::thread &thread : threads)
		thread.join();
#endif
}

} // namespace ngen
