#ifndef _WIDGETS_H_
#define _WIDGETS_H_

#include <string>
#include <vector>

void RightAlignedText(const char *t, int w);
bool MenuItemWithCheckbox(const std::string &label, const std::string &shortcut, bool &selected, bool enabled = true);
bool TextFieldWithApply(const char *label, const char *hint, std::string &draft,
                        const std::string &saved, bool stacked, const char *&error,
                        const std::vector<std::string> *suggestions = nullptr);

#endif//_WIDGETS_H_
