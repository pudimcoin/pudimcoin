#include <qt/marketplacepage.h>

#include <qt/clientmodel.h>
#include <qt/guiutil.h>
#include <qt/nftmedia.h>
#include <qt/platformstyle.h>
#include <qt/rpcconsole.h>
#include <qt/transactiontablemodel.h>
#include <qt/walletmodel.h>

#include <univalue.h>

#include <QApplication>
#include <QBuffer>
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QMovie>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QShowEvent>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStyle>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <functional>
#include <set>
#include <thread>

namespace {

struct MarketGuiEvent : public QEvent {
    static constexpr QEvent::Type kType = static_cast<QEvent::Type>(QEvent::User + 102);
    std::function<void()> fn;
    explicit MarketGuiEvent(std::function<void()> f) : QEvent(kType), fn(std::move(f)) {}
};

class MarketGuiDispatcher : public QObject {
public:
    explicit MarketGuiDispatcher(QObject* parent = nullptr) : QObject(parent) {}
protected:
    bool event(QEvent* e) override
    {
        if (e->type() == MarketGuiEvent::kType) {
            auto* cb = static_cast<MarketGuiEvent*>(e);
            if (cb->fn) cb->fn();
            return true;
        }
        return QObject::event(e);
    }
};

MarketGuiDispatcher* GetMarketDispatcher()
{
    static MarketGuiDispatcher* d = new MarketGuiDispatcher(QCoreApplication::instance());
    return d;
}

void PostToMarketGui(std::function<void()> fn)
{
    QCoreApplication::postEvent(GetMarketDispatcher(), new MarketGuiEvent(std::move(fn)));
}

class ClickableCard : public QFrame {
public:
    explicit ClickableCard(std::function<void()> onClick, QWidget* parent = nullptr)
        : QFrame(parent), m_onClick(std::move(onClick))
    {
        setCursor(Qt::PointingHandCursor);
    }
protected:
    void mousePressEvent(QMouseEvent* e) override
    {
        if (e->button() == Qt::LeftButton && m_onClick) {
            m_onClick();
        }
        QFrame::mousePressEvent(e);
    }
private:
    std::function<void()> m_onClick;
};

std::string QuoteRpcArg(const QString& s)
{
    UniValue v(UniValue::VSTR, s.toStdString());
    return v.write();
}

bool IsSafeHexHash(const QString& hashHex)
{
    if (hashHex.size() != 64) return false;
    for (QChar c : hashHex) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        if (!ok) return false;
    }
    return true;
}

QString GetNftCacheDir()
{
    QString base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (base.isEmpty()) base = QDir::tempPath();
    QDir dir(base + "/pudimcoin_nft_cache");
    if (!dir.exists()) dir.mkpath(".");
    return dir.absolutePath();
}

QString FindCachedFileByHash(const QString& hashHex)
{
    if (!IsSafeHexHash(hashHex)) return QString();
    QDir dir(GetNftCacheDir());
    QStringList matches = dir.entryList({hashHex.toLower() + ".*"}, QDir::Files);
    return matches.isEmpty() ? QString() : dir.absoluteFilePath(matches.first());
}

QString SaveCachedFile(const QString& hashHex, const QByteArray& data, const QString& ext)
{
    if (!IsSafeHexHash(hashHex)) return QString();
    QString path = GetNftCacheDir() + "/" + hashHex.toLower() + ext;
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(data);
        f.close();
        return path;
    }
    return QString();
}

} // namespace

MarketplacePage::MarketplacePage(const PlatformStyle* _platformStyle, QWidget* parent)
    : QWidget(parent), platformStyle(_platformStyle)
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(12, 12, 12, 12);
    mainLayout->setSpacing(10);

    QHBoxLayout* headerLayout = new QHBoxLayout();
    headerLayout->addWidget(GUIUtil::createInfoLabel(
        tr("Marketplace"),
        tr("Compre NFTs diretamente da blockchain da Pudimcoin. O pagamento em PUDIM e a transferência do NFT acontecem juntos na mesma transação."),
        false, true, this));
    headerLayout->addStretch();

    searchEdit = new QLineEdit(this);
    searchEdit->setPlaceholderText(tr("Buscar NFT, coleção ou @vendedor..."));
    searchEdit->setMaximumWidth(230);
    filterCombo = new QComboBox(this);
    filterCombo->addItem(tr("Todos"), "all");
    filterCombo->addItem(tr("Públicos"), "public");
    filterCombo->addItem(tr("Privados"), "private");
    QPushButton* refreshBtn = new QPushButton(tr("Atualizar"), this);

    headerLayout->addWidget(searchEdit);
    headerLayout->addWidget(filterCombo);
    headerLayout->addWidget(refreshBtn);
    mainLayout->addLayout(headerLayout);

    QSplitter* splitter = new QSplitter(Qt::Horizontal, this);

    gridScroll = new QScrollArea(splitter);
    gridScroll->setWidgetResizable(true);
    gridScroll->setFrameShape(QFrame::NoFrame);
    gridScroll->setMinimumWidth(200);
    gridContainer = new QWidget(gridScroll);
    gridLayout = new QGridLayout(gridContainer);
    gridLayout->setContentsMargins(4, 4, 4, 4);
    gridLayout->setSpacing(10);
    gridLayout->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    gridScroll->setWidget(gridContainer);
    splitter->addWidget(gridScroll);

    QFrame* detailFrame = new QFrame(splitter);
    detailFrame->setFrameShape(QFrame::StyledPanel);
    detailFrame->setMinimumWidth(220);
    detailFrame->setStyleSheet("QFrame { background-color: #f4f6f9; border: 1px solid #d5dce4; border-radius: 6px; } "
                               "QLabel { border: none; background: transparent; }");
    QVBoxLayout* detailLayout = new QVBoxLayout(detailFrame);
    detailLayout->setContentsMargins(12, 12, 12, 12);
    detailLayout->setSpacing(6);

    previewStack = new QStackedWidget(detailFrame);
    previewStack->setFixedHeight(210);
    previewStack->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);

    previewLabel = new QLabel(tr("Selecione um NFT"), previewStack);
    previewLabel->setTextFormat(Qt::PlainText);
    previewLabel->setAlignment(Qt::AlignCenter);
    previewLabel->setWordWrap(true);
    previewLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    previewLabel->setStyleSheet("QLabel { background-color: #e4e8ee; border: 1px solid #c9d1db; border-radius: 4px; color: #555; padding: 0px; }");
    previewStack->addWidget(previewLabel);

    audioPlayerWidget = new QWidget(previewStack);
    audioPlayerWidget->setObjectName("marketAudioCard");
    audioPlayerWidget->setStyleSheet("QWidget#marketAudioCard { background-color: #1f2630; border: 1px solid #354152; border-radius: 6px; }");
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
    detailLayout->addWidget(previewStack);

    audioTimer = new QTimer(this);
    audioTimer->setInterval(250);
    connect(audioTimer, &QTimer::timeout, this, [this]() {
        int posMs = 0, lenMs = 0;
        bool playing = false;
        if (!nftmedia::GetAudioProgress(posMs, lenMs, playing)) return;
        auto fmt = [](int ms) {
            int secs = ms / 1000;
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

    forceDownloadBtn = new QPushButton(tr("Baixar e carregar (> 200 MB)"), detailFrame);
    forceDownloadBtn->setVisible(false);
    detailLayout->addWidget(forceDownloadBtn);

    openLinkBtn = new QPushButton(tr("Abrir / Baixar arquivo"), detailFrame);
    openLinkBtn->setVisible(false);
    detailLayout->addWidget(openLinkBtn);

    hashBadgeLabel = new QLabel(detailFrame);
    hashBadgeLabel->setTextFormat(Qt::PlainText);
    hashBadgeLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    hashBadgeLabel->setWordWrap(true);
    hashBadgeLabel->setVisible(false);
    detailLayout->addWidget(hashBadgeLabel);

    detailNameLabel = new QLabel(detailFrame);
    detailNameLabel->setTextFormat(Qt::PlainText);
    detailNameLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    QFont nf = detailNameLabel->font();
    nf.setBold(true);
    nf.setPointSize(nf.pointSize() + 2);
    detailNameLabel->setFont(nf);
    detailNameLabel->setWordWrap(true);
    detailLayout->addWidget(detailNameLabel);

    detailPriceLabel = new QLabel(detailFrame);
    detailPriceLabel->setTextFormat(Qt::PlainText);
    detailPriceLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    detailPriceLabel->setStyleSheet("QLabel { color: #1d4ed8; font-weight: bold; font-size: 14px; }");
    detailLayout->addWidget(detailPriceLabel);

    detailSellerLabel = new QLabel(detailFrame);
    detailSellerLabel->setTextFormat(Qt::PlainText);
    detailSellerLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    detailSellerLabel->setWordWrap(true);
    detailLayout->addWidget(detailSellerLabel);

    detailCreatorLabel = new QLabel(detailFrame);
    detailCreatorLabel->setTextFormat(Qt::PlainText);
    detailCreatorLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    detailCreatorLabel->setWordWrap(true);
    detailLayout->addWidget(detailCreatorLabel);

    detailCollectionLabel = new QLabel(detailFrame);
    detailCollectionLabel->setTextFormat(Qt::PlainText);
    detailCollectionLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    detailCollectionLabel->setStyleSheet("QLabel { color: #555; }");
    detailCollectionLabel->setWordWrap(true);
    detailLayout->addWidget(detailCollectionLabel);

    detailAccessLabel = new QLabel(detailFrame);
    detailAccessLabel->setTextFormat(Qt::PlainText);
    detailAccessLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    detailAccessLabel->setWordWrap(true);
    detailLayout->addWidget(detailAccessLabel);

    detailDescLabel = new QLabel(detailFrame);
    detailDescLabel->setTextFormat(Qt::PlainText);
    detailDescLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    detailDescLabel->setWordWrap(true);
    detailLayout->addWidget(detailDescLabel);

    detailLayout->addStretch();

    buyBtn = new QPushButton(tr("Comprar NFT"), detailFrame);
    buyBtn->setEnabled(false);
    buyBtn->setMinimumHeight(34);
    detailLayout->addWidget(buyBtn);

    splitter->addWidget(detailFrame);
    splitter->setStretchFactor(0, 4);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({720, 260});
    mainLayout->addWidget(splitter, 1);

    connect(splitter, &QSplitter::splitterMoved, this, [this](int, int) {
        relayoutGrid();
        updateDetailScaling();
    });

    connect(refreshBtn, &QPushButton::clicked, this, &MarketplacePage::refreshListings);
    connect(searchEdit, &QLineEdit::textChanged, this, &MarketplacePage::rebuildGrid);
    connect(filterCombo, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this, &MarketplacePage::rebuildGrid);
    connect(buyBtn, &QPushButton::clicked, this, &MarketplacePage::onBuyClicked);
    connect(playAudioBtn, &QPushButton::clicked, this, &MarketplacePage::onPlayAudioClicked);
    connect(forceDownloadBtn, &QPushButton::clicked, this, &MarketplacePage::onForceDownloadClicked);
    connect(openLinkBtn, &QPushButton::clicked, this, &MarketplacePage::onOpenLinkClicked);
}

MarketplacePage::~MarketplacePage()
{
    nftmedia::StopAudio();
    clearDetailPreview();
}

void MarketplacePage::setClientModel(ClientModel* _clientModel)
{
    clientModel = _clientModel;
    if (clientModel) {
        connect(clientModel, &ClientModel::numBlocksChanged, this, &MarketplacePage::refreshListings);
        refreshListings();
    }
}

void MarketplacePage::setWalletModel(WalletModel* _walletModel)
{
    walletModel = _walletModel;
    if (walletModel) {
        if (walletModel->getTransactionTableModel()) {
            connect(walletModel->getTransactionTableModel(), &TransactionTableModel::rowsInserted, this, &MarketplacePage::refreshListings);
        }
        refreshListings();
    }
}

bool MarketplacePage::executeWalletRpc(const std::string& command, QString& outJson, QString& outError) const
{
    if (!walletModel) {
        outError = tr("Carteira não carregada.");
        return false;
    }
    std::string result;
    std::string filtered_cmd;
    try {
        if (!RPCConsole::RPCExecuteCommandLine(walletModel->node(), result, command, &filtered_cmd, walletModel)) {
            outError = tr("Falha ao interpretar comando RPC.");
            return false;
        }
    } catch (const UniValue& objError) {
        const UniValue& msg = find_value(objError, "message");
        outError = QString::fromStdString(msg.isStr() ? msg.get_str() : objError.write());
        return false;
    } catch (const std::exception& e) {
        outError = QString::fromStdString(e.what());
        return false;
    }
    outJson = QString::fromStdString(result);
    return true;
}

void MarketplacePage::clearDetailPreview()
{
    nftmedia::StopAudio();
    if (audioTimer) audioTimer->stop();
    audioPlaying = false;
    currentAudioPath.clear();
    if (playAudioBtn) playAudioBtn->setText(QString::fromUtf8("\u25B6"));
    if (audioProgressBar) audioProgressBar->setValue(0);
    if (audioTimeLabel) audioTimeLabel->setText("00:00 / 00:00");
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
    previewLabel->setPixmap(QPixmap());
}

void MarketplacePage::updateDetailScaling()
{
    QSize box = previewLabel->contentsRect().size();
    if (box.width() < 20 || box.height() < 20) return;

    if (!currentFullPixmap.isNull()) {
        previewLabel->setPixmap(currentFullPixmap.scaled(box, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    } else if (activeMovie && activeMovie->isValid()) {
        QSize orig = activeMovie->frameRect().size();
        if (orig.isValid() && !orig.isEmpty()) {
            activeMovie->setScaledSize(orig.scaled(box, Qt::KeepAspectRatio));
        } else {
            activeMovie->setScaledSize(box);
        }
    }
}

void MarketplacePage::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    QTimer::singleShot(0, this, [this]() {
        relayoutGrid();
        updateDetailScaling();
    });
}

void MarketplacePage::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    relayoutGrid();
    updateDetailScaling();
}

void MarketplacePage::relayoutGrid()
{
    if (m_cardWidgets.empty() || !gridScroll || !gridLayout) return;
    int availW = gridScroll->viewport()->width();
    if (availW < 180) availW = 540;
    const int cardStep = 172 + gridLayout->horizontalSpacing();
    const int cols = std::max(1, (availW - 8) / cardStep);
    if (cols == currentGridCols) return;
    currentGridCols = cols;

    for (QWidget* card : m_cardWidgets) {
        gridLayout->removeWidget(card);
    }
    for (int pos = 0; pos < static_cast<int>(m_cardWidgets.size()); ++pos) {
        gridLayout->addWidget(m_cardWidgets[pos], pos / cols, pos % cols);
    }
}

void MarketplacePage::refreshListings()
{
    if (!walletModel) return;

    QString myNftsJson, myNftsErr;
    std::set<QString> myNftIds;
    if (executeWalletRpc("listmynfts", myNftsJson, myNftsErr)) {
        UniValue myArr;
        if (myArr.read(myNftsJson.toStdString()) && myArr.isArray()) {
            for (size_t i = 0; i < myArr.size(); ++i) {
                myNftIds.insert(QString::fromStdString(find_value(myArr[i], "nft_id").get_str()));
            }
        }
    }

    QString mktJson, mktErr;
    m_listings.clear();
    if (executeWalletRpc("listlistings 200 0", mktJson, mktErr)) {
        UniValue arr;
        if (arr.read(mktJson.toStdString()) && arr.isArray()) {
            for (size_t i = 0; i < arr.size(); ++i) {
                const UniValue& obj = arr[i];
                ListingItem li;
                li.nft_id = QString::fromStdString(find_value(obj, "nft_id").get_str());
                li.is_mine = (myNftIds.count(li.nft_id) > 0);
                li.name = QString::fromStdString(find_value(obj, "name").get_str());
                li.collection_name = QString::fromStdString(find_value(obj, "collection_name").get_str());
                li.seller_address = QString::fromStdString(find_value(obj, "seller_address").get_str());
                li.seller_handle = QString::fromStdString(find_value(obj, "seller_handle").get_str());
                li.creator_address = QString::fromStdString(find_value(obj, "creator_address").get_str());
                li.creator_handle = QString::fromStdString(find_value(obj, "creator_handle").get_str());
                li.description = QString::fromStdString(find_value(obj, "description").get_str());
                li.uri = QString::fromStdString(find_value(obj, "uri").get_str());
                li.content_hash = QString::fromStdString(find_value(obj, "content_hash").get_str());
                li.price = find_value(obj, "price").get_real();
                li.restricted = find_value(obj, "restricted").get_bool();
                const UniValue& buyers = find_value(obj, "allowed_buyers");
                if (buyers.isArray()) {
                    QStringList blist;
                    for (size_t j = 0; j < buyers.size(); ++j) {
                        QString bh = QString::fromStdString(find_value(buyers[j], "handle").get_str());
                        QString ba = QString::fromStdString(find_value(buyers[j], "address").get_str());
                        blist << (bh.isEmpty() ? ba : bh);
                    }
                    li.allowed_buyers_text = blist.join(", ");
                }
                m_listings.push_back(std::move(li));
            }
        }
    }
    rebuildGrid();
}

void MarketplacePage::loadCardThumbAsync(const QString& nftId, const QString& uri, const QString& expectedHash, QLabel* thumbLabel, uint64_t gridGen)
{
    auto applyThumb = [](QLabel* lbl, const QByteArray& data, const QString& u, const QString& ct) {
        const nftmedia::MediaKind kind = nftmedia::DetectMediaKind(data, u, ct);
        if (kind == nftmedia::MediaKind::Image || kind == nftmedia::MediaKind::Gif) {
            QByteArray copy = data;
            QBuffer buf(&copy);
            buf.open(QIODevice::ReadOnly);
            QImageReader reader(&buf);
            QSize sz = reader.size();
            if (!sz.isValid() || (sz.width() <= 4096 && sz.height() <= 4096 && static_cast<int64_t>(sz.width()) * sz.height() <= 16777216)) {
                QPixmap pix;
                if (pix.loadFromData(data) && !pix.isNull()) {
                    lbl->setText("");
                    lbl->setPixmap(pix.scaled(lbl->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
                    return;
                }
            }
        }
        if (kind == nftmedia::MediaKind::Audio) {
            lbl->setPixmap(QPixmap());
            lbl->setStyleSheet("QLabel { background-color: #1f2630; color: #3b82f6; border-radius: 4px; font-size: 32px; font-weight: bold; }");
            lbl->setText(QString::fromUtf8("\u25B6"));
            return;
        }
        lbl->setText("");
        lbl->setPixmap(QApplication::style()->standardIcon(QStyle::SP_FileIcon).pixmap(56, 56));
    };

    QString cached = FindCachedFileByHash(expectedHash);
    if (!cached.isEmpty()) {
        QFile f(cached);
        if (f.open(QIODevice::ReadOnly)) {
            QByteArray d = f.readAll();
            f.close();
            if (nftmedia::ComputeSha256Hex(d).compare(expectedHash, Qt::CaseInsensitive) == 0) {
                applyThumb(thumbLabel, d, uri, QString());
                return;
            }
        }
    }

    GetMarketDispatcher();
    QPointer<MarketplacePage> self(this);
    QPointer<QLabel> lblPtr(thumbLabel);
    std::thread([self, lblPtr, gridGen, uri, expectedHash, applyThumb]() {
        QByteArray data;
        QString ct, err;
        bool tooLarge = false;
        bool ok = nftmedia::DownloadUrl(uri, data, ct, err, nftmedia::AUTO_DOWNLOAD_MAX_BYTES, &tooLarge);
        if (ok && nftmedia::ComputeSha256Hex(data).compare(expectedHash, Qt::CaseInsensitive) == 0) {
            const nftmedia::MediaKind kind = nftmedia::DetectMediaKind(data, uri, ct);
            if (kind != nftmedia::MediaKind::Other) {
                SaveCachedFile(expectedHash, data, nftmedia::SuggestedExtension(data, uri, kind));
            }
        } else {
            ok = false;
        }
        PostToMarketGui([self, lblPtr, gridGen, ok, data, uri, ct, tooLarge, applyThumb]() {
            if (!self || !lblPtr || self->gridGenSeq.load() != gridGen) return;
            if (!ok) {
                lblPtr->setText(tooLarge ? tr("> 200 MB") : "");
                if (!tooLarge) {
                    lblPtr->setPixmap(QApplication::style()->standardIcon(QStyle::SP_FileIcon).pixmap(48, 48));
                }
                return;
            }
            applyThumb(lblPtr.data(), data, uri, ct);
        });
    }).detach();
}

void MarketplacePage::rebuildGrid()
{
    const uint64_t gen = ++gridGenSeq;
    while (QLayoutItem* item = gridLayout->takeAt(0)) {
        if (item->widget()) delete item->widget();
        delete item;
    }
    m_cardWidgets.clear();
    m_filteredIndices.clear();

    const QString query = searchEdit->text().trimmed().toLower();
    const QString mode = filterCombo->currentData().toString();

    for (int i = 0; i < static_cast<int>(m_listings.size()); ++i) {
        const auto& l = m_listings[i];
        if (mode == "public" && l.restricted) continue;
        if (mode == "private" && !l.restricted) continue;
        if (!query.isEmpty()) {
            const bool match = l.name.toLower().contains(query) ||
                               l.collection_name.toLower().contains(query) ||
                               l.seller_handle.toLower().contains(query) ||
                               l.seller_address.toLower().contains(query);
            if (!match) continue;
        }
        m_filteredIndices.push_back(i);
    }

    if (m_filteredIndices.empty()) {
        QLabel* emptyLbl = new QLabel(tr("Nenhum NFT anunciado no Marketplace."), gridContainer);
        emptyLbl->setStyleSheet("QLabel { color: #666; padding: 20px; }");
        gridLayout->addWidget(emptyLbl, 0, 0);
        selectListing(-1);
        return;
    }

    int availW = gridScroll->viewport()->width();
    if (availW < 180) availW = 540;
    const int cardStep = 172 + gridLayout->horizontalSpacing();
    const int cols = std::max(1, (availW - 8) / cardStep);
    currentGridCols = cols;
    int restoreIdx = 0;
    for (int pos = 0; pos < static_cast<int>(m_filteredIndices.size()); ++pos) {
        const int idx = m_filteredIndices[pos];
        const auto& l = m_listings[idx];
        if (!selectedNftId.isEmpty() && l.nft_id == selectedNftId) {
            restoreIdx = pos;
        }

        ClickableCard* card = new ClickableCard([this, pos]() { selectListing(pos); }, gridContainer);
        card->setFixedSize(172, 220);
        card->setObjectName("mktCard");
        card->setStyleSheet("QFrame#mktCard { background-color: #ffffff; border: 1px solid #d5dce4; border-radius: 6px; } "
                            "QFrame#mktCard:hover { border: 1px solid #3b82f6; }");

        QVBoxLayout* cl = new QVBoxLayout(card);
        cl->setContentsMargins(6, 6, 6, 6);
        cl->setSpacing(4);

        QLabel* thumb = new QLabel(card);
        thumb->setFixedSize(158, 138);
        thumb->setAlignment(Qt::AlignCenter);
        thumb->setTextFormat(Qt::PlainText);
        thumb->setStyleSheet("QLabel { background-color: #e4e8ee; border-radius: 4px; color: #666; }");
        thumb->setText("...");
        cl->addWidget(thumb);

        QLabel* titleLbl = new QLabel(l.name, card);
        titleLbl->setTextFormat(Qt::PlainText);
        titleLbl->setStyleSheet("QLabel { font-weight: bold; font-size: 12px; color: #111; border: none; background: transparent; }");
        cl->addWidget(titleLbl);

        QString priceText = QString::number(l.price, 'f', 2) + " PUDIM";
        if (l.restricted) priceText += tr(" • Privado");
        QLabel* priceLbl = new QLabel(priceText, card);
        priceLbl->setTextFormat(Qt::PlainText);
        priceLbl->setStyleSheet("QLabel { color: #1d4ed8; font-weight: bold; font-size: 11px; border: none; background: transparent; }");
        cl->addWidget(priceLbl);

        QString sellerTxt = l.seller_handle.isEmpty() ? l.seller_address.left(14) + "..." : l.seller_handle;
        QLabel* sellerLbl = new QLabel(sellerTxt, card);
        sellerLbl->setTextFormat(Qt::PlainText);
        sellerLbl->setStyleSheet("QLabel { color: #666; font-size: 10px; border: none; background: transparent; }");
        cl->addWidget(sellerLbl);

        gridLayout->addWidget(card, pos / cols, pos % cols);
        m_cardWidgets.push_back(card);
        loadCardThumbAsync(l.nft_id, l.uri, l.content_hash, thumb, gen);
    }

    selectListing(restoreIdx);
    QTimer::singleShot(0, this, [this]() {
        relayoutGrid();
    });
}

void MarketplacePage::selectListing(int filteredPos)
{
    selectedIndex = filteredPos;
    for (int i = 0; i < static_cast<int>(m_cardWidgets.size()); ++i) {
        if (i == filteredPos) {
            m_cardWidgets[i]->setStyleSheet("QFrame#mktCard { background-color: #eff6ff; border: 2px solid #2563eb; border-radius: 6px; }");
        } else {
            m_cardWidgets[i]->setStyleSheet("QFrame#mktCard { background-color: #ffffff; border: 1px solid #d5dce4; border-radius: 6px; } "
                                            "QFrame#mktCard:hover { border: 1px solid #3b82f6; }");
        }
    }

    if (filteredPos < 0 || filteredPos >= static_cast<int>(m_filteredIndices.size())) {
        ++detailLoadSeq;
        selectedNftId.clear();
        currentRenderedNftId.clear();
        clearDetailPreview();
        previewLabel->setText(tr("Selecione um NFT"));
        hashBadgeLabel->setVisible(false);
        detailNameLabel->clear();
        detailPriceLabel->clear();
        detailSellerLabel->clear();
        detailCreatorLabel->clear();
        detailCollectionLabel->clear();
        detailAccessLabel->clear();
        detailDescLabel->clear();
        buyBtn->setEnabled(false);
        return;
    }

    const auto& l = m_listings[m_filteredIndices[filteredPos]];
    selectedNftId = l.nft_id;

    detailNameLabel->setText(l.name);
    detailPriceLabel->setText(QString::number(l.price, 'f', 4) + " PUDIM");
    detailSellerLabel->setText(tr("Vendedor: %1").arg(l.seller_handle.isEmpty() ? l.seller_address : l.seller_handle));
    detailCreatorLabel->setText(tr("Criador: %1").arg(l.creator_handle.isEmpty() ? l.creator_address : l.creator_handle));
    detailCollectionLabel->setText(l.collection_name.isEmpty() ? tr("Coleção: Avulso") : tr("Coleção: %1").arg(l.collection_name));
    detailAccessLabel->setText(l.restricted ? tr("Venda privada para: %1").arg(l.allowed_buyers_text) : tr("Venda pública (qualquer pessoa pode comprar)"));
    detailDescLabel->setText(l.description.isEmpty() ? tr("Sem descrição.") : l.description);
    buyBtn->setText(l.is_mine ? tr("Cancelar meu anúncio") : tr("Comprar NFT"));
    buyBtn->setEnabled(true);

    if (currentRenderedNftId != l.nft_id) {
        currentRenderedNftId = l.nft_id;
        loadDetailMediaAsync(l.nft_id, l.uri, l.content_hash, false);
    }
}

void MarketplacePage::renderVerifiedDetail(const QByteArray& data, const QString& uri, const QString& contentType, const QString& expectedHash)
{
    clearDetailPreview();
    const nftmedia::MediaKind kind = nftmedia::DetectMediaKind(data, uri, contentType);
    const QString ext = nftmedia::SuggestedExtension(data, uri, kind);
    const QString cachedPath = (kind != nftmedia::MediaKind::Other) ? SaveCachedFile(expectedHash, data, ext) : QString();

    hashBadgeLabel->setVisible(true);
    hashBadgeLabel->setText(tr("✔ Integridade verificada (SHA-256)"));
    hashBadgeLabel->setStyleSheet("QLabel { color: #2e7d32; font-weight: bold; font-size: 11px; }");

    if (kind == nftmedia::MediaKind::Image || kind == nftmedia::MediaKind::Gif) {
        QByteArray copy = data;
        QBuffer buf(&copy);
        buf.open(QIODevice::ReadOnly);
        QImageReader reader(&buf);
        QSize imgSize = reader.size();
        if (imgSize.isValid() && (imgSize.width() > 4096 || imgSize.height() > 4096 ||
            static_cast<int64_t>(imgSize.width()) * imgSize.height() > 16777216)) {
            previewStack->setCurrentIndex(0);
            previewLabel->setText(tr("⚠ Imagem muito grande (%1x%2).").arg(imgSize.width()).arg(imgSize.height()));
            openLinkBtn->setVisible(true);
            return;
        }
    }

    if (kind == nftmedia::MediaKind::Gif && !cachedPath.isEmpty()) {
        activeMovie = new QMovie(cachedPath, QByteArray(), this);
        if (activeMovie->isValid()) {
            previewStack->setCurrentIndex(0);
            previewLabel->setText("");
            previewLabel->setMovie(activeMovie);
            activeMovie->jumpToFrame(0);
            updateDetailScaling();
            activeMovie->start();
            openLinkBtn->setVisible(true);
            return;
        }
        delete activeMovie;
        activeMovie = nullptr;
    }

    if (kind == nftmedia::MediaKind::Image || kind == nftmedia::MediaKind::Gif) {
        QPixmap pix;
        if (pix.loadFromData(data) && !pix.isNull()) {
            previewStack->setCurrentIndex(0);
            currentFullPixmap = std::move(pix);
            previewLabel->setText("");
            updateDetailScaling();
            openLinkBtn->setVisible(true);
            return;
        }
    }

    if (kind == nftmedia::MediaKind::Audio && !cachedPath.isEmpty()) {
        currentAudioPath = cachedPath;
        audioProgressBar->setValue(0);
        audioTimeLabel->setText("00:00 / 00:00");
        previewStack->setCurrentIndex(1);
        openLinkBtn->setVisible(true);
        return;
    }

    previewStack->setCurrentIndex(0);
    previewLabel->setText("");
    previewLabel->setPixmap(QApplication::style()->standardIcon(QStyle::SP_FileIcon).pixmap(96, 96));
    openLinkBtn->setVisible(true);
}

void MarketplacePage::loadDetailMediaAsync(const QString& nftId, const QString& uri, const QString& expectedHash, bool allowLarge)
{
    const uint64_t seq = ++detailLoadSeq;
    clearDetailPreview();

    QString cached = FindCachedFileByHash(expectedHash);
    if (!cached.isEmpty()) {
        QFile f(cached);
        if (f.open(QIODevice::ReadOnly)) {
            QByteArray d = f.readAll();
            f.close();
            if (nftmedia::ComputeSha256Hex(d).compare(expectedHash, Qt::CaseInsensitive) == 0) {
                renderVerifiedDetail(d, uri, QString(), expectedHash);
                return;
            }
        }
    }

    previewLabel->setText(allowLarge ? tr("Baixando arquivo grande...") : tr("Carregando prévia..."));
    hashBadgeLabel->setVisible(false);
    openLinkBtn->setVisible(true);

    GetMarketDispatcher();
    QPointer<MarketplacePage> self(this);
    const qint64 maxBytes = allowLarge ? 0 : nftmedia::AUTO_DOWNLOAD_MAX_BYTES;
    std::thread([self, seq, nftId, uri, expectedHash, maxBytes]() {
        QByteArray data;
        QString ct, err;
        bool tooLarge = false;
        qint64 contentLen = -1;
        bool ok = nftmedia::DownloadUrl(uri, data, ct, err, maxBytes, &tooLarge, &contentLen);
        PostToMarketGui([self, seq, uri, expectedHash, ok, data, ct, err, tooLarge, contentLen]() {
            if (!self || self->detailLoadSeq.load() != seq) return;
            if (!ok) {
                self->clearDetailPreview();
                if (tooLarge) {
                    QString sz = contentLen > 0 ? QString::number(static_cast<double>(contentLen) / (1024.0 * 1024.0), 'f', 1) + " MB" : tr("mais de 200 MB");
                    self->previewLabel->setText(tr("⚠ Arquivo grande (%1).\nClique abaixo para baixar.").arg(sz));
                    self->forceDownloadBtn->setText(tr("Baixar e carregar (%1)").arg(sz));
                    self->forceDownloadBtn->setVisible(true);
                    self->openLinkBtn->setVisible(true);
                    return;
                }
                self->previewLabel->setText(tr("⚠ Link indisponível."));
                self->openLinkBtn->setVisible(true);
                return;
            }
            if (nftmedia::ComputeSha256Hex(data).compare(expectedHash, Qt::CaseInsensitive) != 0) {
                self->clearDetailPreview();
                self->previewLabel->setText(tr("⚠ Arquivo bloqueado: SHA-256 diferente do registrado."));
                self->openLinkBtn->setVisible(true);
                return;
            }
            self->renderVerifiedDetail(data, uri, ct, expectedHash);
        });
    }).detach();
}

void MarketplacePage::onBuyClicked()
{
    if (selectedIndex < 0 || selectedIndex >= static_cast<int>(m_filteredIndices.size()) || !walletModel) return;
    const auto& l = m_listings[m_filteredIndices[selectedIndex]];

    if (l.is_mine) {
        auto reply = QMessageBox::question(this, tr("Cancelar anúncio"),
            tr("Deseja cancelar o anúncio de \"%1\" no Marketplace?").arg(l.name),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
        if (reply != QMessageBox::Yes) return;

        WalletModel::UnlockContext ctx(walletModel->requestUnlock());
        if (!ctx.isValid()) return;

        QString outJson, outErr;
        if (!executeWalletRpc("cancellisting " + QuoteRpcArg(l.nft_id), outJson, outErr)) {
            QMessageBox::critical(this, tr("Erro ao cancelar anúncio"), outErr);
            return;
        }
        QMessageBox::information(this, tr("Anúncio cancelado"), tr("O anúncio de \"%1\" foi cancelado!").arg(l.name));
        refreshListings();
        return;
    }

    auto reply = QMessageBox::question(this, tr("Confirmar compra de NFT"),
        tr("Deseja comprar \"%1\" por %2 PUDIM?\n\nO pagamento e a transferência do NFT acontecem juntos na mesma transação.").arg(l.name, QString::number(l.price, 'f', 4)),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
    if (reply != QMessageBox::Yes) return;

    WalletModel::UnlockContext ctx(walletModel->requestUnlock());
    if (!ctx.isValid()) return;

    QString outJson, outErr;
    if (!executeWalletRpc("buynft " + QuoteRpcArg(l.nft_id), outJson, outErr)) {
        QMessageBox::critical(this, tr("Erro ao comprar NFT"), outErr);
        return;
    }
    QMessageBox::information(this, tr("Compra enviada"), tr("A compra do NFT \"%1\" foi enviada para a rede!").arg(l.name));
    refreshListings();
}

void MarketplacePage::onPlayAudioClicked()
{
    if (currentAudioPath.isEmpty()) return;
    if (audioPlaying) {
        nftmedia::StopAudio();
        audioTimer->stop();
        audioPlaying = false;
        playAudioBtn->setText(QString::fromUtf8("\u25B6"));
        audioProgressBar->setValue(0);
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

void MarketplacePage::onOpenLinkClicked()
{
    if (selectedIndex < 0 || selectedIndex >= static_cast<int>(m_filteredIndices.size())) return;
    const QString url = nftmedia::ResolveHttpUrl(m_listings[m_filteredIndices[selectedIndex]].uri);
    if (!url.isEmpty()) QDesktopServices::openUrl(QUrl(url));
}

void MarketplacePage::onForceDownloadClicked()
{
    if (selectedIndex < 0 || selectedIndex >= static_cast<int>(m_filteredIndices.size())) return;
    const auto& l = m_listings[m_filteredIndices[selectedIndex]];
    loadDetailMediaAsync(l.nft_id, l.uri, l.content_hash, true);
}
