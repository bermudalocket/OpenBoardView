#include "platform.h" // Should be kept first
#include "Board.h"
#include "BoardView.h"
#include "GUI/DPI.h"
#include "GUI/Fonts.h"
#include "Renderers/Renderers.h"
#include "filesystem_impl.h"

#include <SDL.h>
#include <glad/glad.h>
#include <imgui/imgui.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

bool WritePpm(const char *path, int w, int h, const std::vector<unsigned char> &rgba) {
	FILE *f = std::fopen(path, "wb");
	if (!f) return false;
	std::fprintf(f, "P6\n%d %d\n255\n", w, h);
	std::vector<unsigned char> row(static_cast<size_t>(w) * 3);
	for (int y = h - 1; y >= 0; --y) {
		const unsigned char *src = rgba.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 4;
		for (int x = 0; x < w; ++x) {
			row[static_cast<size_t>(x) * 3 + 0] = src[static_cast<size_t>(x) * 4 + 0];
			row[static_cast<size_t>(x) * 3 + 1] = src[static_cast<size_t>(x) * 4 + 1];
			row[static_cast<size_t>(x) * 3 + 2] = src[static_cast<size_t>(x) * 4 + 2];
		}
		std::fwrite(row.data(), 1, row.size(), f);
	}
	std::fclose(f);
	return true;
}

struct Options {
	const char *boardPath = nullptr;
	const char *outPath = nullptr;
	const char *configPath = nullptr;
	std::string theme = "dark";
	std::string scene = "board";
	std::string refdes = "R101";
	int width = 1280;
	int height = 960;
	int frames = 6;
};

void PrintUsage(const char *argv0) {
	std::fprintf(stderr,
	    "Usage: %s --board <path> --out <path.ppm> [options]\n"
	    "Options:\n"
	    "  --width <int>     Framebuffer width (default: 1280)\n"
	    "  --height <int>    Framebuffer height (default: 960)\n"
	    "  --theme <name>    Theme: dark or light (default: dark)\n"
	    "  --config <path>   Optional obv.conf to load before ConfigParse()\n"
	    "  --scene <name>    Scene: board, quick-edit, quick-edit-component (default: board)\n"
	    "  --refdes <name>   Target component refdes for quick-edit* (default: R101)\n"
	    "  --frames <int>    Warm-up frames before capture (default: 6)\n",
	    argv0);
}

bool ParseArgs(int argc, char **argv, Options &opt) {
	for (int i = 1; i < argc; ++i) {
		const char *arg = argv[i];
		auto next = [&]() -> const char * {
			if (i + 1 >= argc) {
				std::fprintf(stderr, "Missing value for %s\n", arg);
				return nullptr;
			}
			return argv[++i];
		};

		if (std::strcmp(arg, "--board") == 0) {
			if (!(opt.boardPath = next())) return false;
		} else if (std::strcmp(arg, "--out") == 0) {
			if (!(opt.outPath = next())) return false;
		} else if (std::strcmp(arg, "--config") == 0) {
			if (!(opt.configPath = next())) return false;
		} else if (std::strcmp(arg, "--theme") == 0) {
			const char *v = next();
			if (!v) return false;
			opt.theme = v;
		} else if (std::strcmp(arg, "--scene") == 0) {
			const char *v = next();
			if (!v) return false;
			opt.scene = v;
		} else if (std::strcmp(arg, "--refdes") == 0) {
			const char *v = next();
			if (!v) return false;
			opt.refdes = v;
		} else if (std::strcmp(arg, "--width") == 0) {
			const char *v = next();
			if (!v) return false;
			opt.width = std::atoi(v);
		} else if (std::strcmp(arg, "--height") == 0) {
			const char *v = next();
			if (!v) return false;
			opt.height = std::atoi(v);
		} else if (std::strcmp(arg, "--frames") == 0) {
			const char *v = next();
			if (!v) return false;
			opt.frames = std::atoi(v);
		} else if (std::strcmp(arg, "-h") == 0 || std::strcmp(arg, "--help") == 0) {
			PrintUsage(argv[0]);
			std::exit(0);
		} else {
			std::fprintf(stderr, "Unknown argument: %s\n", arg);
			return false;
		}
	}

	if (!opt.boardPath || !opt.outPath) {
		PrintUsage(argv[0]);
		return false;
	}
	if (opt.width <= 0 || opt.height <= 0 || opt.frames < 1) {
		std::fprintf(stderr, "Invalid width, height, or frames value\n");
		return false;
	}
	if (opt.theme != "dark" && opt.theme != "light") {
		std::fprintf(stderr, "Invalid --theme '%s' (expected 'dark' or 'light')\n", opt.theme.c_str());
		return false;
	}
	if (opt.scene != "board" && opt.scene != "quick-edit" && opt.scene != "quick-edit-component") {
		std::fprintf(stderr, "Invalid --scene '%s' (expected board, quick-edit, or quick-edit-component)\n", opt.scene.c_str());
		return false;
	}
	return true;
}

std::shared_ptr<Component> FindTargetComponent(BoardView &app, const std::string &refdes) {
	if (!app.m_board) return nullptr;
	for (const auto &c : app.m_board->Components()) {
		if (c && c->name == refdes) return c;
	}
	for (const auto &c : app.m_board->Components()) {
		if (c && !c->name.empty()) return c;
	}
	return nullptr;
}

} // namespace

int main(int argc, char **argv) {
	Options opt;
	if (!ParseArgs(argc, argv, opt)) return 1;

	if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
		std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
		return 1;
	}

	// Hidden non-HiDPI window so framebuffer matches W x H 1:1.
	const uint32_t flags = SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN;
	SDL_Window *window = SDL_CreateWindow(
	    "OBV Headless Capture", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, opt.width, opt.height, flags);
	if (!window) {
		std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
		SDL_Quit();
		return 1;
	}

	ImGui::CreateContext();
	if (!Renderers::initBestRenderer(Renderers::Renderer::OPENGL3, window)) {
		std::fprintf(stderr, "initBestRenderer failed\n");
		ImGui::DestroyContext();
		SDL_DestroyWindow(window);
		SDL_Quit();
		return 1;
	}

	ImGuiIO &io = ImGui::GetIO();
	io.IniFilename = nullptr;
	io.DisplaySize = ImVec2(static_cast<float>(opt.width), static_cast<float>(opt.height));
	setDisplayScale(1.0f);

	BoardView app{};
	if (opt.configPath) {
		app.obvconfig.Load(filesystem::u8path(opt.configPath), false);
	}
	app.obvconfig.WriteStr("colorTheme", opt.theme.c_str());
	app.ConfigParse();
	app.UpdateBoardSurface(ImVec2(static_cast<float>(opt.width), static_cast<float>(opt.height)));

	Fonts fonts;
	fonts.load(app.config.fontName);

	// Create offscreen FBO matching W x H.
	GLuint fbo = 0, tex = 0;
	glGenFramebuffers(1, &fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glGenTextures(1, &tex);
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, opt.width, opt.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
		std::fprintf(stderr, "FBO incomplete\n");
		return 1;
	}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);

	// Frame 0: load the board and run initial update.
	Renderers::current->initFrame();
	ImGui::NewFrame();
	if (app.LoadFile(filesystem::u8path(opt.boardPath)) != 0 || !app.m_board) {
		std::fprintf(stderr, "Failed to load board: %s\n", opt.boardPath);
		return 1;
	}
	app.Update();
	ImGui::Render();

	// Scene setup.
	if (opt.scene == "quick-edit" || opt.scene == "quick-edit-component") {
		auto targetComp = FindTargetComponent(app, opt.refdes);
		if (!targetComp) {
			std::fprintf(stderr, "No component found in board\n");
			return 1;
		}
		if (opt.scene == "quick-edit" && !targetComp->pins.empty() && targetComp->pins[0]) {
			const auto &pin = targetComp->pins[0];
			const ImVec2 scr = app.CoordToScreen(pin->position.x, pin->position.y);
			app.OpenBoardContextMenu(scr);
			if (!app.m_contextMenu.component) {
				app.OpenComponentContextMenu(targetComp, BoardView::ComponentEditorFocus::Default);
			}
		} else {
			app.OpenComponentContextMenu(targetComp, BoardView::ComponentEditorFocus::Default);
		}
		std::fprintf(stderr, "Scene=%s target=%s pin=%s net=%s theme=%s\n",
		    opt.scene.c_str(),
		    targetComp->name.c_str(),
		    app.m_contextMenu.pinNumber.c_str(),
		    app.m_contextMenu.netName.c_str(),
		    opt.theme.c_str());
	} else {
		std::fprintf(stderr, "Scene=%s theme=%s\n", opt.scene.c_str(), opt.theme.c_str());
	}

	// Warm-up frames so ImGui finishes popup auto-sizing and layout.
	for (int i = 0; i < opt.frames; ++i) {
		io.DisplaySize = ImVec2(static_cast<float>(opt.width), static_cast<float>(opt.height));
		Renderers::current->initFrame();
		ImGui::NewFrame();
		app.Update();
		ImGui::Render();
	}

	// Render final frame into offscreen FBO and read pixels.
	const ImVec4 clear_color = ImColor(app.m_colors.backgroundColor);
	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glViewport(0, 0, opt.width, opt.height);
	glClearColor(clear_color.x, clear_color.y, clear_color.z, clear_color.w);
	glClear(GL_COLOR_BUFFER_BIT);
	Renderers::current->renderDrawData();

	std::vector<unsigned char> pixels(static_cast<size_t>(opt.width) * static_cast<size_t>(opt.height) * 4);
	glReadPixels(0, 0, opt.width, opt.height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
	glBindFramebuffer(GL_FRAMEBUFFER, 0);

	if (!WritePpm(opt.outPath, opt.width, opt.height, pixels)) {
		std::fprintf(stderr, "Failed to write PPM: %s\n", opt.outPath);
		return 1;
	}
	std::fprintf(stderr, "Saved %dx%d PPM to %s\n", opt.width, opt.height, opt.outPath);

	glDeleteTextures(1, &tex);
	glDeleteFramebuffers(1, &fbo);
	Renderers::current->shutdown();
	ImGui::DestroyContext();
	SDL_DestroyWindow(window);
	SDL_Quit();
	return 0;
}
