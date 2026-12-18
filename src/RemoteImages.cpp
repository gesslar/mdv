#include "RemoteImages.h"

#include <QAbstractTextDocumentLayout>
#include <QTextDocument>
#include <QTextFormat>
#include <QTextObjectInterface>
#include <QUrl>

namespace mdv {

namespace {

class LocalImages : public QObject, public QTextObjectInterface {
  Q_OBJECT
  Q_INTERFACES(QTextObjectInterface)

public:
  LocalImages(QTextObjectInterface *qt, QObject *parent)
      : QObject(parent), m_qt(qt) {}

  QSizeF intrinsicSize(QTextDocument *doc, int position,
                       const QTextFormat &format) override {
    if(refused(format)) return {0, 0};
    return m_qt->intrinsicSize(doc, position, format);
  }

  void drawObject(QPainter *painter, const QRectF &rect, QTextDocument *doc,
                  int position, const QTextFormat &format) override {
    if(!refused(format)) m_qt->drawObject(painter, rect, doc, position, format);
  }

private:
  static bool refused(const QTextFormat &format) {
    return namesAnotherMachine(format.toImageFormat().name());
  }

  QTextObjectInterface *m_qt;
};

}  // namespace

void refuseRemoteImages(QTextDocument *page) {
  QAbstractTextDocumentLayout *layout = page->documentLayout();
  QTextObjectInterface *qt = layout->handlerForObject(QTextFormat::ImageObject);
  if(!qt) return;
  layout->registerHandler(QTextFormat::ImageObject,
                          new LocalImages(qt, layout));
}

}  // namespace mdv

#include "RemoteImages.moc"
