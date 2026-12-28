// The QML module Entropy.Pictures: image://once/PATH is the picture at PATH, held by the graphics card alone. Qt keeps its own
// copy of every picture that is shown, 14 MB for the numbers of one moving wallpaper. Here the copy goes once the card has it,
// and whoever asks again (another window, a card that lost it) has the file read again.
// Card.software says after the first such picture whether there is a card at all, or the processor draws in its place.
#include <QImageReader>
#include <QMetaObject>
#include <QMutex>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickImageProvider>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <atomic>
#include <memory>
#include <utility>

class Card final : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool software MEMBER software_ NOTIFY softwareChanged)
 public:
  static Card& the() {
    static Card card;
    return card;
  }
  // In the thread that draws WINDOW, while it can be asked.
  void look(QQuickWindow* window) {
    if (looked_.exchange(true)) return;
    const auto* context = static_cast<QOpenGLContext*>(window->rendererInterface()->getResource(window, QSGRendererInterface::OpenGLContextResource));
    if (context == nullptr) return;
    const QByteArray name = QByteArray(reinterpret_cast<const char*>(context->functions()->glGetString(GL_RENDERER))).toLower();
    if (!name.contains("llvmpipe") && !name.contains("softpipe")) return;
    QMetaObject::invokeMethod(this, [this] { software_ = true; emit softwareChanged(); }, Qt::QueuedConnection);
  }
 signals:
  void softwareChanged();

 private:
  bool software_ = false;
  std::atomic<bool> looked_ = false;
};

namespace {
constexpr int most = 8192;                                        // of dots on a side; a larger one is no picture of ours

QImage read(const QString& path) {
  QImageReader reader(path);
  const QSize size = reader.size();
  if (size.width() > most || size.height() > most) return {};
  return reader.read();
}

class Once final : public QQuickTextureFactory {
 public:
  Once(QString path, QImage picture) : path_(std::move(path)), size_(picture.size()), picture_(std::move(picture)) {}
  [[nodiscard]] QSGTexture* createTexture(QQuickWindow* window) const override {
    Card::the().look(window);
    return window->createTextureFromImage(take(), QQuickWindow::TextureCanUseAtlas);
  }
  [[nodiscard]] QSize textureSize() const override { return size_; }
  [[nodiscard]] int textureByteCount() const override { return 0; }
  [[nodiscard]] QImage image() const override { return read(path_); }

 private:
  [[nodiscard]] QImage take() const {
    const QMutexLocker lock(&mutex_);                             // every window draws in a thread of its own
    QImage had = std::exchange(picture_, QImage());
    return had.isNull() ? read(path_) : had;
  }
  QString path_;
  QSize size_;
  mutable QMutex mutex_;
  mutable QImage picture_;
};

class Shelf final : public QQuickImageProvider {
 public:
  Shelf() : QQuickImageProvider(Texture, ForceAsynchronousImageLoading) {}
  QQuickTextureFactory* requestTexture(const QString& id, QSize* size, const QSize&) override {
    const QString path = id.startsWith(u'/') ? id : u'/' + id;
    QImage picture = read(path);
    if (picture.isNull()) return nullptr;
    if (size != nullptr) *size = picture.size();
    return std::make_unique<Once>(path, std::move(picture)).release();   // Qt's from here on
  }
};
}  // namespace

class Pictures final : public QQmlExtensionPlugin {
  Q_OBJECT
  Q_PLUGIN_METADATA(IID QQmlExtensionInterface_iid)
 public:
  // This comes from a thread that reads QML; Card has to begin in the engine's, which asks for it.
  void registerTypes(const char* uri) override {
    qmlRegisterSingletonType<Card>(uri, 1, 0, "Card", [](QQmlEngine*, QJSEngine*) -> QObject* {
      QJSEngine::setObjectOwnership(&Card::the(), QJSEngine::CppOwnership);
      return &Card::the();
    });
  }
  void initializeEngine(QQmlEngine* engine, const char*) override {
    engine->addImageProvider(QStringLiteral("once"), std::make_unique<Shelf>().release());   // the engine's from here on
  }
};
#include "pictures.moc"
