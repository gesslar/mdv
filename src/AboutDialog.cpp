#include "AboutDialog.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

const char *AboutDialog::repositoryUrl() {
  return "https://github.com/gesslar/mdv";
}

const char *AboutDialog::homePageUrl() { return "https://m-d-v.app"; }

const char *AboutDialog::noticesPath() { return ":/help/third-party.md"; }

AboutDialog::AboutDialog(QWidget *parent) : QDialog(parent) {
  setWindowTitle(tr("About mdv"));

  const QString repo = QString::fromLatin1(repositoryUrl());

  auto *icon = new QLabel(this);
  icon->setPixmap(
      QIcon(QStringLiteral(":/icons/mdv.png")).pixmap(QSize(64, 64)));
  icon->setAlignment(Qt::AlignTop);

  const QString link = QStringLiteral("<a href=\"%1\">%2</a>");
  auto *heading = new QLabel(
      QStringLiteral("<span style='font-size:large; font-weight:600'>mdv</span>"
                     "<br>%1<br>%2<br>%3")
          .arg(tr("Version %1").arg(QCoreApplication::applicationVersion()),
               tr("A fast, minimal desktop Markdown viewer."),
               link.arg(QString::fromLatin1(homePageUrl()),
                        QStringLiteral("m-d-v.app"))),
      this);
  heading->setObjectName(QStringLiteral("aboutHeading"));
  heading->setOpenExternalLinks(true);
  heading->setTextInteractionFlags(Qt::TextBrowserInteraction);

  auto *details = new QLabel(
      QStringLiteral("<p>%1</p><p>%2</p><p>%3</p>")
          .arg(
              tr("Released under the %1 license.")
                  .arg(link.arg(repo + QStringLiteral("/blob/main/LICENSE.txt"),
                                QStringLiteral("0BSD"))),
              tr("Available for Windows (installer and Microsoft Store), "
                 "macOS (disk image) and Linux (Flatpak, AppImage, .deb and "
                 ".rpm)."),
#ifdef Q_OS_MACOS
              tr("Built with Qt %1, md4c, rapidyaml, KSyntaxHighlighting and "
                 "Codicons.")
#else
              tr("Built with Qt %1, md4c, rapidyaml, KSyntaxHighlighting and "
                 "Codicons. Emoji by Twemoji, licensed under CC BY 4.0 and "
                 "converted to a font.")
#endif
                  .arg(QString::fromLatin1(qVersion()))),
      this);
  details->setObjectName(QStringLiteral("aboutDetails"));
  details->setWordWrap(true);
  details->setOpenExternalLinks(true);
  details->setTextInteractionFlags(Qt::TextBrowserInteraction);

  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  auto *github =
      buttons->addButton(tr("View on &GitHub"), QDialogButtonBox::ActionRole);
  github->setObjectName(QStringLiteral("viewOnGitHub"));
  connect(github, &QPushButton::clicked, this, [repo] {
    QDesktopServices::openUrl(QUrl(repo));
  });
  // The page opens in the window behind, so the dialog gets out of its way.
  auto *notices = buttons->addButton(tr("Third-party &notices"),
                                     QDialogButtonBox::ActionRole);
  notices->setObjectName(QStringLiteral("thirdPartyNotices"));
  connect(notices, &QPushButton::clicked, this, [this] {
    m_noticesAsked = true;
    accept();
  });
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  // Enter closes. Qt would make the first button added after it the default,
  // and whichever of the others has the focus after that.
  github->setAutoDefault(false);
  notices->setAutoDefault(false);
  QPushButton *closeButton = buttons->button(QDialogButtonBox::Close);
  closeButton->setDefault(true);
  closeButton->setFocus();

  auto *top = new QHBoxLayout;
  top->addWidget(icon);
  top->addSpacing(12);
  top->addWidget(heading, 1);

  auto *layout = new QVBoxLayout(this);
  layout->addLayout(top);
  layout->addWidget(details);
  layout->addWidget(buttons);
  // Size to the content: a fixed width with word-wrapped text clips the last
  // lines at larger font sizes, so give the text a width to wrap at and let
  // the layout fix the dialog's size from the height that needs.
  details->setMinimumWidth(details->fontMetrics().averageCharWidth() * 56);
  layout->setSizeConstraint(QLayout::SetFixedSize);
}
