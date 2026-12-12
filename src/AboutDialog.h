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
};
