#pragma once

#include <QHash>
#include <QString>
#include <Qt>

#include "UserContent.h"

// Loads a content theme JSON, resolves the structural QSS template against
// it (plus font values from QSettings), and exposes the final stylesheet
// for setDefaultStyleSheet on a QTextDocument.
//
// Placeholder syntax inside the template is `@{key}`. The resolver routes
// keys to one of three sources based on prefix:
//   fonts.*     → QSettings (e.g. fonts/prose, fonts/mono.size)
//   spacing.*   → the active theme's "spacing" section
//   <other>     → the active theme's "colors" section
//
// One global ContentTheme is exposed via active(); DocumentView constructs
// apply its qss() to their QTextDocument.
class ContentTheme {
public:
  ContentTheme() = default;

  // Load a theme bundled in the qrc by name. Looks at
  // :/themes/<name>.content.json. Returns true on success.
  bool loadBundled(const QString &name);

  // Load a theme from an arbitrary path on disk.
  bool loadFile(const QString &path);

  // Re-read the currently-selected theme name from QSettings and reload the
  // JSON. Runs at startup and whenever Preferences or the system colour
  // scheme changes. A setting that names an imported theme whose file is gone
  // (deleted outside mdv) is first reset to its default (see
  // forgetMissingThemes for when), exactly as deleting
  // it in Preferences would have done.
  void reload();

  // The three settings that name a theme, and the bundled theme each one
  // means when it is unset or its theme has gone: "theme/content" (the manual
  // choice) and "theme/light" → suit-and-tie, "theme/dark" → tuxedo. Bundled
  // themes can't be deleted, so these always exist — and a dark slot never
  // falls back to a light theme.
  static QStringList themeSettingKeys();
  static QString defaultThemeFor(const QString &settingsKey);

  // Whether the theme goes by the system's light or dark scheme
  // ("theme/followSystem"). It does until the reader says otherwise.
  static bool followsSystem();

  // The setting that names the theme for a colour scheme when following the
  // system: "theme/dark" for dark, "theme/light" for light and for a system
  // that doesn't say.
  static QString followedSettingFor(Qt::ColorScheme scheme);

  // Point any theme setting whose imported theme file no longer exists back at
  // its default (see defaultThemeFor). Returns true if anything was rewritten.
  // A file that exists but won't parse is left alone: that is a theme being
  // edited, not one that was removed.
  //
  // Only for the default content folder. One the user chose can be on a drive
  // or a share that comes and goes, and nothing tells "deleted" from "not here
  // now" for certain. There, a missing theme stays chosen until the user picks
  // another or deletes it in Preferences.
  static bool forgetMissingThemes();

  // The functions below look in the content folder in use, unless given
  // another one. Preferences does that to show a folder before it is applied.

  // All selectable theme ids. Bundled ids first (walks :/themes/), then any
  // user-imported ids whose stem doesn't shadow a bundled one (walks
  // userThemesDir()). Each group is sorted; the .content.json suffix is
  // stripped.
  static QStringList
  availableThemes(const QString &contentDir = UserContent::dir());

  // The human-readable "name" field from a theme's JSON (e.g. "Blackboard"
  // for the "blackboard" id), resolving bundled or user themes. Falls back
  // to the id verbatim if the JSON is missing or doesn't set a name.
  static QString displayNameFor(const QString &id,
                                const QString &contentDir = UserContent::dir());

  // The "type" field ("light" or "dark") from a theme's JSON, bundled or
  // user. Empty if unset. Used to bucket themes into the light/dark pickers.
  static QString typeFor(const QString &id,
                         const QString &contentDir = UserContent::dir());

  // True if <id> is a bundled (qrc) theme. Bundled themes are read-only:
  // they cannot be imported over or deleted.
  static bool isBundled(const QString &id);

  // User-space themes directory (created lazily on import): "themes" inside
  // the user's content folder (see UserContent.h).
  static QString userThemesDir(const QString &contentDir = UserContent::dir());

  // Absolute path of a user theme's JSON file, whether or not it exists.
  static QString userThemePath(const QString &id,
                               const QString &contentDir = UserContent::dir());

  // Copy a theme JSON from srcPath into userThemesDir(), normalizing its
  // name to <id>.content.json. Validates that it parses as a theme object
  // with a non-empty "colors" section and that its id doesn't collide with
  // a bundled theme. On success returns true and sets *outId to the imported
  // id; on failure returns false and sets *error to a user-facing message.
  // Overwrites an existing user theme of the same id.
  static bool importThemeFile(const QString &srcPath, QString *outId,
                              QString *error,
                              const QString &contentDir = UserContent::dir());

  // Delete a user theme by id. No-op returning false for bundled ids.
  static bool removeUserTheme(const QString &id,
                              const QString &contentDir = UserContent::dir());

  // Resolved stylesheet ready for QTextDocument::setDefaultStyleSheet.
  QString qss() const;

  // Individual accessors — useful for the KSyntaxHighlighting Theme
  // adapter we'll add later.
  QString color(const QString &key) const;
  QString spacing(const QString &key) const;

  // A color exactly as the stylesheet gets it: alpha reordered for Qt, and
  // block backgrounds flattened onto the page color. For widgets that have to
  // match what the document paints.
  QString renderedColor(const QString &key) const { return resolveKey(key); }
  // Process-wide active theme. Loads the chosen theme on first call.
  QString name() const { return m_name; }
  QString type() const { return m_type; }

  // Process-wide active theme. Lazily loads "blackboard" on first call.
  static ContentTheme &active();

private:
  QString resolveKey(const QString &key) const;
  static QString fontValue(const QString &key);

  QString m_name;
  QString m_type;
  QHash<QString, QString> m_colors;
  QHash<QString, QString> m_spacing;
  QHash<QString, QString> m_weights;
};
