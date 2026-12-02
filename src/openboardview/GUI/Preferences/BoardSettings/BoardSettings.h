#ifndef _PREFERENCES_BOARDSETTINGS_H_
#define _PREFERENCES_BOARDSETTINGS_H_

#include "UI/Keyboard/KeyBindings.h"

#include "BackgroundImage.h"
#include "PDFFile.h"
#include "filesystem_impl.h"

#include <string>

namespace Preferences {

class BoardSettings {
private:
	bool shown = false;
	const KeyBindings &keybindings;
	Preferences::BackgroundImage backgroundImagePreferences;
	Preferences::PDFFile pdfFilePreferences;
	filesystem::path configPath;
	float testPadSize = 0.f;
	float testPadSizeDraft = 0.f;
	bool testPadSizeSaveFailed = false;

public:
	BoardSettings(const KeyBindings &keybindings, ::BackgroundImage &backgroundImage, ::PDFFile &pdfFile);

	void loadFromConfig(const filesystem::path &filepath);
	float singlePinTestPadOutlineSize() const { return testPadSize; }
	void menuItem();
	bool render();
};

} // namespace Preferences

#endif
