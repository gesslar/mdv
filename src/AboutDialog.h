#pragma once

#include <QDialog>

// File → About mdv: the version, what mdv is, its licence, where to get it,
// and what it's built on, with a button to the repository.
class AboutDialog : public QDialog {
  Q_OBJECT

public:
  explicit AboutDialog(QWidget *parent = nullptr);

  // The repository the dialog links to and "View on GitHub" opens.
  static const char *repositoryUrl();

  // mdv's website, linked under its description.
  static const char *homePageUrl();

  // THIRDPARTY.md, carried inside mdv: what it is built on, with the license
  // texts those components ask to be passed on with every copy.
  static const char *noticesPath();

  // Whether the dialog was closed by its "Third-party notices" button, for
  // the window to open that page.
  bool noticesAsked() const { return m_noticesAsked; }

private:
  bool m_noticesAsked = false;
};
