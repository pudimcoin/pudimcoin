#include <qt/nftpreview.h>

#include <qt/nftmedia.h>

#include <QApplication>
#include <QBuffer>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QImageReader>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QMovie>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QShowEvent>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStyle>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QHBoxLayout>

#include <condition_variable>
#include <mutex>
#include <thread>

namespace nftpreview {

namespace {

constexpr int kMaxImageDim = 4096;
constexpr int64_t kMaxImagePixels = 16777216;

struct UiCallbackEvent : public QEvent {
    static constexpr QEvent::Type kType = static_cast<QEvent::Type>(QEvent::User + 105);
    std::function<void()> fn;
    explicit UiCallbackEvent(std::function<void()> f) : QEvent(kType), fn(std::move(f)) {}
};

class UiDispatcher : public QObject {
public:
    explicit UiDispatcher(QObject* parent = nullptr) : QObject(parent) {}
protected:
    bool event(QEvent* e) override
    {
        if (e->type() == UiCallbackEvent::kType) {
            auto* cb = static_cast<UiCallbackEvent*>(e);
            if (cb->fn) cb->fn();
            return true;
        }
        return QObject::event(e);
    }
};

std::mutex g_dispatcher_mutex;
UiDispatcher* g_dispatcher = nullptr;
bool g_shutting_down = false;

std::mutex g_dl_sem_mutex;
std::condition_variable g_dl_sem_cv;
int g_active_downloads = 0;
constexpr int kMaxConcurrentDownloads = 6;

struct DownloadSlotGuard {
    DownloadSlotGuard()
    {
        std::unique_lock<std::mutex> lk(g_dl_sem_mutex);
        g_dl_sem_cv.wait(lk, []() { return g_active_downloads < kMaxConcurrentDownloads; });
        ++g_active_downloads;
    }
    ~DownloadSlotGuard()
    {
        {
            std::lock_guard<std::mutex> lk(g_dl_sem_mutex);
            --g_active_downloads;
        }
        g_dl_sem_cv.notify_one();
    }
};

bool IsSafeHexHash(const QString& hashHex)
{
    if (hashHex.size() != 64) return false;
    for (QChar c : hashHex) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!ok) return false;
    }
    return true;
}

QString GetCacheDir()
{
    QString base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (base.isEmpty()) base = QDir::tempPath();
    QDir dir(base + "/pudimcoin_nft_cache");
    if (!dir.exists()) dir.mkpath(".");
    return dir.absolutePath();
}

} // namespace

void EnsureUiDispatcher()
{
    std::lock_guard<std::mutex> lk(g_dispatcher_mutex);
    if (!g_dispatcher && !g_shutting_down && QCoreApplication::instance()) {
        g_dispatcher = new UiDispatcher(QCoreApplication::instance());
        QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, []() {
            std::lock_guard<std::mutex> quit_lk(g_dispatcher_mutex);
            g_shutting_down = true;
            g_dispatcher = nullptr;
        });
    }
}

void PostToUi(std::function<void()> fn)
{
    std::lock_guard<std::mutex> lk(g_dispatcher_mutex);
    if (g_shutting_down || !g_dispatcher) return;
    QCoreApplication::postEvent(g_dispatcher, new UiCallbackEvent(std::move(fn)));
}

QString FindCachedFileByHash(const QString& hashHex)
{
    if (!IsSafeHexHash(hashHex)) return QString();
    QDir dir(GetCacheDir());
    const QStringList matches = dir.entryList({hashHex.toLower() + ".*"}, QDir::Files);
    return matches.isEmpty() ? QString() : dir.filePath(matches.first());
}

QString SaveCachedFile(const QString& hashHex, const QByteArray& data, const QString& ext)
{
    if (!IsSafeHexHash(hashHex)) return QString();
    const QString normExt = ext.isEmpty() ? QString() : (ext.startsWith('.') ? ext : ("." + ext));
    const QString path = GetCacheDir() + "/" + hashHex.toLower() + normExt;
    if (QFile::exists(path)) return path;
    static std::atomic<uint64_t> tmpSeq{0};
    const QString tmpPath = path + ".tmp." + QString::number(++tmpSeq);
    QFile f(tmpPath);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(data);
        f.close();
        if (QFile::rename(tmpPath, path)) {
            return path;
        }
        QFile::remove(tmpPath);
        if (QFile::exists(path)) return path;
    }
    return QString();
}

QPixmap SafeDecodePixmap(const QByteArray& data, bool* outTooHighRes, QSize* outSize)
{
    if (outTooHighRes) *outTooHighRes = false;
    if (outSize) *outSize = QSize();

    QByteArray copy = data;
    QBuffer buf(&copy);
    buf.open(QIODevice::ReadOnly);
    QImageReader reader(&buf);
    const QSize imgSize = reader.size();
    if (outSize) *outSize = imgSize;
    if (!imgSize.isValid() || imgSize.width() <= 0 || imgSize.height() <= 0) {
        return QPixmap();
    }
    if (imgSize.width() > kMaxImageDim || imgSize.height() > kMaxImageDim ||
        static_cast<int64_t>(imgSize.width()) * imgSize.height() > kMaxImagePixels) {
        if (outTooHighRes) *outTooHighRes = true;
        return QPixmap();
    }
    QPixmap pix;
    if (pix.loadFromData(data) && !pix.isNull()) {
        return pix;
    }
    return QPixmap();
}

void ApplyThumbnail(QLabel* label, const QByteArray& data, const QString& uri, const QString& contentType)
{
    if (!label) return;
    const nftmedia::MediaKind kind = nftmedia::DetectMediaKind(data, uri, contentType);
    if (kind == nftmedia::MediaKind::Image || kind == nftmedia::MediaKind::Gif) {
        const QPixmap pix = SafeDecodePixmap(data);
        if (!pix.isNull()) {
            label->setStyleSheet("QLabel { background-color: #e4e8ee; border-radius: 4px; color: #666; }");
            label->setText("");
            label->setPixmap(pix.scaled(label->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
            return;
        }
    }
    if (kind == nftmedia::MediaKind::Audio) {
        label->setPixmap(QPixmap());
        label->setStyleSheet("QLabel { background-color: #1f2630; color: #3b82f6; border-radius: 4px; font-size: 32px; font-weight: bold; }");
        label->setText(QString::fromUtf8("\u25B6"));
        return;
    }
    label->setStyleSheet("QLabel { background-color: #e4e8ee; border-radius: 4px; color: #666; }");
    label->setText("");
    label->setPixmap(QApplication::style()->standardIcon(QStyle::SP_FileIcon).pixmap(56, 56));
}

void LoadThumbnailAsync(QObject* owner,
                        QLabel* label,
                        const QString& uri,
                        const QString& expectedHash,
                        std::function<bool()> isCurrent)
{
    if (!label) return;
    const QString cached = FindCachedFileByHash(expectedHash);
    if (!cached.isEmpty()) {
        QFile f(cached);
        if (f.open(QIODevice::ReadOnly)) {
            const QByteArray cachedData = f.readAll();
            f.close();
            if (nftmedia::ComputeSha256Hex(cachedData).compare(expectedHash, Qt::CaseInsensitive) == 0) {
                ApplyThumbnail(label, cachedData, uri, QString());
                return;
            }
        }
    }

    EnsureUiDispatcher();
    QPointer<QObject> ownerPtr(owner);
    QPointer<QLabel> labelPtr(label);
    std::thread([ownerPtr, labelPtr, uri, expectedHash, isCurrent]() {
        DownloadSlotGuard slot;
        {
            std::lock_guard<std::mutex> lk(g_dispatcher_mutex);
            if (g_shutting_down) return;
        }
        QByteArray data;
        QString ct, err;
        bool tooLarge = false;
        bool ok = nftmedia::DownloadUrl(uri, data, ct, err, nftmedia::AUTO_DOWNLOAD_MAX_BYTES, &tooLarge);
        if (ok && (expectedHash.isEmpty() || nftmedia::ComputeSha256Hex(data).compare(expectedHash, Qt::CaseInsensitive) == 0)) {
            const nftmedia::MediaKind kind = nftmedia::DetectMediaKind(data, uri, ct);
            if (kind != nftmedia::MediaKind::Other && !expectedHash.isEmpty()) {
                SaveCachedFile(expectedHash, data, nftmedia::SuggestedExtension(data, uri, kind));
            }
        } else {
            ok = false;
        }
        PostToUi([ownerPtr, labelPtr, uri, ct, ok, data, tooLarge, isCurrent]() {
            if (!ownerPtr || !labelPtr) return;
            if (isCurrent && !isCurrent()) return;
            if (!ok) {
                labelPtr->setStyleSheet("QLabel { background-color: #e4e8ee; border-radius: 4px; color: #666; }");
                labelPtr->setPixmap(QPixmap());
                if (tooLarge) {
                    labelPtr->setText(QObject::tr("> 200 MB"));
                } else {
                    labelPtr->setText("");
                    labelPtr->setPixmap(QApplication::style()->standardIcon(QStyle::SP_FileIcon).pixmap(48, 48));
                }
                return;
            }
            ApplyThumbnail(labelPtr.data(), data, uri, ct);
        });
    }).detach();
}

} // namespace nftpreview

NftPreviewWidget::NftPreviewWidget(int previewHeight, QWidget* parent)
    : QWidget(parent)
{
    QVBoxLayout* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(6);

    previewStack = new QStackedWidget(this);
    previewStack->setFixedHeight(previewHeight);
    previewStack->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);

    previewLabel = new QLabel(tr("Selecione um NFT"), previewStack);
    previewLabel->setTextFormat(Qt::PlainText);
    previewLabel->setAlignment(Qt::AlignCenter);
    previewLabel->setWordWrap(true);
    previewLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    previewLabel->setStyleSheet("QLabel { background-color: #e4e8ee; border: 1px solid #c9d1db; border-radius: 4px; color: #555; padding: 0px; }");
    previewStack->addWidget(previewLabel);

    audioPlayerWidget = new QWidget(previewStack);
    audioPlayerWidget->setObjectName("nftAudioCard");
    audioPlayerWidget->setStyleSheet("QWidget#nftAudioCard { background-color: #1f2630; border: 1px solid #354152; border-radius: 6px; }");
    QVBoxLayout* audioLayout = new QVBoxLayout(audioPlayerWidget);
    audioLayout->setContentsMargins(16, 18, 16, 18);
    audioLayout->setSpacing(14);
    audioLayout->addStretch();

    playAudioBtn = new QPushButton(QString::fromUtf8("\u25B6"), audioPlayerWidget);
    playAudioBtn->setFixedSize(64, 64);
    playAudioBtn->setFocusPolicy(Qt::NoFocus);
    playAudioBtn->setCursor(Qt::PointingHandCursor);
    playAudioBtn->setStyleSheet("QPushButton { background-color: #3b82f6; color: white; border: none; outline: none; border-radius: 32px; font-size: 24px; font-weight: bold; } "
                                "QPushButton:hover { background-color: #2563eb; } "
                                "QPushButton:pressed { background-color: #1d4ed8; }");
    QHBoxLayout* playRow = new QHBoxLayout();
    playRow->addStretch();
    playRow->addWidget(playAudioBtn);
    playRow->addStretch();
    audioLayout->addLayout(playRow);

    audioProgressBar = new QProgressBar(audioPlayerWidget);
    audioProgressBar->setRange(0, 1000);
    audioProgressBar->setValue(0);
    audioProgressBar->setTextVisible(false);
    audioProgressBar->setFixedHeight(8);
    audioProgressBar->setStyleSheet("QProgressBar { background-color: #374151; border: none; border-radius: 4px; } "
                                    "QProgressBar::chunk { background-color: #3b82f6; border-radius: 4px; }");
    audioLayout->addWidget(audioProgressBar);

    audioTimeLabel = new QLabel("00:00 / 00:00", audioPlayerWidget);
    audioTimeLabel->setTextFormat(Qt::PlainText);
    audioTimeLabel->setAlignment(Qt::AlignCenter);
    audioTimeLabel->setStyleSheet("QLabel { color: #cbd5e1; font-size: 11px; background: transparent; border: none; }");
    audioLayout->addWidget(audioTimeLabel);
    audioLayout->addStretch();

    previewStack->addWidget(audioPlayerWidget);
    previewStack->setCurrentIndex(0);
    root->addWidget(previewStack);

    forceDownloadBtn = new QPushButton(tr("Baixar e carregar (> 200 MB)"), this);
    forceDownloadBtn->setVisible(false);
    root->addWidget(forceDownloadBtn);

    openLinkBtn = new QPushButton(tr("Abrir / Baixar arquivo"), this);
    openLinkBtn->setVisible(false);
    root->addWidget(openLinkBtn);

    hashBadgeLabel = new QLabel(this);
    hashBadgeLabel->setTextFormat(Qt::PlainText);
    hashBadgeLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    hashBadgeLabel->setWordWrap(true);
    hashBadgeLabel->setVisible(false);
    root->addWidget(hashBadgeLabel);

    audioTimer = new QTimer(this);
    audioTimer->setInterval(250);
    connect(audioTimer, &QTimer::timeout, this, [this]() {
        int posMs = 0, lenMs = 0;
        bool playing = false;
        if (!nftmedia::GetAudioProgress(posMs, lenMs, playing)) return;
        auto fmt = [](int ms) {
            const int secs = ms / 1000;
            return QString("%1:%2").arg(secs / 60, 2, 10, QChar('0')).arg(secs % 60, 2, 10, QChar('0'));
        };
        if (lenMs > 0) {
            audioProgressBar->setRange(0, lenMs);
            audioProgressBar->setValue(posMs);
            audioTimeLabel->setText(fmt(posMs) + " / " + fmt(lenMs));
        }
        if (!playing && audioPlaying) {
            audioPlaying = false;
            audioTimer->stop();
            playAudioBtn->setText(QString::fromUtf8("\u25B6"));
            audioProgressBar->setValue(0);
        }
    });

    connect(playAudioBtn, &QPushButton::clicked, this, &NftPreviewWidget::onPlayAudioClicked);
    connect(forceDownloadBtn, &QPushButton::clicked, this, &NftPreviewWidget::onForceDownloadClicked);
    connect(openLinkBtn, &QPushButton::clicked, this, &NftPreviewWidget::onOpenLinkClicked);
}

NftPreviewWidget::~NftPreviewWidget()
{
    ++loadSeq;
    stopAudio();
    resetVisualState();
}

void NftPreviewWidget::setShowOpenLinkButton(bool show)
{
    showOpenLink = show;
    if (!show) {
        openLinkBtn->setVisible(false);
    }
}

void NftPreviewWidget::stopAudio()
{
    if (audioPlaying) {
        nftmedia::StopAudio();
    }
    if (audioTimer) audioTimer->stop();
    audioPlaying = false;
    if (playAudioBtn) playAudioBtn->setText(QString::fromUtf8("\u25B6"));
    if (audioProgressBar) audioProgressBar->setValue(0);
    if (audioTimeLabel) audioTimeLabel->setText("00:00 / 00:00");
}

void NftPreviewWidget::resetVisualState()
{
    stopAudio();
    currentAudioPath.clear();
    if (previewStack) previewStack->setCurrentIndex(0);
    if (forceDownloadBtn) forceDownloadBtn->setVisible(false);
    if (openLinkBtn) openLinkBtn->setVisible(false);
    currentFullPixmap = QPixmap();
    if (activeMovie) {
        activeMovie->stop();
        previewLabel->setMovie(nullptr);
        delete activeMovie;
        activeMovie = nullptr;
    }
    if (previewLabel) previewLabel->setPixmap(QPixmap());
}

void NftPreviewWidget::clear(const QString& placeholderText)
{
    ++loadSeq;
    currentUri.clear();
    currentHash.clear();
    resetVisualState();
    previewLabel->setText(placeholderText);
    hashBadgeLabel->setVisible(false);
}

void NftPreviewWidget::updateScaling()
{
    if (!previewLabel) return;
    const QSize box = previewLabel->contentsRect().size();
    if (box.width() < 20 || box.height() < 20) return;

    if (!currentFullPixmap.isNull()) {
        previewLabel->setPixmap(currentFullPixmap.scaled(box, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    } else if (activeMovie && activeMovie->isValid()) {
        const QSize orig = activeMovie->frameRect().size();
        if (orig.isValid() && !orig.isEmpty()) {
            activeMovie->setScaledSize(orig.scaled(box, Qt::KeepAspectRatio));
        } else {
            activeMovie->setScaledSize(box);
        }
    }
}

void NftPreviewWidget::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    updateScaling();
    QTimer::singleShot(0, this, &NftPreviewWidget::updateScaling);
}

void NftPreviewWidget::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    updateScaling();
}

void NftPreviewWidget::renderVerifiedMedia(const QByteArray& data, const QString& uri, const QString& contentType, const QString& expectedHash)
{
    resetVisualState();

    const nftmedia::MediaKind kind = nftmedia::DetectMediaKind(data, uri, contentType);
    const QString ext = nftmedia::SuggestedExtension(data, uri, kind);
    const QString cachedPath = (kind != nftmedia::MediaKind::Other) ? nftpreview::SaveCachedFile(expectedHash, data, ext) : QString();

    hashBadgeLabel->setVisible(true);
    hashBadgeLabel->setText(tr("✔ Integridade verificada (SHA-256)"));
    hashBadgeLabel->setStyleSheet("QLabel { color: #2e7d32; font-weight: bold; font-size: 11px; border: none; background: transparent; }");

    if (kind == nftmedia::MediaKind::Image || kind == nftmedia::MediaKind::Gif) {
        bool tooHighRes = false;
        QSize imgSize;
        QPixmap pix = nftpreview::SafeDecodePixmap(data, &tooHighRes, &imgSize);
        if (tooHighRes) {
            previewStack->setCurrentIndex(0);
            previewLabel->setText(tr("⚠ Imagem com resolução muito alta (%1x%2).\nUse o botão abaixo para abrir ou baixar.").arg(imgSize.width()).arg(imgSize.height()));
            if (showOpenLink) openLinkBtn->setVisible(true);
            return;
        }
        if (kind == nftmedia::MediaKind::Gif && !cachedPath.isEmpty()) {
            activeMovie = new QMovie(cachedPath, QByteArray(), this);
            if (activeMovie->isValid()) {
                previewStack->setCurrentIndex(0);
                previewLabel->setText("");
                previewLabel->setMovie(activeMovie);
                activeMovie->jumpToFrame(0);
                updateScaling();
                activeMovie->start();
                if (showOpenLink) openLinkBtn->setVisible(true);
                return;
            }
            delete activeMovie;
            activeMovie = nullptr;
        }
        if (!pix.isNull()) {
            previewStack->setCurrentIndex(0);
            currentFullPixmap = std::move(pix);
            previewLabel->setText("");
            updateScaling();
            if (showOpenLink) openLinkBtn->setVisible(true);
            return;
        }
    }

    if (kind == nftmedia::MediaKind::Audio && !cachedPath.isEmpty()) {
        currentAudioPath = cachedPath;
        audioProgressBar->setValue(0);
        audioTimeLabel->setText("00:00 / 00:00");
        previewStack->setCurrentIndex(1);
        if (showOpenLink) openLinkBtn->setVisible(true);
        return;
    }

    previewStack->setCurrentIndex(0);
    previewLabel->setText("");
    previewLabel->setPixmap(QApplication::style()->standardIcon(QStyle::SP_FileIcon).pixmap(96, 96));
    if (showOpenLink) openLinkBtn->setVisible(true);
}

void NftPreviewWidget::loadMedia(const QString& uri, const QString& expectedHash, bool allowLarge)
{
    const uint64_t seq = ++loadSeq;
    currentUri = uri;
    currentHash = expectedHash;
    resetVisualState();

    const QString cachedPath = nftpreview::FindCachedFileByHash(expectedHash);
    if (!cachedPath.isEmpty()) {
        QFile f(cachedPath);
        if (f.open(QIODevice::ReadOnly)) {
            const QByteArray cachedData = f.readAll();
            f.close();
            if (nftmedia::ComputeSha256Hex(cachedData).compare(expectedHash, Qt::CaseInsensitive) == 0) {
                renderVerifiedMedia(cachedData, uri, QString(), expectedHash);
                return;
            }
        }
    }

    previewLabel->setText(allowLarge ? tr("Baixando arquivo grande... aguarde.") : tr("Carregando prévia..."));
    hashBadgeLabel->setVisible(false);
    if (showOpenLink) openLinkBtn->setVisible(true);

    nftpreview::EnsureUiDispatcher();
    QPointer<NftPreviewWidget> self(this);
    const qint64 maxBytes = allowLarge ? 0 : nftmedia::AUTO_DOWNLOAD_MAX_BYTES;
    std::thread([self, seq, uri, expectedHash, maxBytes]() {
        QByteArray data;
        QString contentType, err;
        bool tooLarge = false;
        qint64 contentLen = -1;
        const bool ok = nftmedia::DownloadUrl(uri, data, contentType, err, maxBytes, &tooLarge, &contentLen);
        nftpreview::PostToUi([self, seq, uri, expectedHash, ok, data, contentType, err, tooLarge, contentLen]() {
            if (!self || self->loadSeq.load() != seq) return;
            if (!ok) {
                self->resetVisualState();
                if (tooLarge) {
                    const QString sizeInfo = contentLen > 0
                        ? QString::number(static_cast<double>(contentLen) / (1024.0 * 1024.0), 'f', 1) + " MB"
                        : tr("mais de 200 MB");
                    self->previewLabel->setText(tr("⚠ Arquivo grande (%1).\nDownload automático pausado.\nClique abaixo para baixar e exibir.").arg(sizeInfo));
                    self->forceDownloadBtn->setText(tr("Baixar e carregar (%1)").arg(sizeInfo));
                    self->forceDownloadBtn->setVisible(true);
                    if (self->showOpenLink) self->openLinkBtn->setVisible(true);
                    return;
                }
                self->previewLabel->setText(tr("⚠ Não foi possível carregar o arquivo.\n%1").arg(err));
                self->hashBadgeLabel->setVisible(true);
                self->hashBadgeLabel->setText(tr("⚠ Link indisponível — o dono pode usar \"Trocar link\" com uma cópia idêntica."));
                self->hashBadgeLabel->setStyleSheet("QLabel { color: #a94442; font-weight: bold; font-size: 11px; border: none; background: transparent; }");
                if (self->showOpenLink) self->openLinkBtn->setVisible(true);
                return;
            }
            if (!expectedHash.isEmpty() && nftmedia::ComputeSha256Hex(data).compare(expectedHash, Qt::CaseInsensitive) != 0) {
                self->resetVisualState();
                self->previewLabel->setText(tr("⚠ Arquivo bloqueado: o conteúdo do link não corresponde ao hash SHA-256 registrado neste NFT."));
                self->hashBadgeLabel->setVisible(true);
                self->hashBadgeLabel->setText(tr("⚠ Integridade falhou (SHA-256 diferente)!"));
                self->hashBadgeLabel->setStyleSheet("QLabel { color: #a94442; font-weight: bold; font-size: 11px; border: none; background: transparent; }");
                if (self->showOpenLink) self->openLinkBtn->setVisible(true);
                return;
            }
            self->renderVerifiedMedia(data, uri, contentType, expectedHash);
        });
    }).detach();
}

void NftPreviewWidget::onPlayAudioClicked()
{
    if (currentAudioPath.isEmpty()) return;
    if (audioPlaying) {
        stopAudio();
        return;
    }
    QString err;
    if (!nftmedia::PlayAudioFile(currentAudioPath, err)) {
        QMessageBox::warning(this, tr("Erro ao reproduzir áudio"), err);
        return;
    }
    audioPlaying = true;
    playAudioBtn->setText(QString::fromUtf8("\u25A0"));
    audioTimer->start();
}

void NftPreviewWidget::onForceDownloadClicked()
{
    if (currentUri.isEmpty()) return;
    loadMedia(currentUri, currentHash, true);
}

void NftPreviewWidget::onOpenLinkClicked()
{
    if (currentUri.isEmpty()) return;
    const QUrl url(nftmedia::ResolveHttpUrl(currentUri));
    if (url.isValid() && (url.scheme() == "https" || url.scheme() == "http")) {
        QDesktopServices::openUrl(url);
    }
}

NftCardWidget::NftCardWidget(std::function<void()> onClick, QWidget* parent)
    : QFrame(parent), m_onClick(std::move(onClick))
{
    setCursor(Qt::PointingHandCursor);
    setFixedSize(172, 220);
    setObjectName("nftCardWidget");
    setSelected(false);

    QVBoxLayout* cl = new QVBoxLayout(this);
    cl->setContentsMargins(6, 6, 6, 6);
    cl->setSpacing(4);

    thumbLabel = new QLabel(this);
    thumbLabel->setFixedSize(158, 138);
    thumbLabel->setAlignment(Qt::AlignCenter);
    thumbLabel->setTextFormat(Qt::PlainText);
    thumbLabel->setStyleSheet("QLabel { background-color: #e4e8ee; border-radius: 4px; color: #666; }");
    thumbLabel->setText("...");
    cl->addWidget(thumbLabel);

    titleLabel = new QLabel(this);
    titleLabel->setTextFormat(Qt::PlainText);
    titleLabel->setStyleSheet("QLabel { font-weight: bold; font-size: 12px; color: #111; border: none; background: transparent; }");
    cl->addWidget(titleLabel);

    primarySubLabel = new QLabel(this);
    primarySubLabel->setTextFormat(Qt::PlainText);
    cl->addWidget(primarySubLabel);

    secondarySubLabel = new QLabel(this);
    secondarySubLabel->setTextFormat(Qt::PlainText);
    secondarySubLabel->setStyleSheet("QLabel { color: #666; font-size: 10px; border: none; background: transparent; }");
    secondarySubLabel->setVisible(false);
    cl->addWidget(secondarySubLabel);
}

void NftCardWidget::setSelected(bool selected)
{
    if (selected) {
        setStyleSheet("QFrame#nftCardWidget { background-color: #eff6ff; border: 2px solid #2563eb; border-radius: 6px; }");
    } else {
        setStyleSheet("QFrame#nftCardWidget { background-color: #ffffff; border: 1px solid #d5dce4; border-radius: 6px; } "
                      "QFrame#nftCardWidget:hover { border: 1px solid #3b82f6; }");
    }
}

void NftCardWidget::setContent(const QString& title, const QString& primarySub, const QString& secondarySub, const QString& primarySubColor)
{
    titleLabel->setText(fontMetrics().elidedText(title, Qt::ElideRight, 158));
    primarySubLabel->setStyleSheet(QString("QLabel { color: %1; font-weight: bold; font-size: 11px; border: none; background: transparent; }").arg(primarySubColor));
    primarySubLabel->setText(fontMetrics().elidedText(primarySub, Qt::ElideRight, 158));
    if (secondarySub.isEmpty()) {
        secondarySubLabel->setVisible(false);
    } else {
        secondarySubLabel->setVisible(true);
        secondarySubLabel->setText(fontMetrics().elidedText(secondarySub, Qt::ElideRight, 158));
    }
}

void NftCardWidget::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && m_onClick) {
        m_onClick();
    }
    QFrame::mousePressEvent(event);
}
