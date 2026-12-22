#ifndef BITCOIN_QT_NFTPREVIEW_H
#define BITCOIN_QT_NFTPREVIEW_H

#include <QFrame>
#include <QPixmap>
#include <QSize>
#include <QString>
#include <QWidget>

#include <atomic>
#include <functional>

class QLabel;
class QMovie;
class QMouseEvent;
class QProgressBar;
class QPushButton;
class QResizeEvent;
class QShowEvent;
class QStackedWidget;
class QTimer;

namespace nftpreview {

void EnsureUiDispatcher();
void PostToUi(std::function<void()> fn);

QString FindCachedFileByHash(const QString& hashHex);
QString SaveCachedFile(const QString& hashHex, const QByteArray& data, const QString& ext);
QPixmap SafeDecodePixmap(const QByteArray& data, bool* outTooHighRes = nullptr, QSize* outSize = nullptr);

void ApplyThumbnail(QLabel* label, const QByteArray& data, const QString& uri, const QString& contentType);
void LoadThumbnailAsync(QObject* owner,
                        QLabel* label,
                        const QString& uri,
                        const QString& expectedHash,
                        std::function<bool()> isCurrent);

} // namespace nftpreview

class NftPreviewWidget : public QWidget
{
    Q_OBJECT

public:
    explicit NftPreviewWidget(int previewHeight = 210, QWidget* parent = nullptr);
    ~NftPreviewWidget();

    void loadMedia(const QString& uri, const QString& expectedHash, bool allowLarge = false);
    void clear(const QString& placeholderText = QString());
    void setShowOpenLinkButton(bool show);
    void stopAudio();
    void updateScaling();

protected:
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private Q_SLOTS:
    void onPlayAudioClicked();
    void onForceDownloadClicked();
    void onOpenLinkClicked();

private:
    void resetVisualState();
    void renderVerifiedMedia(const QByteArray& data, const QString& uri, const QString& contentType, const QString& expectedHash);

    QStackedWidget* previewStack{nullptr};
    QLabel* previewLabel{nullptr};
    QWidget* audioPlayerWidget{nullptr};
    QPushButton* playAudioBtn{nullptr};
    QProgressBar* audioProgressBar{nullptr};
    QLabel* audioTimeLabel{nullptr};
    QTimer* audioTimer{nullptr};
    QPushButton* forceDownloadBtn{nullptr};
    QPushButton* openLinkBtn{nullptr};
    QLabel* hashBadgeLabel{nullptr};

    QPixmap currentFullPixmap;
    QMovie* activeMovie{nullptr};
    QString currentAudioPath;
    QString currentUri;
    QString currentHash;
    bool audioPlaying{false};
    bool showOpenLink{true};
    std::atomic<uint64_t> loadSeq{0};
};

class NftCardWidget : public QFrame
{
    Q_OBJECT

public:
    explicit NftCardWidget(std::function<void()> onClick, QWidget* parent = nullptr);

    void setSelected(bool selected);
    void setContent(const QString& title, const QString& primarySub, const QString& secondarySub = QString(), const QString& primarySubColor = QString("#1d4ed8"));
    QLabel* thumbnailLabel() const { return thumbLabel; }

protected:
    void mousePressEvent(QMouseEvent* event) override;

private:
    std::function<void()> m_onClick;
    QLabel* thumbLabel{nullptr};
    QLabel* titleLabel{nullptr};
    QLabel* primarySubLabel{nullptr};
    QLabel* secondarySubLabel{nullptr};
};

#endif // BITCOIN_QT_NFTPREVIEW_H
