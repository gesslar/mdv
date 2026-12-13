#pragma once

#include <QString>

// The emoji font mdv ships: Twemoji (https://github.com/jdecked/twemoji), built
// by scripts/make-emoji-font.sh. Qt draws some emoji of Noto Color Emoji, the
// usual font on Linux, too small on a scaled display (flags above all), and
// Windows has fewer emoji than Twemoji, country flags among the missing.
//
// Not part of the macOS build, which keeps the system's emoji.
namespace EmojiFont {
// Make Qt use the font for emoji everywhere in the app. Text is unaffected, and
// an emoji the font lacks still comes from the system. Needs a QGuiApplication.
void install();

// The font's family name; empty if it could not be loaded.
QString family();
}  // namespace EmojiFont
