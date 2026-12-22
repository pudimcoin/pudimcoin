#include <qt/nftmedia.h>

#include <QCryptographicHash>
#include <QDesktopServices>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QUrl>

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#include <mmsystem.h>
#include <vector>
#else
#include <QProcess>
#endif

namespace nftmedia {

QString ResolveHttpUrl(const QString& uri)
{
    const QString trimmed = uri.trimmed();
    QString resolved;
    if (trimmed.startsWith("ipfs://", Qt::CaseInsensitive)) {
        QString cid = trimmed.mid(7);
        if (cid.startsWith("ipfs/", Qt::CaseInsensitive)) {
            cid = cid.mid(5);
        }
        if (cid.isEmpty()) return QString();
        resolved = QString("https://ipfs.io/ipfs/") + cid;
    } else if (trimmed.startsWith("https://", Qt::CaseInsensitive) || trimmed.startsWith("http://", Qt::CaseInsensitive)) {
        resolved = trimmed;
    } else {
        return QString();
    }

    for (QChar ch : resolved) {
        if (ch.unicode() < 0x21 || ch == '\\' || ch == '"' || ch == '\'' || ch == '<' || ch == '>') {
            return QString();
        }
    }

    QUrl parsed(resolved);
    if (!parsed.isValid()) return QString();
    const QString scheme = parsed.scheme().toLower();
    if (scheme != "http" && scheme != "https") return QString();

    const QString host = parsed.host().toLower();
    if (host.isEmpty() || host == "localhost" || host == "::1" || host == "::" ||
        host.startsWith("::ffff:") || host.startsWith("fe80:") || host.startsWith("fc") || host.startsWith("fd") ||
        host.endsWith(".local") || host.endsWith(".localhost") || host.endsWith(".internal") ||
        host.startsWith("127.") || host.startsWith("10.") || host.startsWith("192.168.") ||
        host.startsWith("169.254.") || host.startsWith("0.")) {
        return QString();
    }
    if (host.startsWith("100.")) {
        const QStringList parts = host.split('.');
        if (parts.size() == 4) {
            bool ok = false;
            int second = parts[1].toInt(&ok);
            if (ok && second >= 64 && second <= 127) return QString();
        }
    }
    if (host.startsWith("172.")) {
        const QStringList parts = host.split('.');
        if (parts.size() == 4) {
            bool ok = false;
            int second = parts[1].toInt(&ok);
            if (ok && second >= 16 && second <= 31) return QString();
        }
    }
    return parsed.toString();
}

QString ComputeSha256Hex(const QByteArray& data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

QString ComputeFileSha256Hex(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return QString();
    QCryptographicHash hasher(QCryptographicHash::Sha256);
    if (!hasher.addData(&file)) return QString();
    return QString::fromLatin1(hasher.result().toHex());
}

#ifdef _WIN32

static bool WinHttpDownload(const QString& urlStr,
                            QByteArray& outData,
                            QString& outContentType,
                            QString& outError,
                            qint64 maxBytes,
                            bool* outTooLarge,
                            qint64* outContentLength)
{
    if (outTooLarge) *outTooLarge = false;
    if (outContentLength) *outContentLength = -1;
    std::wstring wurl = urlStr.toStdWString();
    URL_COMPONENTS comps;
    ZeroMemory(&comps, sizeof(comps));
    comps.dwStructSize = sizeof(comps);
    wchar_t hostBuf[256] = {0};
    wchar_t pathBuf[2048] = {0};
    comps.lpszHostName = hostBuf;
    comps.dwHostNameLength = 255;
    comps.lpszUrlPath = pathBuf;
    comps.dwUrlPathLength = 2047;

    if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &comps)) {
        outError = QObject::tr("URL inválida.");
        return false;
    }

    HINTERNET hSession = WinHttpOpen(L"PudimcoinCore/0.21", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        outError = QString::fromUtf8("Falha ao inicializar WinHTTP.");
        return false;
    }
    WinHttpSetTimeouts(hSession, 10000, 10000, 15000, 20000);

    HINTERNET hConnect = WinHttpConnect(hSession, comps.lpszHostName, comps.nPort, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        outError = QObject::tr("Não foi possível conectar ao servidor.");
        return false;
    }

    DWORD flags = (comps.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", comps.lpszUrlPath, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        outError = QObject::tr("Falha ao criar requisição HTTP.");
        return false;
    }

    DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

    const qint64 effectiveMaxBytes = (maxBytes > 0) ? maxBytes : (512LL * 1024 * 1024);

    bool ok = false;
    if (WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hRequest, nullptr)) {
        DWORD statusCode = 0;
        DWORD statusSize = sizeof(statusCode);
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
        if (statusCode < 200 || statusCode >= 300) {
            outError = QString::fromUtf8("Servidor retornou erro HTTP %1.").arg(statusCode);
        } else {
            wchar_t ctBuf[256] = {0};
            DWORD ctSize = sizeof(ctBuf) - sizeof(wchar_t);
            if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CONTENT_TYPE, WINHTTP_HEADER_NAME_BY_INDEX, ctBuf, &ctSize, WINHTTP_NO_HEADER_INDEX)) {
                outContentType = QString::fromWCharArray(ctBuf).section(';', 0, 0).trimmed().toLower();
            }

            wchar_t clBuf[64] = {0};
            DWORD clSize = sizeof(clBuf) - sizeof(wchar_t);
            if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, clBuf, &clSize, WINHTTP_NO_HEADER_INDEX)) {
                bool parsed = false;
                qint64 contentLen = QString::fromWCharArray(clBuf).trimmed().toLongLong(&parsed);
                if (parsed && contentLen > 0) {
                    if (outContentLength) *outContentLength = contentLen;
                    if (contentLen > effectiveMaxBytes) {
                        if (outTooLarge) *outTooLarge = true;
                        outError = QString::fromUtf8("Arquivo maior que %1 MB.").arg(effectiveMaxBytes / (1024 * 1024));
                        WinHttpCloseHandle(hRequest);
                        WinHttpCloseHandle(hConnect);
                        WinHttpCloseHandle(hSession);
                        return false;
                    }
                }
            }

            outData.clear();
            DWORD avail = 0;
            ok = true;
            while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
                if (outData.size() + static_cast<qint64>(avail) > effectiveMaxBytes) {
                    if (outTooLarge) *outTooLarge = true;
                    outError = QString::fromUtf8("Arquivo maior que %1 MB.").arg(effectiveMaxBytes / (1024 * 1024));
                    ok = false;
                    break;
                }
                std::vector<char> buf(avail);
                DWORD readBytes = 0;
                if (!WinHttpReadData(hRequest, buf.data(), avail, &readBytes)) {
                    outError = QString::fromUtf8("Erro ao ler dados do servidor.");
                    ok = false;
                    break;
                }
                outData.append(buf.data(), static_cast<int>(readBytes));
            }
            if (ok && outData.isEmpty()) {
                outError = QString::fromUtf8("O link retornou um arquivo vazio.");
                ok = false;
            }
        }
    } else {
        outError = QObject::tr("Não foi possível baixar o arquivo do link (offline ou bloqueado).");
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
}

static bool WinHttpUploadCatbox(const QString& filePath, QString& outUrl, QString& outError)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        outError = QObject::tr("Não foi possível abrir o arquivo selecionado.");
        return false;
    }
    const qint64 maxUpload = 200LL * 1024 * 1024;
    if (file.size() <= 0 || file.size() > maxUpload) {
        outError = QObject::tr("Tamanho de arquivo inválido (limite do Catbox: até 200 MB).");
        return false;
    }
    QByteArray fileBytes = file.readAll();
    file.close();

    QString fileName = QFileInfo(filePath).fileName();
    fileName.replace("\"", "_");
    fileName.replace("\r", "");
    fileName.replace("\n", "");
    if (fileName.isEmpty()) fileName = "file.bin";

    const QByteArray boundary = "----PudimcoinCatboxBoundary7MA4YWxkTrZu0gW";
    QByteArray body;
    body.append("--" + boundary + "\r\n");
    body.append("Content-Disposition: form-data; name=\"reqtype\"\r\n\r\n");
    body.append("fileupload\r\n");
    body.append("--" + boundary + "\r\n");
    body.append("Content-Disposition: form-data; name=\"fileToUpload\"; filename=\"" + fileName.toUtf8() + "\"\r\n");
    body.append("Content-Type: application/octet-stream\r\n\r\n");
    body.append(fileBytes);
    body.append("\r\n--" + boundary + "--\r\n");

    HINTERNET hSession = WinHttpOpen(L"PudimcoinCore/0.21", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        outError = QString::fromUtf8("Falha ao inicializar WinHTTP.");
        return false;
    }
    WinHttpSetTimeouts(hSession, 15000, 15000, 60000, 60000);

    HINTERNET hConnect = WinHttpConnect(hSession, L"catbox.moe", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        outError = QObject::tr("Não foi possível conectar ao Catbox.");
        return false;
    }

    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"POST", L"/user/api.php", nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        outError = QObject::tr("Falha ao criar requisição de upload.");
        return false;
    }

    std::wstring headers = L"Content-Type: multipart/form-data; boundary=" + QString::fromLatin1(boundary).toStdWString() + L"\r\n";
    bool ok = false;
    if (WinHttpSendRequest(hRequest, headers.c_str(), static_cast<DWORD>(headers.size()), body.data(), static_cast<DWORD>(body.size()), static_cast<DWORD>(body.size()), 0) &&
        WinHttpReceiveResponse(hRequest, nullptr)) {
        DWORD statusCode = 0;
        DWORD statusSize = sizeof(statusCode);
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);

        QByteArray resp;
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
            std::vector<char> buf(avail);
            DWORD readBytes = 0;
            if (!WinHttpReadData(hRequest, buf.data(), avail, &readBytes)) break;
            resp.append(buf.data(), static_cast<int>(readBytes));
        }

        const QString respStr = QString::fromUtf8(resp).trimmed();
        if (statusCode >= 200 && statusCode < 300 &&
            (respStr.startsWith("https://", Qt::CaseInsensitive) || respStr.startsWith("http://", Qt::CaseInsensitive))) {
            outUrl = respStr;
            ok = true;
        } else {
            outError = QString::fromUtf8("Catbox recusou o upload (HTTP %1): %2").arg(statusCode).arg(respStr.left(120));
        }
    } else {
        outError = QString::fromUtf8("Falha ao enviar arquivo para o Catbox.");
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
}

#endif // _WIN32

bool DownloadUrl(const QString& uri,
                 QByteArray& outData,
                 QString& outContentType,
                 QString& outError,
                 qint64 maxBytes,
                 bool* outTooLarge,
                 qint64* outContentLength)
{
    if (outTooLarge) *outTooLarge = false;
    if (outContentLength) *outContentLength = -1;
    const QString url = ResolveHttpUrl(uri);
    if (url.isEmpty()) {
        outError = QObject::tr("O link deve começar com https://, http:// ou ipfs://");
        return false;
    }
#ifdef _WIN32
    return WinHttpDownload(url, outData, outContentType, outError, maxBytes, outTooLarge, outContentLength);
#else
    QProcess proc;
    const qint64 effectiveMaxBytes = (maxBytes > 0) ? maxBytes : (512LL * 1024 * 1024);
    QStringList args = {"-fsS", "--proto", "=http,https", "--max-time", "60", "--max-filesize", QString::number(effectiveMaxBytes), url};
    proc.start("curl", args);
    if (!proc.waitForFinished(65000) || proc.exitCode() != 0) {
        if (proc.exitCode() == 63) {
            if (outTooLarge) *outTooLarge = true;
            outError = QString::fromUtf8("Arquivo maior que %1 MB.").arg(maxBytes / (1024 * 1024));
        } else {
            outError = QString::fromUtf8("Falha ao baixar arquivo do link.");
        }
        return false;
    }
    outData = proc.readAllStandardOutput();
    if (outData.isEmpty()) {
        outError = QString::fromUtf8("O link retornou um arquivo vazio.");
        return false;
    }
    outContentType.clear();
    return true;
#endif
}

bool UploadToCatbox(const QString& filePath, QString& outUrl, QString& outError)
{
#ifdef _WIN32
    return WinHttpUploadCatbox(filePath, outUrl, outError);
#else
    QProcess proc;
    proc.start("curl", {"-fsSL", "--max-time", "60", "-F", "reqtype=fileupload", "-F", "fileToUpload=@" + filePath, "https://catbox.moe/user/api.php"});
    if (!proc.waitForFinished(65000) || proc.exitCode() != 0) {
        outError = QString::fromUtf8("Falha ao enviar arquivo para o Catbox.");
        return false;
    }
    const QString resp = QString::fromUtf8(proc.readAllStandardOutput()).trimmed();
    if (!resp.startsWith("https://", Qt::CaseInsensitive) && !resp.startsWith("http://", Qt::CaseInsensitive)) {
        outError = QObject::tr("Resposta inválida do Catbox: ") + resp.left(120);
        return false;
    }
    outUrl = resp;
    return true;
#endif
}

MediaKind DetectMediaKind(const QByteArray& data, const QString& uri, const QString& contentType)
{
    if (data.size() >= 6 && (data.startsWith("GIF87a") || data.startsWith("GIF89a"))) {
        return MediaKind::Gif;
    }
    if (data.size() >= 8 && static_cast<unsigned char>(data[0]) == 0x89 && data[1] == 'P' && data[2] == 'N' && data[3] == 'G') {
        return MediaKind::Image;
    }
    if (data.size() >= 3 && static_cast<unsigned char>(data[0]) == 0xFF && static_cast<unsigned char>(data[1]) == 0xD8 && static_cast<unsigned char>(data[2]) == 0xFF) {
        return MediaKind::Image;
    }
    if (data.size() >= 2 && data[0] == 'B' && data[1] == 'M') {
        return MediaKind::Image;
    }

    if (data.size() >= 12 && data.mid(0, 4) == "RIFF" && data.mid(8, 4) == "WAVE") {
        return MediaKind::Audio;
    }
    if (data.size() >= 4 && data.startsWith("ID3")) {
        return MediaKind::Audio;
    }
    if (data.size() >= 2 && static_cast<unsigned char>(data[0]) == 0xFF &&
        (static_cast<unsigned char>(data[1]) == 0xFB || static_cast<unsigned char>(data[1]) == 0xF3 || static_cast<unsigned char>(data[1]) == 0xF2)) {
        return MediaKind::Audio;
    }

    return MediaKind::Other;
}

QString SuggestedExtension(const QByteArray& data, const QString& /*uri*/, MediaKind kind)
{
    if (kind == MediaKind::Gif) return ".gif";
    if (kind == MediaKind::Image) {
        if (data.size() >= 3 && static_cast<unsigned char>(data[0]) == 0xFF && static_cast<unsigned char>(data[1]) == 0xD8) return ".jpg";
        if (data.size() >= 2 && data[0] == 'B' && data[1] == 'M') return ".bmp";
        return ".png";
    }
    if (kind == MediaKind::Audio) {
        if (data.size() >= 12 && data.mid(0, 4) == "RIFF" && data.mid(8, 4) == "WAVE") return ".wav";
        return ".mp3";
    }
    return ".bin";
}

bool PlayAudioFile(const QString& localPath, QString& outError)
{
#ifdef _WIN32
    if (localPath.contains('"') || localPath.contains('\r') || localPath.contains('\n')) {
        outError = QObject::tr("Caminho de áudio inválido.");
        return false;
    }
    StopAudio();
    QString nativePath = localPath;
    nativePath.replace('/', '\\');
    std::wstring openCmd = L"open \"" + nativePath.toStdWString() + L"\" alias pudim_nft_audio";
    MCIERROR err = mciSendStringW(openCmd.c_str(), nullptr, 0, nullptr);
    if (err != 0) {
        outError = QObject::tr("Formato de áudio não suportado pelo player nativo do Windows. Use o botão \"Abrir / Baixar\".");
        return false;
    }
    mciSendStringW(L"set pudim_nft_audio time format milliseconds", nullptr, 0, nullptr);
    err = mciSendStringW(L"play pudim_nft_audio", nullptr, 0, nullptr);
    if (err != 0) {
        StopAudio();
        outError = QObject::tr("Não foi possível reproduzir o áudio.");
        return false;
    }
    return true;
#else
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(localPath))) {
        outError = QObject::tr("Não foi possível abrir o player de áudio.");
        return false;
    }
    return true;
#endif
}

bool GetAudioProgress(int& outPosMs, int& outLenMs, bool& outPlaying)
{
    outPosMs = 0;
    outLenMs = 0;
    outPlaying = false;
#ifdef _WIN32
    wchar_t modeBuf[64] = {0};
    if (mciSendStringW(L"status pudim_nft_audio mode", modeBuf, 63, nullptr) != 0) {
        return false;
    }
    outPlaying = (QString::fromWCharArray(modeBuf).compare("playing", Qt::CaseInsensitive) == 0);
    wchar_t posBuf[64] = {0};
    wchar_t lenBuf[64] = {0};
    if (mciSendStringW(L"status pudim_nft_audio position", posBuf, 63, nullptr) == 0) {
        outPosMs = QString::fromWCharArray(posBuf).toInt();
    }
    if (mciSendStringW(L"status pudim_nft_audio length", lenBuf, 63, nullptr) == 0) {
        outLenMs = QString::fromWCharArray(lenBuf).toInt();
    }
    return true;
#else
    return false;
#endif
}

void StopAudio()
{
#ifdef _WIN32
    mciSendStringW(L"stop pudim_nft_audio", nullptr, 0, nullptr);
    mciSendStringW(L"close pudim_nft_audio", nullptr, 0, nullptr);
#endif
}

} // namespace nftmedia
