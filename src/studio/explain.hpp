// What the numbers and parts mean, in the words of src/explain.inc.
#pragma once

namespace ngen {

struct Explained {
	const char *key, *title, *text;
};

const Explained &explained(const char *key);
// Shows it while the mouse rests on what was drawn last. `now` is what the number is at the moment.
void explain(const char *key, const char *now = nullptr);
void explain_text(const char *text); // The same for words that are used once.

} // namespace ngen
