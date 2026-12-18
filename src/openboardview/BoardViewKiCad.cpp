#include "platform.h"
#include "BoardView.h"
#include "GUI/DPI.h"
#include "KiCadSymbol.h"
#include "imgui/misc/cpp/imgui_stdlib.h"

#include <SDL.h>
#include <cmath>
#include <fstream>
#include <mutex>
#include <set>
#include <system_error>
#include <thread>

#ifdef _WIN32
#include <process.h>
#else
#include <cerrno>
#include <cstring>
#include <spawn.h>
#include <sys/wait.h>
extern char **environ;
#endif

struct KiCadExportDialog {
	struct JobState {
		std::mutex mutex;
		bool done = false;
		bool ok = false;
		std::string result;
	};
	KiCadSymbol symbol;
	std::string folder, validation, status;
	float zoom = 1.f;
	std::shared_ptr<JobState> job;
	bool exported = false;
};

namespace {
bool IsReference(const std::string &s) {
	auto n = s.find_first_of("0123456789");
	return n != s.npos && n > 0 && s.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz") == n &&
	       s.find_first_not_of("0123456789", n) == s.npos;
}

void BuildPreview(KiCadExportDialog &dialog, const Component &part, const BoardState &state) {
	auto &s = dialog.symbol;
	s.value = part.PartNumber();
	if (s.value.empty()) s.value = part.ic_name.empty() ? part.name : part.ic_name;
	s.reference = IsReference(part.name) ? part.name : IsReference(part.original_name) ? part.original_name : "U1";
	if (s.value.empty()) s.value = s.reference;
	const int rows = static_cast<int>((part.pins.size() + 1) / 2);
	s.height = rows + 1;
	std::set<std::string> numbers;
	float columns[2] = {}, maxNumber = 0.f;
	for (const auto &ptr : part.pins) {
		const auto &pin = *ptr;
		const auto &owner = pin.original_component_name.empty() ? part.original_name : pin.original_component_name;
		const bool usePadName = pin.number == pin.original_number && !pin.name.empty() &&
		                        (pin.use_board_pad_name || pin.number.empty());
		std::string number = usePadName ? pin.name : pin.number;
		const auto function = state.pinFunctions.find(owner + ":" + pin.original_number);
		std::string name;
		if (function != state.pinFunctions.end()) name = function->second;
		if (name.empty() && !pin.use_board_pad_name && pin.name != number && pin.name != pin.original_number) name = pin.name;
		if (name.empty() && pin.net && (pin.net->name != "UNCONNECTED" || pin.net->original_name != "UNCONNECTED"))
			name = pin.net->name;
		// KiCad converts spaces in pin identifiers to underscores on load.
		std::replace(name.begin(), name.end(), ' ', '_');
		std::replace(number.begin(), number.end(), ' ', '_');
		if (number.empty()) dialog.validation = "A pad has no number. Assign its pin number before exporting.";
		else if (!numbers.insert(number).second) dialog.validation = "Duplicate pad number " + number + ". Give each pad a unique number before exporting.";
		const int index = static_cast<int>(s.pins.size());
		const bool right = index >= rows;
		s.pins.push_back({number, name, 0, 1 + (right ? index - rows : index), right});
		columns[right] = std::max(columns[right], ImGui::CalcTextSize(name.c_str()).x);
		maxNumber = std::max(maxNumber, ImGui::CalcTextSize(number.c_str()).x);
	}
	if (s.pins.empty()) dialog.validation = "This IC has no pads to export.";
	// Allow room for KiCad's stroke font as well as the preview font.
	const float grid = ImGui::GetFontSize() * 1.5f;
	s.width = 2 * std::max(4, static_cast<int>(std::ceil((columns[0] + columns[1]) / grid / 2)) + 2);
	s.pinLength = std::max(2, static_cast<int>(std::ceil(maxNumber / grid)) + 1);
	for (auto &p : s.pins) p.x = p.right ? s.width + s.pinLength : -s.pinLength;
}

void DrawPreview(const KiCadExportDialog &dialog) {
	const auto &s = dialog.symbol;
	const float font = ImGui::GetFontSize() * dialog.zoom, grid = 2.f * font;
	const float textWidth = std::max(ImGui::CalcTextSize(s.reference.c_str()).x, ImGui::CalcTextSize(s.value.c_str()).x) * dialog.zoom;
	const float width = std::max(grid * (s.width + 2 * s.pinLength), textWidth) + 2 * grid;
	const float height = (s.height + 5) * grid;
	auto origin = ImGui::GetCursorScreenPos();
	origin.x += (std::max(ImGui::GetContentRegionAvail().x, width) - grid * s.width) / 2;
	origin.y += 3 * grid;
	auto pos = [&](float x, float y) { return ImVec2(origin.x + grid * x, origin.y + grid * y); };
	auto draw = ImGui::GetWindowDrawList();
	const ImU32 ink = IM_COL32(116, 40, 42, 255), label = IM_COL32(16, 89, 89, 255);
	auto text = [&](const std::string &str, float x, float y, float align, ImU32 color) {
		auto at = pos(x, y);
		at.x -= ImGui::CalcTextSize(str.c_str()).x * dialog.zoom * align;
		at.y -= font / 2;
		draw->AddText(ImGui::GetFont(), font, at, color, str.c_str());
	};
	ImGui::Dummy(ImVec2(width, height));
	draw->AddRectFilled(pos(0, 0), pos(s.width, s.height), IM_COL32(255, 250, 196, 255));
	draw->AddRect(pos(0, 0), pos(s.width, s.height), ink);
	text(s.reference, s.width / 2.f, -2, .5f, label);
	text(s.value, s.width / 2.f, -1, .5f, label);
	for (const auto &p : s.pins) {
		const float y = pos(0, p.y).y;
		if (y + grid < draw->GetClipRectMin().y || y - grid > draw->GetClipRectMax().y) continue;
		const float edge = p.right ? s.width : 0;
		draw->AddLine(pos(p.x, p.y), pos(edge, p.y), ink);
		draw->AddCircle(pos(p.x, p.y), std::max(1.5f, grid * .08f), ink);
		text(p.number, (p.x + edge) / 2, p.y - .33f, .5f, ink);
		text(p.name, edge + (p.right ? -.5f : .5f), p.y, p.right ? 1.f : 0.f, label);
	}
}

int RunHelper(const filesystem::path &script, const filesystem::path &folder) {
#ifdef _WIN32
	const auto scriptArg = L"\"" + script.wstring() + L"\"";
	const auto folderArg = L"\"" + folder.wstring() + L"\"";
	return static_cast<int>(_wspawnlp(_P_WAIT, L"python.exe", L"python.exe", scriptArg.c_str(), folderArg.c_str(), nullptr));
#else
	std::string scriptArg = script.string(), folderArg = folder.string();
	char program[] = "python3";
	char *args[] = {program, &scriptArg[0], &folderArg[0], nullptr};
	pid_t pid;
	int error = posix_spawnp(&pid, program, nullptr, nullptr, args, environ);
	if (error) throw std::runtime_error(std::string("Could not launch python3: ") + std::strerror(error));
	int status;
	while (waitpid(pid, &status, 0) == -1) {
		if (errno != EINTR) throw std::runtime_error("Could not wait for the KiCad exporter.");
	}
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

std::string Export(const KiCadSymbol &symbol, const std::string &parent) {
	char *base = SDL_GetBasePath();
	if (!base) throw std::runtime_error(SDL_GetError());
	auto script = filesystem::u8path(base) / "kicad_export.py";
	SDL_free(base);
	if (!filesystem::is_regular_file(script)) throw std::runtime_error("Could not locate " + script.u8string());
	auto root = filesystem::absolute(filesystem::u8path(parent));
	if (!filesystem::is_directory(root)) throw std::runtime_error("Choose an existing export folder.");
	const std::string stem = "KiCad-" + symbol.reference;
	auto dir = root / stem;
	for (int n = 2; !filesystem::create_directory(dir); ++n) dir = root / (stem + "-" + std::to_string(n));
	const auto request = dir / "request.json", result = dir / "result.txt";
	try {
		ofstream file(request, std::ios::binary);
		file.exceptions(std::ios::badbit | std::ios::failbit);
		symbol.Write(file);
		file.close();
		int code = RunHelper(script, dir);
		ifstream response(result, std::ios::binary);
		std::string message((std::istreambuf_iterator<char>(response)), {});
		response.close();
		std::error_code ec;
		filesystem::remove(result, ec);
		if (code || message.empty()) throw std::runtime_error(message.empty() ? "Could not run the KiCad exporter. Check your Python 3 installation." : message);
		filesystem::remove(request, ec);
		return message + "\n" + dir.u8string();
	} catch (const std::exception &e) {
		std::error_code ec;
		filesystem::remove(request, ec);
		// Remove only an empty directory. A completed library remains usable after a launch failure.
		filesystem::remove(dir, ec);
		throw std::runtime_error(std::string(e.what()) + "\n" + dir.u8string());
	}
}
} // namespace

void BoardView::ShowKiCadExportControl(const Component &part) {
	auto &dialog = m_componentInfo.kicad;
	const char *title = "Export to KiCad";
	if (ImGui::Button(title)) {
		dialog = std::make_shared<KiCadExportDialog>();
		BuildPreview(*dialog, part, m_boardState);
		dialog->folder = filesystem::u8path(m_lastFileOpenName).parent_path().u8string();
		if (dialog->folder.empty()) dialog->folder = ".";
		ImGui::OpenPopup(title);
	}
	if (!dialog) return;
	const auto display = ImGui::GetIO().DisplaySize;
	ImGui::SetNextWindowSize({std::min(DPIF(720), display.x * .94f), std::min(DPIF(600), display.y * .9f)}, ImGuiCond_Appearing);
	if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_NoSavedSettings)) return;
	if (dialog->job) {
		std::lock_guard<std::mutex> lock(dialog->job->mutex);
		if (dialog->job->done) {
			dialog->status = dialog->job->result;
			dialog->exported = dialog->job->ok;
			dialog->job.reset();
		}
	}
	const bool jobRunning = static_cast<bool>(dialog->job);
	ImGui::Text("%s   ·   %zu pins", part.name.c_str(), dialog->symbol.pins.size());
	ImGui::SameLine();
	ImGui::SetNextItemWidth(DPIF(140));
	ImGui::SliderFloat("Zoom", &dialog->zoom, .25f, 2.f, "%.2fx");
	const float footer = ImGui::GetFrameHeightWithSpacing() * 2 + ImGui::GetTextLineHeightWithSpacing() * 3;
	ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(249, 248, 240, 255));
	if (ImGui::BeginChild("##symbol", {0, std::max(DPIF(70), ImGui::GetContentRegionAvail().y - footer)}, true, ImGuiWindowFlags_HorizontalScrollbar))
		DrawPreview(*dialog);
	ImGui::EndChild();
	ImGui::PopStyleColor();
	ImGui::BeginDisabled(jobRunning || dialog->exported);
	ImGui::InputText("Export folder", &dialog->folder);
	ImGui::BeginDisabled(!dialog->validation.empty() || dialog->folder.empty());
	if (ImGui::Button("Export and open in KiCad")) {
		const auto symbol = dialog->symbol;
		const auto folder = dialog->folder;
		auto state = std::make_shared<KiCadExportDialog::JobState>();
		try {
			std::thread([symbol, folder, state]() {
				struct WakeOnExit {
					~WakeOnExit() {
						SDL_Event wake{};
						wake.type = SDL_USEREVENT;
						SDL_PushEvent(&wake);
					}
				} notify;
				std::string output;
				bool ok = false;
				try {
					output = Export(symbol, folder);
					ok = true;
				} catch (const std::exception &e) {
					output = e.what();
				}
				std::lock_guard<std::mutex> lock(state->mutex);
				state->result = std::move(output);
				state->ok = ok;
				state->done = true;
			}).detach();
			dialog->job = std::move(state);
			dialog->status = "Exporting…";
		} catch (const std::system_error &e) {
			dialog->status = e.what();
		}
	}
	ImGui::EndDisabled();
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(jobRunning);
	if (ImGui::Button("Close")) ImGui::CloseCurrentPopup();
	ImGui::EndDisabled();
	ImGui::TextWrapped("%s", dialog->validation.empty() ? dialog->status.c_str() : dialog->validation.c_str());
	ImGui::EndPopup();
}
