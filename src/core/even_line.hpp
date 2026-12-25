// A bent line through measured points, for the dyno. It has no corners, and unlike most of its kind it never
// goes higher or lower than the points beside it, so no peak shows that wasn't measured.
#pragma once
#include <algorithm>
#include <cstddef>

namespace ngen {

// How steep the line is at a point, from how steep it is on the way there and on the way out. Fritsch and
// Butland's mean: level at every top and bottom.
inline double even_slope(double wide_in, double in, double wide_out, double out) {
	if (in * out <= 0)
		return 0;
	const double a = 2 * wide_out + wide_in, b = wide_out + 2 * wide_in;
	return (a + b) / (a / in + b / out);
}

// The line between the points i and i + 1 of count, at x. x_of and y_of give each point; x has to go up.
template <class X, class Y>
double even_line(X x_of, Y y_of, size_t count, size_t i, double x) {
	auto wide = [&](size_t k) { return x_of(k + 1) - x_of(k); };
	auto steep = [&](size_t k) { return (y_of(k + 1) - y_of(k)) / wide(k); };
	const double w = wide(i), here = steep(i), t = std::clamp((x - x_of(i)) / w, 0.0, 1.0);
	const double first = i > 0 ? even_slope(wide(i - 1), steep(i - 1), w, here) : here;
	const double last = i + 2 < count ? even_slope(w, here, wide(i + 1), steep(i + 1)) : here;
	const double back = 1 - t;
	return y_of(i) * back * back * (1 + 2 * t) + y_of(i + 1) * t * t * (3 - 2 * t) + w * t * back * (first * back - last * t);
}

} // namespace ngen
