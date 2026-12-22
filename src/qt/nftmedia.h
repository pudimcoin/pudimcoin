#ifndef BITCOIN_QT_NFTMEDIA_H
#define BITCOIN_QT_NFTMEDIA_H

#include <QByteArray>
#include <QString>

namespace nftmedia {

enum class MediaKind {
    Image,
    Gif,
    Audio,
    Other,
};

QString ResolveHttpUrl(const QString& uri);
QString ComputeSha256Hex(const QByteArray& data);
QString ComputeFileSha256Hex(const QString& path);

static constexpr qint64 AUTO_DOWNLOAD_MAX_BYTES = 200LL * 1024 * 1024;

bool DownloadUrl(const QString& uri,
                 QByteArray& outData,
                 QString& outContentType,
                 QString& outError,
                 qint64 maxBytes = AUTO_DOWNLOAD_MAX_BYTES,
                 bool* outTooLarge = nullptr,
                 qint64* outContentLength = nullptr);

bool UploadToCatbox(const QString& filePath, QString& outUrl, QString& outError);

MediaKind DetectMediaKind(const QByteArray& data, const QString& uri, const QString& contentType);
QString SuggestedExtension(const QByteArray& data, const QString& uri, MediaKind kind);

bool PlayAudioFile(const QString& localPath, QString& outError);
bool GetAudioProgress(int& outPosMs, int& outLenMs, bool& outPlaying);
void StopAudio();

} // namespace nftmedia

#endif // BITCOIN_QT_NFTMEDIA_H
