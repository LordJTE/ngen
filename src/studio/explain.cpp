#include "explain.hpp"

#include <cassert>
#include <cstring>

#include <imgui.h>

namespace ngen {

static const Explained ALL[] = {
#include "../explain.inc"
};

const Explained &explained(const char *key) {
	for (const Explained &each : ALL)
		if (!strcmp(each.key, key))
			return each;
	assert(!"nothing in explain.inc has this key");
	static const Explained nothing{ "", "", "" };
	return nothing;
}

static void words(const char *title, const char *now, const char *text) {
	// Some windows have no room around their edge, and the tooltip would do the same.
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 14, 10 });
	const bool open = ImGui::BeginItemTooltip();
	ImGui::PopStyleVar();
	if (!open)
		return;
	ImGui::PushTextWrapPos(ImGui::GetFontSize() * 20);
	if (title)
		ImGui::TextUnformatted(title);
	if (now) {
		ImGui::SameLine();
		ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_CheckMark));
		ImGui::TextUnformatted(now);
		ImGui::PopStyleColor();
	}
	ImGui::TextUnformatted(text);
	ImGui::PopTextWrapPos();
	ImGui::EndTooltip();
}

void explain(const char *key, const char *now) {
	const Explained &it = explained(key);
	words(it.title, now, it.text);
}

void explain_text(const char *text) { words(nullptr, nullptr, text); }

} // namespace ngen
