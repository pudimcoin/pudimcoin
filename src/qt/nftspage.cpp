#include <qt/nftspage.h>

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
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImageReader>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMovie>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStyle>
#include <QTableWidget>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <functional>
#include <memory>
#include <thread>

namespace {

struct GuiCallbackEvent : public QEvent {
    static constexpr QEvent::Type kType = static_cast<QEvent::Type>(QEvent::User + 101);
    std::function<void()> fn;
    explicit GuiCallbackEvent(std::function<void()> f) : QEvent(kType), fn(std::move(f)) {}
};

class GuiDispatcher : public QObject {
public:
    explicit GuiDispatcher(QObject* parent = nullptr) : QObject(parent) {}
protected:
    bool event(QEvent* e) override
    {
        if (e->type() == GuiCallbackEvent::kType) {
            auto* cb = static_cast<GuiCallbackEvent*>(e);
            if (cb->fn) cb->fn();
            return true;
        }
        return QObject::event(e);
    }
};

GuiDispatcher* GetGuiDispatcher()
{
    static GuiDispatcher* dispatcher = new GuiDispatcher(QCoreApplication::instance());
    return dispatcher;
}

void PostToGui(std::function<void()> fn)
{
    QCoreApplication::postEvent(GetGuiDispatcher(), new GuiCallbackEvent(std::move(fn)));
}

std::string QuoteRpcArg(const QString& s)
{
    UniValue v(UniValue::VSTR, s.toStdString());
    return v.write();
}

QString GetNftCacheDir()
{
    QString base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (base.isEmpty()) base = QDir::tempPath();
    QDir dir(base + "/pudimcoin_nft_cache");
    if (!dir.exists()) dir.mkpath(".");
    return dir.absolutePath();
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

QString FindCachedFileByHash(const QString& hashHex)
{
    if (!IsSafeHexHash(hashHex)) return QString();
    QDir dir(GetNftCacheDir());
    QStringList matches = dir.entryList({hashHex.toLower() + ".*"}, QDir::Files);
    if (!matches.isEmpty()) {
        return dir.absoluteFilePath(matches.first());
    }
    return QString();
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

NftsPage::NftsPage(const PlatformStyle* _platformStyle, QWidget* parent)
    : QWidget(parent), platformStyle(_platformStyle)
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(12, 12, 12, 12);
    mainLayout->setSpacing(10);

    QHBoxLayout* headerLayout = new QHBoxLayout();
    QWidget* titleWidget = GUIUtil::createInfoLabel(
        tr("NFTs e Coleções"),
        tr("NFTs são itens digitais únicos registrados diretamente na blockchain da Pudimcoin. "
           "Cada NFT guarda o link do arquivo e seu hash SHA-256 imutável. Você pode criar coleções (25 PUDIM), criar NFTs (10 PUDIM), enviar/dar, trocar o link por uma cópia idêntica ou queimar."),
        false, true, this);
    headerLayout->addWidget(titleWidget);
    headerLayout->addStretch();

    QPushButton* mintBtn = new QPushButton(tr("Criar NFT"), this);
    QPushButton* createColBtn = new QPushButton(tr("Nova Coleção"), this);
    QPushButton* refreshBtn = new QPushButton(tr("Atualizar"), this);
    if (platformStyle && platformStyle->getImagesOnButtons()) {
        mintBtn->setIcon(platformStyle->SingleColorIcon(":/icons/add"));
        createColBtn->setIcon(platformStyle->SingleColorIcon(":/icons/add"));
    }
    headerLayout->addWidget(mintBtn);
    headerLayout->addWidget(createColBtn);
    headerLayout->addWidget(refreshBtn);
    mainLayout->addLayout(headerLayout);

    tabs = new QTabWidget(this);

    // Aba 1: Meus NFTs
    QWidget* nftsTab = new QWidget(this);
    QHBoxLayout* nftsTabLayout = new QHBoxLayout(nftsTab);
    nftsTabLayout->setContentsMargins(8, 8, 8, 8);

    QSplitter* splitter = new QSplitter(Qt::Horizontal, nftsTab);

    nftTable = new QTableWidget(0, 3, splitter);
    nftTable->setMinimumWidth(160);
    nftTable->setHorizontalHeaderLabels({tr("Nome"), tr("Coleção"), tr("Status")});
    nftTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    nftTable->setSelectionMode(QAbstractItemView::SingleSelection);
    nftTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    nftTable->verticalHeader()->setVisible(false);
    nftTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    nftTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    nftTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    splitter->addWidget(nftTable);

    QFrame* detailFrame = new QFrame(splitter);
    detailFrame->setFrameShape(QFrame::StyledPanel);
    detailFrame->setMinimumWidth(220);
    detailFrame->setStyleSheet("QFrame { background-color: #f4f6f9; border: 1px solid #d5dce4; border-radius: 6px; } "
                               "QLabel { border: none; background: transparent; }");
    QVBoxLayout* detailLayout = new QVBoxLayout(detailFrame);
    detailLayout->setContentsMargins(12, 12, 12, 12);
    detailLayout->setSpacing(6);

    previewStack = new QStackedWidget(detailFrame);
    previewStack->setFixedHeight(220);
    previewStack->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);

    previewLabel = new QLabel(tr("Selecione um NFT"), previewStack);
    previewLabel->setTextFormat(Qt::PlainText);
    previewLabel->setAlignment(Qt::AlignCenter);
    previewLabel->setWordWrap(true);
    previewLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    previewLabel->setStyleSheet("QLabel { background-color: #e4e8ee; border: 1px solid #c9d1db; border-radius: 4px; color: #555; padding: 0px; }");
    previewStack->addWidget(previewLabel);

    audioPlayerWidget = new QWidget(previewStack);
    audioPlayerWidget->setStyleSheet("QWidget#audioPlayerCard { background-color: #1f2630; border: 1px solid #354152; border-radius: 6px; }");
    audioPlayerWidget->setObjectName("audioPlayerCard");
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
    QHBoxLayout* playBtnRow = new QHBoxLayout();
    playBtnRow->addStretch();
    playBtnRow->addWidget(playAudioBtn);
    playBtnRow->addStretch();
    audioLayout->addLayout(playBtnRow);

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
    QFont nameFont = detailNameLabel->font();
    nameFont.setBold(true);
    nameFont.setPointSize(nameFont.pointSize() + 2);
    detailNameLabel->setFont(nameFont);
    detailNameLabel->setWordWrap(true);
    detailLayout->addWidget(detailNameLabel);

    detailCreatorLabel = new QLabel(detailFrame);
    detailCreatorLabel->setTextFormat(Qt::PlainText);
    detailCreatorLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    detailCreatorLabel->setStyleSheet("QLabel { color: #333; font-weight: bold; }");
    detailCreatorLabel->setWordWrap(true);
    detailCreatorLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    detailLayout->addWidget(detailCreatorLabel);

    detailCollectionLabel = new QLabel(detailFrame);
    detailCollectionLabel->setTextFormat(Qt::PlainText);
    detailCollectionLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    detailCollectionLabel->setStyleSheet("QLabel { color: #555; }");
    detailCollectionLabel->setWordWrap(true);
    detailLayout->addWidget(detailCollectionLabel);

    detailStatusLabel = new QLabel(detailFrame);
    detailStatusLabel->setTextFormat(Qt::PlainText);
    detailStatusLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    detailStatusLabel->setWordWrap(true);
    detailLayout->addWidget(detailStatusLabel);

    detailDescLabel = new QLabel(detailFrame);
    detailDescLabel->setTextFormat(Qt::PlainText);
    detailDescLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    detailDescLabel->setWordWrap(true);
    detailLayout->addWidget(detailDescLabel);

    detailUriLabel = new QLabel(detailFrame);
    detailUriLabel->setTextFormat(Qt::PlainText);
    detailUriLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    detailUriLabel->setWordWrap(true);
    detailUriLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    detailUriLabel->setStyleSheet("QLabel { color: #3a5a78; font-size: 11px; }");
    detailLayout->addWidget(detailUriLabel);

    detailIdLabel = new QLabel(detailFrame);
    detailIdLabel->setTextFormat(Qt::PlainText);
    detailIdLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    detailIdLabel->setWordWrap(true);
    detailIdLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    detailIdLabel->setStyleSheet("QLabel { color: #666; font-size: 10px; }");
    detailLayout->addWidget(detailIdLabel);

    detailLayout->addStretch();

    QHBoxLayout* actionRow1 = new QHBoxLayout();
    transferNftBtn = new QPushButton(tr("Enviar / Dar"), detailFrame);
    sellNftBtn = new QPushButton(tr("Vender"), detailFrame);
    cancelListingBtn = new QPushButton(tr("Cancelar venda"), detailFrame);
    cancelListingBtn->setVisible(false);
    actionRow1->addWidget(transferNftBtn);
    actionRow1->addWidget(sellNftBtn);
    actionRow1->addWidget(cancelListingBtn);
    detailLayout->addLayout(actionRow1);

    QHBoxLayout* actionRow2 = new QHBoxLayout();
    updateUriBtn = new QPushButton(tr("Trocar link"), detailFrame);
    copyNftIdBtn = new QPushButton(tr("Copiar ID"), detailFrame);
    burnNftBtn = new QPushButton(tr("Queimar"), detailFrame);
    actionRow2->addWidget(updateUriBtn);
    actionRow2->addWidget(copyNftIdBtn);
    actionRow2->addWidget(burnNftBtn);
    detailLayout->addLayout(actionRow2);

    splitter->addWidget(detailFrame);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 2);
    nftsTabLayout->addWidget(splitter);
    tabs->addTab(nftsTab, tr("Meus NFTs"));

    // Aba 2: Trocas (estilo Steam)
    QWidget* tradeTab = new QWidget(this);
    QHBoxLayout* tradeLayout = new QHBoxLayout(tradeTab);
    tradeLayout->setContentsMargins(8, 8, 8, 8);
    tradeLayout->setSpacing(10);

    QGroupBox* createTradeBox = new QGroupBox(tr("Propor Troca (estilo Steam)"), tradeTab);
    QVBoxLayout* ctLayout = new QVBoxLayout(createTradeBox);

    QHBoxLayout* cpRow = new QHBoxLayout();
    tradeCounterpartyEdit = new QLineEdit(createTradeBox);
    tradeCounterpartyEdit->setPlaceholderText(tr("@handle ou endereço do outro usuário"));
    QPushButton* loadCpBtn = new QPushButton(tr("Carregar NFTs"), createTradeBox);
    cpRow->addWidget(tradeCounterpartyEdit);
    cpRow->addWidget(loadCpBtn);
    ctLayout->addLayout(cpRow);

    QHBoxLayout* listsRow = new QHBoxLayout();
    QVBoxLayout* myCol = new QVBoxLayout();
    myCol->addWidget(new QLabel(tr("Eu ofereço (Meus NFTs):"), createTradeBox));
    tradeMyNftsList = new QListWidget(createTradeBox);
    myCol->addWidget(tradeMyNftsList);
    listsRow->addLayout(myCol);

    QVBoxLayout* theirCol = new QVBoxLayout();
    theirCol->addWidget(new QLabel(tr("Eu quero (NFTs dele):"), createTradeBox));
    tradeTheirNftsList = new QListWidget(createTradeBox);
    theirCol->addWidget(tradeTheirNftsList);
    listsRow->addLayout(theirCol);
    ctLayout->addLayout(listsRow);

    QHBoxLayout* pudimRow = new QHBoxLayout();
    pudimRow->addWidget(new QLabel(tr("PUDIM extra que eu pago:"), createTradeBox));
    tradeMyPudimSpin = new QDoubleSpinBox(createTradeBox);
    tradeMyPudimSpin->setRange(0.0, 100000000.0);
    tradeMyPudimSpin->setDecimals(4);
    tradeMyPudimSpin->setValue(0.0);
    pudimRow->addWidget(tradeMyPudimSpin);
    QPushButton* createOfferBtn = new QPushButton(tr("Gerar Código de Troca"), createTradeBox);
    pudimRow->addWidget(createOfferBtn);
    ctLayout->addLayout(pudimRow);

    tradeOutCodeEdit = new QPlainTextEdit(createTradeBox);
    tradeOutCodeEdit->setReadOnly(true);
    tradeOutCodeEdit->setMaximumHeight(65);
    tradeOutCodeEdit->setPlaceholderText(tr("O código da proposta aparecerá aqui para enviar ao outro usuário."));
    ctLayout->addWidget(tradeOutCodeEdit);

    QPushButton* copyTradeCodeBtn = new QPushButton(tr("Copiar Código de Troca"), createTradeBox);
    ctLayout->addWidget(copyTradeCodeBtn);
    tradeLayout->addWidget(createTradeBox, 3);

    QGroupBox* acceptTradeBox = new QGroupBox(tr("Aceitar Proposta Recebida"), tradeTab);
    QVBoxLayout* atLayout = new QVBoxLayout(acceptTradeBox);
    atLayout->addWidget(new QLabel(tr("Cole aqui o código de troca recebido:"), acceptTradeBox));
    tradeInCodeEdit = new QPlainTextEdit(acceptTradeBox);
    tradeInCodeEdit->setMaximumHeight(90);
    tradeInCodeEdit->setPlaceholderText(tr("Cole o código Base64 da troca..."));
    atLayout->addWidget(tradeInCodeEdit);

    QPushButton* inspectOfferBtn = new QPushButton(tr("Verificar Proposta"), acceptTradeBox);
    atLayout->addWidget(inspectOfferBtn);

    tradeInspectLabel = new QLabel(tr("Clique em \"Verificar Proposta\" para conferir exatamente o que você envia e recebe."), acceptTradeBox);
    tradeInspectLabel->setTextFormat(Qt::PlainText);
    tradeInspectLabel->setWordWrap(true);
    tradeInspectLabel->setStyleSheet("QLabel { background-color: #f4f6f9; border: 1px solid #d5dce4; border-radius: 4px; padding: 8px; }");
    atLayout->addWidget(tradeInspectLabel, 1);

    tradeAcceptBtn = new QPushButton(tr("Aceitar e Concluir Troca"), acceptTradeBox);
    tradeAcceptBtn->setEnabled(false);
    atLayout->addWidget(tradeAcceptBtn);
    tradeLayout->addWidget(acceptTradeBox, 2);

    tabs->addTab(tradeTab, tr("Trocas"));

    // Aba 2: Minhas Coleções
    QWidget* colsTab = new QWidget(this);
    QVBoxLayout* colsLayout = new QVBoxLayout(colsTab);
    colsLayout->setContentsMargins(8, 8, 8, 8);

    collectionTable = new QTableWidget(0, 4, colsTab);
    collectionTable->setHorizontalHeaderLabels({tr("Nome"), tr("Descrição"), tr("NFTs criados"), tr("Status")});
    collectionTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    collectionTable->setSelectionMode(QAbstractItemView::SingleSelection);
    collectionTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    collectionTable->verticalHeader()->setVisible(false);
    collectionTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    collectionTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    collectionTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    collectionTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    colsLayout->addWidget(collectionTable);

    QHBoxLayout* colBtns = new QHBoxLayout();
    mintInColBtn = new QPushButton(tr("Criar NFT nesta Coleção"), colsTab);
    copyColIdBtn = new QPushButton(tr("Copiar ID da Coleção"), colsTab);
    colBtns->addWidget(mintInColBtn);
    colBtns->addWidget(copyColIdBtn);
    colBtns->addStretch();
    colsLayout->addLayout(colBtns);

    tabs->addTab(colsTab, tr("Minhas Coleções"));
    mainLayout->addWidget(tabs);

    connect(mintBtn, &QPushButton::clicked, this, [this]() { onMintNftClicked(); });
    connect(createColBtn, &QPushButton::clicked, this, &NftsPage::onCreateCollectionClicked);
    connect(refreshBtn, &QPushButton::clicked, this, &NftsPage::refreshAll);
    connect(nftTable, &QTableWidget::itemSelectionChanged, this, &NftsPage::onNftSelectionChanged);
    connect(collectionTable, &QTableWidget::itemSelectionChanged, this, &NftsPage::onCollectionSelectionChanged);
    connect(transferNftBtn, &QPushButton::clicked, this, &NftsPage::onTransferNftClicked);
    connect(sellNftBtn, &QPushButton::clicked, this, &NftsPage::onSellNftClicked);
    connect(cancelListingBtn, &QPushButton::clicked, this, &NftsPage::onCancelListingClicked);
    connect(updateUriBtn, &QPushButton::clicked, this, &NftsPage::onUpdateUriClicked);
    connect(burnNftBtn, &QPushButton::clicked, this, &NftsPage::onBurnNftClicked);
    connect(copyNftIdBtn, &QPushButton::clicked, this, &NftsPage::onCopyNftIdClicked);
    connect(mintInColBtn, &QPushButton::clicked, this, &NftsPage::onMintInSelectedCollectionClicked);
    connect(copyColIdBtn, &QPushButton::clicked, this, &NftsPage::onCopyCollectionIdClicked);
    connect(playAudioBtn, &QPushButton::clicked, this, &NftsPage::onPlayAudioClicked);
    connect(forceDownloadBtn, &QPushButton::clicked, this, &NftsPage::onForceDownloadClicked);
    connect(openLinkBtn, &QPushButton::clicked, this, &NftsPage::onOpenLinkClicked);
    connect(loadCpBtn, &QPushButton::clicked, this, &NftsPage::onLoadCounterpartyNftsClicked);
    connect(createOfferBtn, &QPushButton::clicked, this, &NftsPage::onCreateTradeOfferClicked);
    connect(copyTradeCodeBtn, &QPushButton::clicked, this, [this]() {
        if (!tradeOutCodeEdit->toPlainText().isEmpty()) {
            QApplication::clipboard()->setText(tradeOutCodeEdit->toPlainText());
        }
    });
    connect(inspectOfferBtn, &QPushButton::clicked, this, &NftsPage::onInspectTradeOfferClicked);
    connect(tradeAcceptBtn, &QPushButton::clicked, this, &NftsPage::onAcceptTradeOfferClicked);
    connect(tradeInCodeEdit, &QPlainTextEdit::textChanged, this, [this]() {
        tradeAcceptBtn->setEnabled(false);
    });

    updateNftDetailPanel();
    onCollectionSelectionChanged();
}

NftsPage::~NftsPage()
{
    nftmedia::StopAudio();
    clearMediaPreview();
}

void NftsPage::setClientModel(ClientModel* _clientModel)
{
    clientModel = _clientModel;
    if (clientModel) {
        connect(clientModel, &ClientModel::numBlocksChanged, this, &NftsPage::refreshAll);
        refreshAll();
    }
}

void NftsPage::setWalletModel(WalletModel* _walletModel)
{
    walletModel = _walletModel;
    if (walletModel) {
        if (walletModel->getTransactionTableModel()) {
            connect(walletModel->getTransactionTableModel(), &TransactionTableModel::rowsInserted, this, &NftsPage::refreshAll);
        }
        refreshAll();
    }
}

bool NftsPage::executeWalletRpc(const std::string& command, QString& outJson, QString& outError) const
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

void NftsPage::clearMediaPreview()
{
    nftmedia::StopAudio();
    if (audioTimer) audioTimer->stop();
    audioPlaying = false;
    currentAudioPath.clear();
    if (playAudioBtn) playAudioBtn->setText(tr("▶"));
    if (audioProgressBar) audioProgressBar->setValue(0);
    if (audioTimeLabel) audioTimeLabel->setText("00:00 / 00:00");
    if (previewStack) previewStack->setCurrentIndex(0);
    if (forceDownloadBtn) forceDownloadBtn->setVisible(false);
    openLinkBtn->setVisible(false);
    currentFullPixmap = QPixmap();
    if (activeMovie) {
        activeMovie->stop();
        previewLabel->setMovie(nullptr);
        delete activeMovie;
        activeMovie = nullptr;
    }
    previewLabel->setPixmap(QPixmap());
}

void NftsPage::updatePreviewScaling()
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

void NftsPage::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    updatePreviewScaling();
}

void NftsPage::refreshAll()
{
    if (!walletModel) return;

    QString selectedNftId;
    int curNftRow = nftTable->currentRow();
    if (curNftRow >= 0 && curNftRow < static_cast<int>(m_nfts.size())) {
        selectedNftId = m_nfts[curNftRow].nft_id;
    }

    QString colJson, colErr;
    m_collections.clear();
    if (executeWalletRpc("listmycollections", colJson, colErr)) {
        UniValue arr;
        if (arr.read(colJson.toStdString()) && arr.isArray()) {
            for (size_t i = 0; i < arr.size(); ++i) {
                const UniValue& obj = arr[i];
                CollectionItem item;
                item.collection_id = QString::fromStdString(find_value(obj, "collection_id").get_str());
                item.name = QString::fromStdString(find_value(obj, "name").get_str());
                item.description = QString::fromStdString(find_value(obj, "description").get_str());
                item.max_supply = find_value(obj, "max_supply").get_int();
                item.minted_count = find_value(obj, "minted_count").get_int();
                item.pending = find_value(obj, "pending").get_bool();
                m_collections.push_back(std::move(item));
            }
        }
    }

    collectionTable->setRowCount(static_cast<int>(m_collections.size()));
    for (int i = 0; i < static_cast<int>(m_collections.size()); ++i) {
        const auto& c = m_collections[i];
        QTableWidgetItem* nameItem = new QTableWidgetItem(c.name);
        QTableWidgetItem* descItem = new QTableWidgetItem(c.description);
        QString supplyText = c.max_supply > 0
            ? QString("%1 / %2").arg(c.minted_count).arg(c.max_supply)
            : QString("%1 / ∞").arg(c.minted_count);
        QTableWidgetItem* supplyItem = new QTableWidgetItem(supplyText);
        QTableWidgetItem* statusItem = new QTableWidgetItem(c.pending ? tr("Aguardando bloco") : tr("Confirmada"));

        if (c.pending) {
            QColor gray(130, 130, 130);
            nameItem->setForeground(gray);
            descItem->setForeground(gray);
            supplyItem->setForeground(gray);
            statusItem->setForeground(gray);
        }
        collectionTable->setItem(i, 0, nameItem);
        collectionTable->setItem(i, 1, descItem);
        collectionTable->setItem(i, 2, supplyItem);
        collectionTable->setItem(i, 3, statusItem);
    }

    QString nftJson, nftErr;
    m_nfts.clear();
    if (executeWalletRpc("listmynfts", nftJson, nftErr)) {
        UniValue arr;
        if (arr.read(nftJson.toStdString()) && arr.isArray()) {
            for (size_t i = 0; i < arr.size(); ++i) {
                const UniValue& obj = arr[i];
                NftItem item;
                item.nft_id = QString::fromStdString(find_value(obj, "nft_id").get_str());
                item.collection_id = QString::fromStdString(find_value(obj, "collection_id").get_str());
                item.collection_name = QString::fromStdString(find_value(obj, "collection_name").get_str());
                item.name = QString::fromStdString(find_value(obj, "name").get_str());
                item.description = QString::fromStdString(find_value(obj, "description").get_str());
                item.uri = QString::fromStdString(find_value(obj, "uri").get_str());
                item.content_hash = QString::fromStdString(find_value(obj, "content_hash").get_str());
                item.owner_address = QString::fromStdString(find_value(obj, "owner_address").get_str());
                item.owner_handle = QString::fromStdString(find_value(obj, "owner_handle").get_str());
                item.creator_address = QString::fromStdString(find_value(obj, "creator_address").get_str());
                item.creator_handle = QString::fromStdString(find_value(obj, "creator_handle").get_str());
                item.listed = find_value(obj, "listed").get_bool();
                item.listing_price = find_value(obj, "listing_price").get_real();
                item.minted_height = find_value(obj, "minted_height").get_int();
                item.pending = find_value(obj, "pending").get_bool();
                item.pending_action = QString::fromStdString(find_value(obj, "pending_action").get_str());
                m_nfts.push_back(std::move(item));
            }
        }
    }

    int restoreRow = -1;
    nftTable->setRowCount(static_cast<int>(m_nfts.size()));
    for (int i = 0; i < static_cast<int>(m_nfts.size()); ++i) {
        const auto& n = m_nfts[i];
        if (!selectedNftId.isEmpty() && n.nft_id == selectedNftId) {
            restoreRow = i;
        }
        QTableWidgetItem* nameItem = new QTableWidgetItem(n.name);
        QTableWidgetItem* colItem = new QTableWidgetItem(n.collection_name.isEmpty() ? tr("Avulso") : n.collection_name);

        QString statusStr = tr("Confirmado");
        if (n.pending) {
            statusStr = tr("Criando...");
        } else if (n.pending_action == "burn") {
            statusStr = tr("Queimando...");
        } else if (n.pending_action == "transfer") {
            statusStr = tr("Enviando...");
        } else if (n.pending_action == "update_uri") {
            statusStr = tr("Atualizando link...");
        } else if (n.pending_action == "list") {
            statusStr = tr("Anunciando...");
        } else if (n.pending_action == "cancel_list") {
            statusStr = tr("Cancelando venda...");
        } else if (n.listed) {
            statusStr = tr("À venda (%1 PUDIM)").arg(QString::number(n.listing_price, 'f', 2));
        }
        QTableWidgetItem* statusItem = new QTableWidgetItem(statusStr);

        if (n.pending_action == "burn") {
            QColor burnColor(0xa9, 0x44, 0x42);
            QFont f = nameItem->font();
            f.setStrikeOut(true);
            nameItem->setFont(f);
            nameItem->setForeground(burnColor);
            colItem->setForeground(burnColor);
            statusItem->setForeground(burnColor);
        } else if (n.pending || !n.pending_action.isEmpty()) {
            QColor gray(130, 130, 130);
            nameItem->setForeground(gray);
            colItem->setForeground(gray);
            statusItem->setForeground(gray);
        }

        nftTable->setItem(i, 0, nameItem);
        nftTable->setItem(i, 1, colItem);
        nftTable->setItem(i, 2, statusItem);
    }

    if (restoreRow >= 0) {
        nftTable->selectRow(restoreRow);
    } else if (!m_nfts.empty() && nftTable->currentRow() < 0) {
        nftTable->selectRow(0);
    }

    // Atualizar lista "Eu ofereço" na aba Trocas (somente NFTs confirmados e não listados)
    tradeMyNftsList->clear();
    for (const auto& n : m_nfts) {
        if (n.pending || !n.pending_action.isEmpty() || n.listed) continue;
        QListWidgetItem* li = new QListWidgetItem(n.name + (n.collection_name.isEmpty() ? "" : " [" + n.collection_name + "]"));
        li->setFlags(li->flags() | Qt::ItemIsUserCheckable);
        li->setCheckState(Qt::Unchecked);
        li->setData(Qt::UserRole, n.nft_id);
        tradeMyNftsList->addItem(li);
    }

    updateNftDetailPanel();
    onCollectionSelectionChanged();
}

void NftsPage::onNftSelectionChanged()
{
    updateNftDetailPanel();
}

void NftsPage::onCollectionSelectionChanged()
{
    int row = collectionTable->currentRow();
    bool valid = (row >= 0 && row < static_cast<int>(m_collections.size()));
    copyColIdBtn->setEnabled(valid);
    bool canMint = false;
    if (valid) {
        const auto& c = m_collections[row];
        canMint = !c.pending && (c.max_supply == 0 || c.minted_count < c.max_supply);
    }
    mintInColBtn->setEnabled(canMint);
}

void NftsPage::renderVerifiedMedia(const QByteArray& data, const QString& uri, const QString& contentType, const QString& expectedHash)
{
    clearMediaPreview();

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
            previewLabel->setText(tr("⚠ Imagem com resolução muito alta (%1x%2).\nUse o botão abaixo para abrir ou baixar.").arg(imgSize.width()).arg(imgSize.height()));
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
            updatePreviewScaling();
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
            updatePreviewScaling();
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

void NftsPage::loadMediaAsync(const QString& nftId, const QString& uri, const QString& expectedHash, bool allowLarge)
{
    const uint64_t seq = ++mediaLoadSeq;
    clearMediaPreview();

    QString cachedPath = FindCachedFileByHash(expectedHash);
    if (!cachedPath.isEmpty()) {
        QFile f(cachedPath);
        if (f.open(QIODevice::ReadOnly)) {
            QByteArray cachedData = f.readAll();
            f.close();
            if (nftmedia::ComputeSha256Hex(cachedData).compare(expectedHash, Qt::CaseInsensitive) == 0) {
                renderVerifiedMedia(cachedData, uri, QString(), expectedHash);
                return;
            }
        }
    }

    previewLabel->setText(allowLarge ? tr("Baixando arquivo grande... aguarde.") : tr("Carregando mídia do link..."));
    hashBadgeLabel->setVisible(false);
    openLinkBtn->setVisible(true);

    GetGuiDispatcher();
    QPointer<NftsPage> self(this);
    const qint64 maxBytes = allowLarge ? 0 : nftmedia::AUTO_DOWNLOAD_MAX_BYTES;
    std::thread([self, seq, nftId, uri, expectedHash, maxBytes]() {
        QByteArray data;
        QString contentType;
        QString err;
        bool tooLarge = false;
        qint64 contentLen = -1;
        bool ok = nftmedia::DownloadUrl(uri, data, contentType, err, maxBytes, &tooLarge, &contentLen);
        PostToGui([self, seq, nftId, uri, expectedHash, ok, data, contentType, err, tooLarge, contentLen]() {
            if (!self || self->mediaLoadSeq.load() != seq) return;
            if (!ok) {
                self->clearMediaPreview();
                if (tooLarge) {
                    QString sizeInfo = contentLen > 0
                        ? QString::number(static_cast<double>(contentLen) / (1024.0 * 1024.0), 'f', 1) + " MB"
                        : tr("mais de 200 MB");
                    self->previewLabel->setText(tr("⚠ Arquivo grande (%1).\nDownload automático pausado para economizar banda e memória.\nClique abaixo para baixar e exibir.").arg(sizeInfo));
                    self->forceDownloadBtn->setText(tr("Baixar e carregar (%1)").arg(sizeInfo));
                    self->forceDownloadBtn->setVisible(true);
                    self->openLinkBtn->setVisible(true);
                    return;
                }
                self->previewLabel->setText(tr("⚠ Não foi possível carregar o arquivo.\n%1").arg(err));
                self->hashBadgeLabel->setVisible(true);
                self->hashBadgeLabel->setText(tr("⚠ Link indisponível — o dono pode usar \"Trocar link\" com uma cópia idêntica do arquivo."));
                self->hashBadgeLabel->setStyleSheet("QLabel { color: #a94442; font-weight: bold; font-size: 11px; }");
                self->openLinkBtn->setVisible(true);
                return;
            }
            const QString actualHash = nftmedia::ComputeSha256Hex(data);
            if (actualHash.compare(expectedHash, Qt::CaseInsensitive) != 0) {
                self->clearMediaPreview();
                self->previewLabel->setText(tr("⚠ Arquivo bloqueado: o conteúdo do link não corresponde ao hash SHA-256 registrado neste NFT."));
                self->hashBadgeLabel->setVisible(true);
                self->hashBadgeLabel->setText(tr("⚠ Integridade falhou (SHA-256 diferente)!"));
                self->hashBadgeLabel->setStyleSheet("QLabel { color: #a94442; font-weight: bold; font-size: 11px; }");
                self->openLinkBtn->setVisible(true);
                return;
            }
            self->renderVerifiedMedia(data, uri, contentType, expectedHash);
        });
    }).detach();
}

void NftsPage::updateNftDetailPanel()
{
    int row = nftTable->currentRow();
    if (row < 0 || row >= static_cast<int>(m_nfts.size())) {
        ++mediaLoadSeq;
        currentRenderedNftId.clear();
        currentRenderedUri.clear();
        clearMediaPreview();
        previewLabel->setText(m_nfts.empty() ? tr("Você ainda não possui NFTs.\nClique em \"Criar NFT\" para começar.") : tr("Selecione um NFT"));
        hashBadgeLabel->setVisible(false);
        detailNameLabel->clear();
        detailCreatorLabel->clear();
        detailCollectionLabel->clear();
        detailStatusLabel->clear();
        detailDescLabel->clear();
        detailUriLabel->clear();
        detailIdLabel->clear();
        transferNftBtn->setEnabled(false);
        sellNftBtn->setEnabled(false);
        cancelListingBtn->setVisible(false);
        updateUriBtn->setEnabled(false);
        burnNftBtn->setEnabled(false);
        copyNftIdBtn->setEnabled(false);
        return;
    }

    const auto& n = m_nfts[row];
    detailNameLabel->setText(n.name);

    const QString creatorDisplay = !n.creator_handle.isEmpty() ? n.creator_handle : n.creator_address;
    detailCreatorLabel->setText(tr("Criador: %1").arg(creatorDisplay));
    detailCreatorLabel->setToolTip(tr("Endereço do criador: %1").arg(n.creator_address));

    detailCollectionLabel->setText(n.collection_name.isEmpty()
        ? tr("Coleção: Avulso")
        : tr("Coleção: %1").arg(n.collection_name));
    detailDescLabel->setText(n.description.isEmpty() ? tr("Sem descrição.") : n.description);
    detailUriLabel->setText(tr("Link: %1").arg(n.uri));
    detailIdLabel->setText(tr("ID: %1...  |  SHA-256: %2...").arg(n.nft_id.left(14), n.content_hash.left(14)));
    detailIdLabel->setToolTip(tr("ID: %1\nSHA-256: %2").arg(n.nft_id, n.content_hash));

    if (n.pending) {
        detailStatusLabel->setText(tr("Status: Aguardando confirmação em bloco"));
        detailStatusLabel->setStyleSheet("QLabel { color: #777; }");
    } else if (n.pending_action == "burn") {
        detailStatusLabel->setText(tr("Status: Queima pendente de confirmação"));
        detailStatusLabel->setStyleSheet("QLabel { color: #a94442; font-weight: bold; }");
    } else if (n.pending_action == "transfer") {
        detailStatusLabel->setText(tr("Status: Envio pendente de confirmação"));
        detailStatusLabel->setStyleSheet("QLabel { color: #777; }");
    } else if (n.pending_action == "update_uri") {
        detailStatusLabel->setText(tr("Status: Atualização de link pendente"));
        detailStatusLabel->setStyleSheet("QLabel { color: #777; }");
    } else if (n.pending_action == "list") {
        detailStatusLabel->setText(tr("Status: Anúncio no Marketplace pendente"));
        detailStatusLabel->setStyleSheet("QLabel { color: #777; }");
    } else if (n.pending_action == "cancel_list") {
        detailStatusLabel->setText(tr("Status: Cancelamento de venda pendente"));
        detailStatusLabel->setStyleSheet("QLabel { color: #777; }");
    } else if (n.listed) {
        detailStatusLabel->setText(tr("À venda no Marketplace por %1 PUDIM").arg(QString::number(n.listing_price, 'f', 4)));
        detailStatusLabel->setStyleSheet("QLabel { color: #b7791f; font-weight: bold; }");
    } else {
        detailStatusLabel->setText(tr("Confirmado no bloco #%1").arg(n.minted_height));
        detailStatusLabel->setStyleSheet("QLabel { color: #2b6cb0; }");
    }

    if (currentRenderedNftId != n.nft_id || currentRenderedUri != n.uri) {
        currentRenderedNftId = n.nft_id;
        currentRenderedUri = n.uri;
        loadMediaAsync(n.nft_id, n.uri, n.content_hash);
    }

    const bool actionable = !n.pending && n.pending_action.isEmpty();
    transferNftBtn->setEnabled(actionable && !n.listed);
    sellNftBtn->setVisible(!n.listed);
    sellNftBtn->setEnabled(actionable && !n.listed);
    cancelListingBtn->setVisible(n.listed);
    cancelListingBtn->setEnabled(actionable && n.listed);
    updateUriBtn->setEnabled(actionable && !n.listed);
    burnNftBtn->setEnabled(actionable && !n.listed);
    copyNftIdBtn->setEnabled(true);
}

void NftsPage::onPlayAudioClicked()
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

void NftsPage::onOpenLinkClicked()
{
    int row = nftTable->currentRow();
    if (row < 0 || row >= static_cast<int>(m_nfts.size())) return;
    const QString url = nftmedia::ResolveHttpUrl(m_nfts[row].uri);
    if (!url.isEmpty()) {
        QDesktopServices::openUrl(QUrl(url));
    }
}

void NftsPage::onForceDownloadClicked()
{
    int row = nftTable->currentRow();
    if (row < 0 || row >= static_cast<int>(m_nfts.size())) return;
    const auto& n = m_nfts[row];
    loadMediaAsync(n.nft_id, n.uri, n.content_hash, true);
}

void NftsPage::onCreateCollectionClicked()
{
    if (!walletModel) return;

    QDialog dlg(this);
    dlg.setWindowTitle(tr("Nova Coleção de NFTs"));
    dlg.setMinimumWidth(420);

    QVBoxLayout* layout = new QVBoxLayout(&dlg);
    QFormLayout* form = new QFormLayout();

    QLineEdit* nameEdit = new QLineEdit(&dlg);
    nameEdit->setMaxLength(64);
    nameEdit->setPlaceholderText(tr("Ex: Pudim Club"));

    QLineEdit* descEdit = new QLineEdit(&dlg);
    descEdit->setMaxLength(160);
    descEdit->setPlaceholderText(tr("Descrição opcional da coleção"));

    QSpinBox* maxSupplySpin = new QSpinBox(&dlg);
    maxSupplySpin->setRange(0, 1000000);
    maxSupplySpin->setValue(0);
    maxSupplySpin->setSpecialValueText(tr("Ilimitado (0)"));

    form->addRow(tr("Nome:"), nameEdit);
    form->addRow(tr("Descrição:"), descEdit);
    form->addRow(GUIUtil::createInfoLabel(tr("Limite de NFTs"), tr("Quantidade máxima de NFTs que podem ser criados nesta coleção. Deixe 0 para ilimitado."), true, false, &dlg), maxSupplySpin);
    layout->addLayout(form);

    QLabel* feeNote = new QLabel(tr("Taxa de criação: 25 PUDIM (queimados na rede) + taxa normal de transação."), &dlg);
    feeNote->setWordWrap(true);
    feeNote->setStyleSheet("QLabel { color: #555; font-size: 11px; }");
    layout->addWidget(feeNote);

    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Criar Coleção"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("Cancelar"));
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    layout->addWidget(buttons);

    if (dlg.exec() != QDialog::Accepted) return;

    const QString name = nameEdit->text().trimmed();
    if (name.isEmpty()) {
        QMessageBox::warning(this, tr("Nome obrigatório"), tr("Informe um nome para a coleção."));
        return;
    }

    WalletModel::UnlockContext ctx(walletModel->requestUnlock());
    if (!ctx.isValid()) return;

    const std::string cmd = "createcollection " + QuoteRpcArg(name) + " " +
                            QuoteRpcArg(descEdit->text().trimmed()) + " " +
                            std::to_string(maxSupplySpin->value());
    QString outJson, outErr;
    if (!executeWalletRpc(cmd, outJson, outErr)) {
        QMessageBox::critical(this, tr("Erro ao criar coleção"), outErr);
        return;
    }
    QMessageBox::information(this, tr("Coleção criada"),
        tr("A coleção \"%1\" foi enviada para a rede! Aguarde 1 confirmação em bloco para criar NFTs nela.").arg(name));
    refreshAll();
}

void NftsPage::onMintNftClicked(const QString& preselectedCollectionId)
{
    if (!walletModel) return;

    QDialog dlg(this);
    dlg.setWindowTitle(tr("Criar NFT"));
    dlg.setMinimumWidth(500);

    QVBoxLayout* layout = new QVBoxLayout(&dlg);
    QFormLayout* form = new QFormLayout();

    QLineEdit* nameEdit = new QLineEdit(&dlg);
    nameEdit->setMaxLength(64);
    nameEdit->setPlaceholderText(tr("Ex: Pudim Dourado #1"));

    QComboBox* colCombo = new QComboBox(&dlg);
    colCombo->addItem(tr("(Sem coleção - NFT avulso)"), QString());
    int preselectIdx = 0;
    for (const auto& c : m_collections) {
        if (c.pending) continue;
        if (c.max_supply > 0 && c.minted_count >= c.max_supply) continue;
        QString label = c.name;
        if (c.max_supply > 0) {
            label += QString(" (%1/%2)").arg(c.minted_count).arg(c.max_supply);
        }
        colCombo->addItem(label, c.collection_id);
        if (!preselectedCollectionId.isEmpty() && c.collection_id == preselectedCollectionId) {
            preselectIdx = colCombo->count() - 1;
        }
    }
    colCombo->setCurrentIndex(preselectIdx);

    QLineEdit* descEdit = new QLineEdit(&dlg);
    descEdit->setMaxLength(160);
    descEdit->setPlaceholderText(tr("Descrição ou atributos (opcional)"));

    QComboBox* sourceCombo = new QComboBox(&dlg);
    sourceCombo->addItem(tr("Enviar arquivo automaticamente (Catbox — até 200 MB)"), "catbox");
    sourceCombo->addItem(tr("Informar link manualmente (https:// ou ipfs://)"), "link");

    QStackedWidget* fileInputStack = new QStackedWidget(&dlg);
    fileInputStack->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    QWidget* catboxContainer = new QWidget(fileInputStack);
    QHBoxLayout* catboxRow = new QHBoxLayout(catboxContainer);
    catboxRow->setContentsMargins(0, 0, 0, 0);
    QLineEdit* catboxUrlEdit = new QLineEdit(catboxContainer);
    catboxUrlEdit->setReadOnly(true);
    catboxUrlEdit->setPlaceholderText(tr("Nenhum arquivo enviado ainda (máx. 200 MB)"));
    QPushButton* catboxBtn = new QPushButton(tr("Escolher arquivo..."), catboxContainer);
    catboxRow->addWidget(catboxUrlEdit);
    catboxRow->addWidget(catboxBtn);
    fileInputStack->addWidget(catboxContainer);

    QWidget* linkContainer = new QWidget(fileInputStack);
    QHBoxLayout* linkRow = new QHBoxLayout(linkContainer);
    linkRow->setContentsMargins(0, 0, 0, 0);
    QLineEdit* uriEdit = new QLineEdit(linkContainer);
    uriEdit->setMaxLength(180);
    uriEdit->setPlaceholderText(tr("Cole o link direto do arquivo (https:// ou ipfs://)"));
    QPushButton* verifyBtn = new QPushButton(tr("Verificar link"), linkContainer);
    linkRow->addWidget(uriEdit);
    linkRow->addWidget(verifyBtn);
    fileInputStack->addWidget(linkContainer);
    fileInputStack->setCurrentIndex(0);
    fileInputStack->setFixedHeight(catboxContainer->sizeHint().height());

    QLabel* fileRowLabel = new QLabel(tr("Arquivo:"), &dlg);

    QLineEdit* hashEdit = new QLineEdit(&dlg);
    hashEdit->setReadOnly(true);
    hashEdit->setPlaceholderText(tr("Gerado automaticamente a partir do arquivo"));

    QLabel* verifyStatus = new QLabel(&dlg);
    verifyStatus->setWordWrap(true);
    verifyStatus->setStyleSheet("QLabel { color: #555; font-size: 11px; }");

    // Descobrir @handle ou endereço próprio da carteira
    QString ownDestDisplay = tr("Sua carteira");
    QString myHandlesJson, myHandlesErr;
    if (executeWalletRpc("listmyhandles", myHandlesJson, myHandlesErr)) {
        UniValue harr;
        if (harr.read(myHandlesJson.toStdString()) && harr.isArray() && harr.size() > 0) {
            ownDestDisplay = QString::fromStdString(find_value(harr[0], "handle").get_str());
        }
    }
    if (ownDestDisplay == tr("Sua carteira")) {
        QString addrJson, addrErr;
        if (executeWalletRpc("listreceivedbyaddress 0 true", addrJson, addrErr)) {
            UniValue aarr;
            if (aarr.read(addrJson.toStdString()) && aarr.isArray() && aarr.size() > 0) {
                ownDestDisplay = QString::fromStdString(find_value(aarr[0], "address").get_str());
            }
        }
    }

    QCheckBox* sendOtherCheck = new QCheckBox(tr("Enviar para outro usuário"), &dlg);
    QLineEdit* destEdit = new QLineEdit(&dlg);
    destEdit->setText(ownDestDisplay);
    destEdit->setReadOnly(true);
    destEdit->setStyleSheet("QLineEdit { background-color: #eef1f5; color: #333; }");

    connect(sendOtherCheck, &QCheckBox::toggled, &dlg, [&](bool checked) {
        if (checked) {
            destEdit->setReadOnly(false);
            destEdit->setStyleSheet("");
            destEdit->clear();
            destEdit->setPlaceholderText(tr("Informe o @handle ou endereço do destinatário"));
            destEdit->setFocus();
        } else {
            destEdit->setReadOnly(true);
            destEdit->setStyleSheet("QLineEdit { background-color: #eef1f5; color: #333; }");
            destEdit->setText(ownDestDisplay);
        }
    });

    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    QPushButton* okBtn = buttons->button(QDialogButtonBox::Ok);
    okBtn->setText(tr("Criar NFT"));
    okBtn->setEnabled(false);
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("Cancelar"));

    QString verifiedUri;
    QString verifiedHash;

    connect(sourceCombo, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), &dlg, [&](int idx) {
        const bool isCatbox = (sourceCombo->itemData(idx).toString() == "catbox");
        fileInputStack->setCurrentIndex(isCatbox ? 0 : 1);
        fileRowLabel->setText(isCatbox ? tr("Arquivo:") : tr("Link:"));
        verifiedUri.clear();
        verifiedHash.clear();
        hashEdit->clear();
        catboxUrlEdit->clear();
        verifyStatus->clear();
        okBtn->setEnabled(false);
    });

    connect(uriEdit, &QLineEdit::textChanged, &dlg, [&](const QString& txt) {
        if (txt.trimmed() != verifiedUri) {
            verifiedUri.clear();
            verifiedHash.clear();
            hashEdit->clear();
            verifyStatus->setText(tr("Clique em \"Verificar link\" para baixar o arquivo e gerar o hash SHA-256."));
            verifyStatus->setStyleSheet("QLabel { color: #666; font-size: 11px; }");
            okBtn->setEnabled(false);
        }
    });

    connect(catboxBtn, &QPushButton::clicked, &dlg, [&]() {
        QString path = QFileDialog::getOpenFileName(&dlg, tr("Escolher arquivo do NFT"), QString(),
            tr("Mídias e Arquivos (*.png *.jpg *.jpeg *.gif *.webp *.mp3 *.wav *.ogg *.flac *.m4a *.*)"));
        if (path.isEmpty()) return;

        const QString localHash = nftmedia::ComputeFileSha256Hex(path);
        if (localHash.isEmpty()) {
            QMessageBox::warning(&dlg, tr("Erro"), tr("Não foi possível ler o arquivo selecionado."));
            return;
        }

        catboxBtn->setEnabled(false);
        sourceCombo->setEnabled(false);
        okBtn->setEnabled(false);
        verifyStatus->setText(tr("Enviando arquivo para o Catbox... aguarde."));
        verifyStatus->setStyleSheet("QLabel { color: #2b6cb0; font-size: 11px; }");

        GetGuiDispatcher();
        QPointer<QDialog> dlgPtr(&dlg);
        std::thread([dlgPtr, path, localHash, &verifiedUri, &verifiedHash, catboxUrlEdit, hashEdit, verifyStatus, catboxBtn, sourceCombo, okBtn]() {
            QString uploadedUrl, err;
            bool ok = nftmedia::UploadToCatbox(path, uploadedUrl, err);
            PostToGui([dlgPtr, ok, uploadedUrl, err, localHash, &verifiedUri, &verifiedHash, catboxUrlEdit, hashEdit, verifyStatus, catboxBtn, sourceCombo, okBtn]() {
                if (!dlgPtr) return;
                catboxBtn->setEnabled(true);
                sourceCombo->setEnabled(true);
                if (!ok) {
                    verifyStatus->setText(tr("Falha no upload: %1").arg(err));
                    verifyStatus->setStyleSheet("QLabel { color: #a94442; font-size: 11px; }");
                    return;
                }
                catboxUrlEdit->setText(uploadedUrl);
                verifiedUri = uploadedUrl;
                verifiedHash = localHash;
                hashEdit->setText(localHash);
                verifyStatus->setText(tr("✔ Arquivo enviado para o Catbox e hash SHA-256 gerado!"));
                verifyStatus->setStyleSheet("QLabel { color: #2e7d32; font-weight: bold; font-size: 11px; }");
                okBtn->setEnabled(true);
            });
        }).detach();
    });

    connect(verifyBtn, &QPushButton::clicked, &dlg, [&]() {
        const QString uri = uriEdit->text().trimmed();
        if (nftmedia::ResolveHttpUrl(uri).isEmpty()) {
            QMessageBox::warning(&dlg, tr("Link inválido"), tr("Informe um link público começando com https://, http:// ou ipfs://"));
            return;
        }
        verifyBtn->setEnabled(false);
        sourceCombo->setEnabled(false);
        okBtn->setEnabled(false);
        verifyStatus->setText(tr("Baixando arquivo do link para calcular SHA-256..."));
        verifyStatus->setStyleSheet("QLabel { color: #2b6cb0; font-size: 11px; }");

        GetGuiDispatcher();
        QPointer<QDialog> dlgPtr(&dlg);
        std::thread([dlgPtr, uri, &verifiedUri, &verifiedHash, hashEdit, verifyStatus, verifyBtn, sourceCombo, okBtn]() {
            QByteArray data;
            QString ct, err;
            bool ok = nftmedia::DownloadUrl(uri, data, ct, err);
            QString sha = ok ? nftmedia::ComputeSha256Hex(data) : QString();
            PostToGui([dlgPtr, ok, uri, sha, err, &verifiedUri, &verifiedHash, hashEdit, verifyStatus, verifyBtn, sourceCombo, okBtn]() {
                if (!dlgPtr) return;
                verifyBtn->setEnabled(true);
                sourceCombo->setEnabled(true);
                if (!ok || sha.isEmpty()) {
                    verifyStatus->setText(tr("Falha ao verificar link: %1").arg(err));
                    verifyStatus->setStyleSheet("QLabel { color: #a94442; font-size: 11px; }");
                    return;
                }
                verifiedUri = uri;
                verifiedHash = sha;
                hashEdit->setText(sha);
                verifyStatus->setText(tr("✔ Arquivo verificado (%1) e hash SHA-256 gerado!").arg(sha.left(12) + "..."));
                verifyStatus->setStyleSheet("QLabel { color: #2e7d32; font-weight: bold; font-size: 11px; }");
                okBtn->setEnabled(true);
            });
        }).detach();
    });

    form->addRow(tr("Nome:"), nameEdit);
    form->addRow(tr("Coleção:"), colCombo);
    form->addRow(tr("Descrição:"), descEdit);
    form->addRow(tr("Origem do arquivo:"), sourceCombo);
    form->addRow(fileRowLabel, fileInputStack);
    form->addRow(GUIUtil::createInfoLabel(tr("Hash SHA-256"), tr("Gerado automaticamente a partir do conteúdo do arquivo. É imutável e garante que o arquivo nunca pode ser adulterado."), true, false, &dlg), hashEdit);
    form->addRow(QString(), verifyStatus);
    form->addRow(QString(), sendOtherCheck);
    form->addRow(tr("Destinatário:"), destEdit);
    layout->addLayout(form);

    QLabel* feeNote = new QLabel(tr("Taxa de criação: 10 PUDIM (queimados na rede) + taxa normal de transação."), &dlg);
    feeNote->setWordWrap(true);
    feeNote->setStyleSheet("QLabel { color: #555; font-size: 11px; }");
    layout->addWidget(feeNote);

    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    layout->addWidget(buttons);

    if (dlg.exec() != QDialog::Accepted) return;

    const QString name = nameEdit->text().trimmed();
    if (name.isEmpty()) {
        QMessageBox::warning(this, tr("Nome obrigatório"), tr("Informe um nome para o NFT."));
        return;
    }
    if (verifiedUri.isEmpty() || verifiedHash.isEmpty()) {
        QMessageBox::warning(this, tr("Arquivo obrigatório"), tr("Envie um arquivo via Catbox ou verifique o link antes de criar o NFT."));
        return;
    }
    const QString destArg = sendOtherCheck->isChecked() ? destEdit->text().trimmed() : QString();
    if (sendOtherCheck->isChecked() && destArg.isEmpty()) {
        QMessageBox::warning(this, tr("Destinatário obrigatório"), tr("Informe o @handle ou endereço do destinatário, ou desmarque a opção para receber na sua carteira."));
        return;
    }

    WalletModel::UnlockContext ctx(walletModel->requestUnlock());
    if (!ctx.isValid()) return;

    const QString colId = colCombo->currentData().toString();
    const std::string cmd = "mintnft " + QuoteRpcArg(name) + " " +
                            QuoteRpcArg(descEdit->text().trimmed()) + " " +
                            QuoteRpcArg(verifiedUri) + " " +
                            QuoteRpcArg(verifiedHash) + " " +
                            QuoteRpcArg(colId) + " " +
                            QuoteRpcArg(destArg);
    QString outJson, outErr;
    if (!executeWalletRpc(cmd, outJson, outErr)) {
        QMessageBox::critical(this, tr("Erro ao criar NFT"), outErr);
        return;
    }
    QMessageBox::information(this, tr("NFT criado"),
        tr("O NFT \"%1\" foi enviado para a rede!").arg(name));
    refreshAll();
}

void NftsPage::onUpdateUriClicked()
{
    int row = nftTable->currentRow();
    if (row < 0 || row >= static_cast<int>(m_nfts.size()) || !walletModel) return;
    const auto& n = m_nfts[row];

    QDialog dlg(this);
    dlg.setWindowTitle(tr("Trocar link do NFT"));
    dlg.setMinimumWidth(480);

    QVBoxLayout* layout = new QVBoxLayout(&dlg);
    QLabel* info = new QLabel(tr("Você pode atualizar o link de \"%1\" caso o servidor antigo saia do ar.\n"
                                 "Por segurança, o novo link deve apontar para uma cópia 100% idêntica do arquivo original (mesmo SHA-256).").arg(n.name), &dlg);
    info->setWordWrap(true);
    layout->addWidget(info);

    QFormLayout* form = new QFormLayout();
    QHBoxLayout* uriRow = new QHBoxLayout();
    QLineEdit* uriEdit = new QLineEdit(&dlg);
    uriEdit->setMaxLength(180);
    uriEdit->setPlaceholderText(tr("Novo link (https:// ou ipfs://)"));
    QPushButton* catboxBtn = new QPushButton(tr("Enviar (Catbox)..."), &dlg);
    QPushButton* verifyBtn = new QPushButton(tr("Verificar"), &dlg);
    uriRow->addWidget(uriEdit);
    uriRow->addWidget(catboxBtn);
    uriRow->addWidget(verifyBtn);

    QLabel* expectedLbl = new QLabel(n.content_hash, &dlg);
    expectedLbl->setStyleSheet("QLabel { color: #555; font-size: 10px; }");
    expectedLbl->setTextInteractionFlags(Qt::TextSelectableByMouse);

    QLabel* statusLbl = new QLabel(&dlg);
    statusLbl->setWordWrap(true);
    statusLbl->setStyleSheet("QLabel { color: #666; font-size: 11px; }");

    form->addRow(tr("Novo link:"), uriRow);
    form->addRow(tr("SHA-256 exigido:"), expectedLbl);
    form->addRow(QString(), statusLbl);
    layout->addLayout(form);

    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    QPushButton* okBtn = buttons->button(QDialogButtonBox::Ok);
    okBtn->setText(tr("Atualizar link"));
    okBtn->setEnabled(false);
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("Cancelar"));
    layout->addWidget(buttons);

    bool internalUpdate = false;
    QString verifiedNewUri;
    const QString expectedHash = n.content_hash;

    connect(uriEdit, &QLineEdit::textChanged, &dlg, [&](const QString& txt) {
        if (internalUpdate) return;
        if (txt.trimmed() != verifiedNewUri) {
            verifiedNewUri.clear();
            okBtn->setEnabled(false);
            statusLbl->setText(tr("Verifique o novo link para confirmar que o SHA-256 é idêntico."));
            statusLbl->setStyleSheet("QLabel { color: #666; font-size: 11px; }");
        }
    });

    connect(catboxBtn, &QPushButton::clicked, &dlg, [&]() {
        QString path = QFileDialog::getOpenFileName(&dlg, tr("Escolher cópia idêntica do arquivo"), QString(), tr("Todos os arquivos (*.*)"));
        if (path.isEmpty()) return;
        const QString localHash = nftmedia::ComputeFileSha256Hex(path);
        if (localHash.compare(expectedHash, Qt::CaseInsensitive) != 0) {
            QMessageBox::warning(&dlg, tr("Arquivo diferente"),
                tr("Este arquivo tem um hash SHA-256 diferente do NFT original.\nSó é permitido trocar o link por uma cópia idêntica do arquivo."));
            return;
        }
        catboxBtn->setEnabled(false);
        verifyBtn->setEnabled(false);
        statusLbl->setText(tr("SHA-256 confirmado! Enviando para o Catbox..."));
        statusLbl->setStyleSheet("QLabel { color: #2b6cb0; font-size: 11px; }");

        GetGuiDispatcher();
        QPointer<QDialog> dlgPtr(&dlg);
        std::thread([dlgPtr, path, &internalUpdate, &verifiedNewUri, uriEdit, statusLbl, catboxBtn, verifyBtn, okBtn]() {
            QString uploadedUrl, err;
            bool ok = nftmedia::UploadToCatbox(path, uploadedUrl, err);
            PostToGui([dlgPtr, ok, uploadedUrl, err, &internalUpdate, &verifiedNewUri, uriEdit, statusLbl, catboxBtn, verifyBtn, okBtn]() {
                if (!dlgPtr) return;
                catboxBtn->setEnabled(true);
                verifyBtn->setEnabled(true);
                if (!ok) {
                    statusLbl->setText(tr("Falha no upload: %1").arg(err));
                    statusLbl->setStyleSheet("QLabel { color: #a94442; font-size: 11px; }");
                    return;
                }
                internalUpdate = true;
                uriEdit->setText(uploadedUrl);
                internalUpdate = false;
                verifiedNewUri = uploadedUrl;
                statusLbl->setText(tr("✔ Novo link pronto com SHA-256 idêntico!"));
                statusLbl->setStyleSheet("QLabel { color: #2e7d32; font-weight: bold; font-size: 11px; }");
                okBtn->setEnabled(true);
            });
        }).detach();
    });

    connect(verifyBtn, &QPushButton::clicked, &dlg, [&]() {
        const QString newUri = uriEdit->text().trimmed();
        if (nftmedia::ResolveHttpUrl(newUri).isEmpty()) {
            QMessageBox::warning(&dlg, tr("Link inválido"), tr("Informe um link público começando com https://, http:// ou ipfs://"));
            return;
        }
        catboxBtn->setEnabled(false);
        verifyBtn->setEnabled(false);
        statusLbl->setText(tr("Baixando e verificando SHA-256..."));
        statusLbl->setStyleSheet("QLabel { color: #2b6cb0; font-size: 11px; }");

        GetGuiDispatcher();
        QPointer<QDialog> dlgPtr(&dlg);
        std::thread([dlgPtr, newUri, expectedHash, &verifiedNewUri, statusLbl, catboxBtn, verifyBtn, okBtn]() {
            QByteArray data;
            QString ct, err;
            bool ok = nftmedia::DownloadUrl(newUri, data, ct, err);
            QString sha = ok ? nftmedia::ComputeSha256Hex(data) : QString();
            PostToGui([dlgPtr, ok, newUri, sha, expectedHash, err, &verifiedNewUri, statusLbl, catboxBtn, verifyBtn, okBtn]() {
                if (!dlgPtr) return;
                catboxBtn->setEnabled(true);
                verifyBtn->setEnabled(true);
                if (!ok) {
                    statusLbl->setText(tr("Falha ao baixar link: %1").arg(err));
                    statusLbl->setStyleSheet("QLabel { color: #a94442; font-size: 11px; }");
                    return;
                }
                if (sha.compare(expectedHash, Qt::CaseInsensitive) != 0) {
                    statusLbl->setText(tr("✖ Hash diferente! O novo link não contém uma cópia idêntica do arquivo original."));
                    statusLbl->setStyleSheet("QLabel { color: #a94442; font-weight: bold; font-size: 11px; }");
                    return;
                }
                verifiedNewUri = newUri;
                statusLbl->setText(tr("✔ SHA-256 idêntico verificado!"));
                statusLbl->setStyleSheet("QLabel { color: #2e7d32; font-weight: bold; font-size: 11px; }");
                okBtn->setEnabled(true);
            });
        }).detach();
    });

    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    if (dlg.exec() != QDialog::Accepted || verifiedNewUri.isEmpty()) return;

    WalletModel::UnlockContext ctx(walletModel->requestUnlock());
    if (!ctx.isValid()) return;

    const std::string cmd = "updatenfturi " + QuoteRpcArg(n.nft_id) + " " + QuoteRpcArg(verifiedNewUri);
    QString outJson, outErr;
    if (!executeWalletRpc(cmd, outJson, outErr)) {
        QMessageBox::critical(this, tr("Erro ao atualizar link"), outErr);
        return;
    }
    QMessageBox::information(this, tr("Link atualizado"),
        tr("A atualização de link do NFT \"%1\" foi enviada para a rede!").arg(n.name));
    refreshAll();
}

void NftsPage::onTransferNftClicked()
{
    int row = nftTable->currentRow();
    if (row < 0 || row >= static_cast<int>(m_nfts.size()) || !walletModel) return;
    const auto& n = m_nfts[row];

    bool ok = false;
    QString dest = QInputDialog::getText(this, tr("Enviar / Dar NFT"),
        tr("Informe o @handle ou endereço Pudimcoin de destino para \"%1\":").arg(n.name),
        QLineEdit::Normal, QString(), &ok).trimmed();
    if (!ok || dest.isEmpty()) return;

    WalletModel::UnlockContext ctx(walletModel->requestUnlock());
    if (!ctx.isValid()) return;

    const std::string cmd = "transfernft " + QuoteRpcArg(n.nft_id) + " " + QuoteRpcArg(dest);
    QString outJson, outErr;
    if (!executeWalletRpc(cmd, outJson, outErr)) {
        QMessageBox::critical(this, tr("Erro ao enviar NFT"), outErr);
        return;
    }
    QMessageBox::information(this, tr("NFT enviado"),
        tr("O NFT \"%1\" foi enviado para %2!").arg(n.name, dest));
    refreshAll();
}

void NftsPage::onBurnNftClicked()
{
    int row = nftTable->currentRow();
    if (row < 0 || row >= static_cast<int>(m_nfts.size()) || !walletModel) return;
    const auto& n = m_nfts[row];

    auto reply = QMessageBox::question(this, tr("Queimar NFT"),
        tr("Tem certeza que deseja queimar permanentemente o NFT \"%1\"?\n\nEsta ação não pode ser desfeita.").arg(n.name),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (reply != QMessageBox::Yes) return;

    WalletModel::UnlockContext ctx(walletModel->requestUnlock());
    if (!ctx.isValid()) return;

    const std::string cmd = "burnnft " + QuoteRpcArg(n.nft_id);
    QString outJson, outErr;
    if (!executeWalletRpc(cmd, outJson, outErr)) {
        QMessageBox::critical(this, tr("Erro ao queimar NFT"), outErr);
        return;
    }
    QMessageBox::information(this, tr("NFT queimado"),
        tr("A queima do NFT \"%1\" foi enviada para a rede.").arg(n.name));
    refreshAll();
}

void NftsPage::onCopyNftIdClicked()
{
    int row = nftTable->currentRow();
    if (row < 0 || row >= static_cast<int>(m_nfts.size())) return;
    QApplication::clipboard()->setText(m_nfts[row].nft_id);
}

void NftsPage::onCopyCollectionIdClicked()
{
    int row = collectionTable->currentRow();
    if (row < 0 || row >= static_cast<int>(m_collections.size())) return;
    QApplication::clipboard()->setText(m_collections[row].collection_id);
}

void NftsPage::onMintInSelectedCollectionClicked()
{
    int row = collectionTable->currentRow();
    if (row < 0 || row >= static_cast<int>(m_collections.size())) return;
    onMintNftClicked(m_collections[row].collection_id);
}

void NftsPage::onSellNftClicked()
{
    int row = nftTable->currentRow();
    if (row < 0 || row >= static_cast<int>(m_nfts.size()) || !walletModel) return;
    const auto& n = m_nfts[row];

    QDialog dlg(this);
    dlg.setWindowTitle(tr("Vender NFT no Marketplace"));
    dlg.setMinimumWidth(420);

    QVBoxLayout* layout = new QVBoxLayout(&dlg);
    QFormLayout* form = new QFormLayout();

    QDoubleSpinBox* priceSpin = new QDoubleSpinBox(&dlg);
    priceSpin->setRange(0.0001, 100000000.0);
    priceSpin->setDecimals(4);
    priceSpin->setValue(10.0);
    priceSpin->setSuffix(" PUDIM");

    QCheckBox* privateCheck = new QCheckBox(tr("Venda privada (restringir compradores)"), &dlg);
    QLineEdit* buyersEdit = new QLineEdit(&dlg);
    buyersEdit->setPlaceholderText(tr("Até 5 @handles ou endereços separados por vírgula"));
    buyersEdit->setEnabled(false);
    connect(privateCheck, &QCheckBox::toggled, buyersEdit, &QLineEdit::setEnabled);

    form->addRow(tr("NFT:"), new QLabel(n.name, &dlg));
    form->addRow(tr("Preço:"), priceSpin);
    form->addRow(QString(), privateCheck);
    form->addRow(tr("Compradores:"), buyersEdit);
    layout->addLayout(form);

    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Anunciar"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("Cancelar"));
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    layout->addWidget(buttons);

    if (dlg.exec() != QDialog::Accepted) return;

    UniValue buyersArr(UniValue::VARR);
    if (privateCheck->isChecked()) {
        for (const QString& part : buyersEdit->text().split(',', QString::SkipEmptyParts)) {
            QString t = part.trimmed();
            if (!t.isEmpty()) buyersArr.push_back(t.toStdString());
        }
        if (buyersArr.empty()) {
            QMessageBox::warning(this, tr("Compradores obrigatórios"), tr("Informe pelo menos 1 @handle ou endereço para venda privada."));
            return;
        }
    }

    WalletModel::UnlockContext ctx(walletModel->requestUnlock());
    if (!ctx.isValid()) return;

    const std::string cmd = "listnftforsale " + QuoteRpcArg(n.nft_id) + " " +
                            QString::number(priceSpin->value(), 'f', 8).toStdString() + " '" +
                            buyersArr.write() + "'";
    QString outJson, outErr;
    if (!executeWalletRpc(cmd, outJson, outErr)) {
        QMessageBox::critical(this, tr("Erro ao anunciar NFT"), outErr);
        return;
    }
    QMessageBox::information(this, tr("NFT anunciado"), tr("O NFT \"%1\" foi colocado à venda no Marketplace!").arg(n.name));
    refreshAll();
}

void NftsPage::onCancelListingClicked()
{
    int row = nftTable->currentRow();
    if (row < 0 || row >= static_cast<int>(m_nfts.size()) || !walletModel) return;
    const auto& n = m_nfts[row];

    WalletModel::UnlockContext ctx(walletModel->requestUnlock());
    if (!ctx.isValid()) return;

    const std::string cmd = "cancellisting " + QuoteRpcArg(n.nft_id);
    QString outJson, outErr;
    if (!executeWalletRpc(cmd, outJson, outErr)) {
        QMessageBox::critical(this, tr("Erro ao cancelar anúncio"), outErr);
        return;
    }
    QMessageBox::information(this, tr("Anúncio cancelado"), tr("O anúncio do NFT \"%1\" foi cancelado!").arg(n.name));
    refreshAll();
}

void NftsPage::onLoadCounterpartyNftsClicked()
{
    const QString cp = tradeCounterpartyEdit->text().trimmed();
    if (cp.isEmpty() || !walletModel) return;

    QString targetAddr = cp;
    if (cp.startsWith('@')) {
        QString hJson, hErr;
        if (!executeWalletRpc("gethandle " + QuoteRpcArg(cp), hJson, hErr)) {
            QMessageBox::warning(this, tr("Handle não encontrado"), hErr);
            return;
        }
        UniValue hobj;
        if (hobj.read(hJson.toStdString())) {
            targetAddr = QString::fromStdString(find_value(hobj, "address").get_str());
        }
    }

    QString nftsJson, nftsErr;
    tradeTheirNftsList->clear();
    if (!executeWalletRpc("listnfts 500 0", nftsJson, nftsErr)) {
        QMessageBox::warning(this, tr("Erro"), nftsErr);
        return;
    }
    UniValue arr;
    if (arr.read(nftsJson.toStdString()) && arr.isArray()) {
        for (size_t i = 0; i < arr.size(); ++i) {
            const UniValue& obj = arr[i];
            QString owner = QString::fromStdString(find_value(obj, "owner_address").get_str());
            if (owner != targetAddr) continue;
            if (find_value(obj, "listed").get_bool()) continue;
            QString id = QString::fromStdString(find_value(obj, "nft_id").get_str());
            QString name = QString::fromStdString(find_value(obj, "name").get_str());
            QListWidgetItem* li = new QListWidgetItem(name);
            li->setFlags(li->flags() | Qt::ItemIsUserCheckable);
            li->setCheckState(Qt::Unchecked);
            li->setData(Qt::UserRole, id);
            tradeTheirNftsList->addItem(li);
        }
    }
    if (tradeTheirNftsList->count() == 0) {
        QMessageBox::information(this, tr("Nenhum NFT disponível"),
            tr("Nenhum NFT disponível para troca encontrado para %1 (NFTs anunciados no Marketplace não podem entrar em trocas).").arg(cp));
    }
}

void NftsPage::onCreateTradeOfferClicked()
{
    if (!walletModel) return;
    const QString cp = tradeCounterpartyEdit->text().trimmed();
    if (cp.isEmpty()) {
        QMessageBox::warning(this, tr("Destinatário obrigatório"), tr("Informe o @handle ou endereço de quem vai trocar com você."));
        return;
    }

    UniValue myArr(UniValue::VARR);
    for (int i = 0; i < tradeMyNftsList->count(); ++i) {
        if (tradeMyNftsList->item(i)->checkState() == Qt::Checked) {
            myArr.push_back(tradeMyNftsList->item(i)->data(Qt::UserRole).toString().toStdString());
        }
    }
    UniValue theirArr(UniValue::VARR);
    for (int i = 0; i < tradeTheirNftsList->count(); ++i) {
        if (tradeTheirNftsList->item(i)->checkState() == Qt::Checked) {
            theirArr.push_back(tradeTheirNftsList->item(i)->data(Qt::UserRole).toString().toStdString());
        }
    }
    if (myArr.empty() && theirArr.empty()) {
        QMessageBox::warning(this, tr("Selecione NFTs"), tr("Marque pelo menos 1 NFT para propor a troca."));
        return;
    }

    WalletModel::UnlockContext ctx(walletModel->requestUnlock());
    if (!ctx.isValid()) return;

    const std::string cmd = "createtradeoffer '" + myArr.write() + "' '" + theirArr.write() + "' " +
                            QuoteRpcArg(cp) + " " + QString::number(tradeMyPudimSpin->value(), 'f', 8).toStdString();
    QString outJson, outErr;
    if (!executeWalletRpc(cmd, outJson, outErr)) {
        QMessageBox::critical(this, tr("Erro ao gerar troca"), outErr);
        return;
    }
    UniValue res;
    if (res.read(outJson.toStdString())) {
        tradeOutCodeEdit->setPlainText(QString::fromStdString(find_value(res, "offer_code").get_str()));
        QMessageBox::information(this, tr("Proposta gerada"),
            tr("Código de troca gerado e assinado por você! Envie esse código para %1 aceitar na aba Trocas.").arg(cp));
    }
}

void NftsPage::onInspectTradeOfferClicked()
{
    const QString code = tradeInCodeEdit->toPlainText().trimmed();
    if (code.isEmpty() || !walletModel) return;

    QString outJson, outErr;
    if (!executeWalletRpc("inspecttradeoffer " + QuoteRpcArg(code), outJson, outErr)) {
        tradeInspectLabel->setText(tr("Proposta inválida: %1").arg(outErr));
        tradeAcceptBtn->setEnabled(false);
        return;
    }
    UniValue obj;
    if (!obj.read(outJson.toStdString())) return;

    const bool valid = find_value(obj, "valid").get_bool();
    QStringList recvList, giveList;
    const UniValue& rn = find_value(obj, "you_receive_nfts");
    if (rn.isArray()) {
        for (size_t i = 0; i < rn.size(); ++i) recvList << QString::fromStdString(find_value(rn[i], "name").get_str());
    }
    const UniValue& gn = find_value(obj, "you_give_nfts");
    if (gn.isArray()) {
        for (size_t i = 0; i < gn.size(); ++i) giveList << QString::fromStdString(find_value(gn[i], "name").get_str());
    }
    const double recvPudim = find_value(obj, "you_receive_pudim").get_real();

    QString summary = tr("VOCÊ RECEBE:\n");
    summary += recvList.isEmpty() ? tr("  (nenhum NFT)\n") : ("  • " + recvList.join("\n  • ") + "\n");
    if (recvPudim > 0.0) {
        summary += tr("  • +%1 PUDIM\n").arg(QString::number(recvPudim, 'f', 4));
    }
    summary += tr("\nVOCÊ ENTREGA:\n");
    summary += giveList.isEmpty() ? tr("  (nenhum NFT)\n") : ("  • " + giveList.join("\n  • ") + "\n");
    if (!valid) {
        summary += tr("\n⚠ Atenção: um ou mais NFTs desta proposta já foram movidos ou listados.");
    }

    tradeInspectLabel->setText(summary);
    tradeAcceptBtn->setEnabled(valid);
}

void NftsPage::onAcceptTradeOfferClicked()
{
    const QString code = tradeInCodeEdit->toPlainText().trimmed();
    if (code.isEmpty() || !walletModel) return;

    auto reply = QMessageBox::question(this, tr("Confirmar Troca Atômica"),
        tr("Deseja assinar e concluir esta troca agora?\n\nTodos os NFTs e valores serão trocados simultaneamente na mesma transação."),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
    if (reply != QMessageBox::Yes) return;

    WalletModel::UnlockContext ctx(walletModel->requestUnlock());
    if (!ctx.isValid()) return;

    QString outJson, outErr;
    if (!executeWalletRpc("accepttradeoffer " + QuoteRpcArg(code), outJson, outErr)) {
        QMessageBox::critical(this, tr("Erro ao concluir troca"), outErr);
        return;
    }
    tradeInCodeEdit->clear();
    tradeInspectLabel->setText(tr("Troca concluída e transmitida para a rede!"));
    tradeAcceptBtn->setEnabled(false);
    QMessageBox::information(this, tr("Troca concluída"), tr("A troca atômica foi assinada e enviada para a rede!"));
    refreshAll();
}
