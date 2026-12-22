#include <qt/marketplacepage.h>

#include <qt/clientmodel.h>
#include <qt/guiutil.h>
#include <qt/nftpreview.h>
#include <qt/platformstyle.h>
#include <qt/rpcconsole.h>
#include <qt/transactiontablemodel.h>
#include <qt/walletmodel.h>

#include <univalue.h>

#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QShowEvent>
#include <QSplitter>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <set>

namespace {

std::string QuoteRpcArg(const QString& s)
{
    UniValue v(UniValue::VSTR, s.toStdString());
    return v.write();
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
    searchEdit->setMaximumWidth(220);

    filterCombo = new QComboBox(this);
    filterCombo->addItem(tr("Todos"), "all");
    filterCombo->addItem(tr("Públicos"), "public");
    filterCombo->addItem(tr("Privados"), "private");

    sortCombo = new QComboBox(this);
    sortCombo->addItem(tr("Ordenar: Padrão"), "default");
    sortCombo->addItem(tr("Menor preço"), "price_asc");
    sortCombo->addItem(tr("Maior preço"), "price_desc");

    QPushButton* refreshBtn = new QPushButton(tr("Atualizar"), this);

    headerLayout->addWidget(searchEdit);
    headerLayout->addWidget(filterCombo);
    headerLayout->addWidget(sortCombo);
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

    previewWidget = new NftPreviewWidget(210, detailFrame);
    detailLayout->addWidget(previewWidget);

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
        previewWidget->updateScaling();
    });

    connect(refreshBtn, &QPushButton::clicked, this, &MarketplacePage::refreshListings);
    QTimer* searchDebounce = new QTimer(this);
    searchDebounce->setSingleShot(true);
    searchDebounce->setInterval(250);
    connect(searchDebounce, &QTimer::timeout, this, &MarketplacePage::rebuildGrid);
    connect(searchEdit, &QLineEdit::textChanged, this, [searchDebounce](const QString&) { searchDebounce->start(); });
    connect(filterCombo, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this, &MarketplacePage::rebuildGrid);
    connect(sortCombo, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this, &MarketplacePage::rebuildGrid);
    connect(buyBtn, &QPushButton::clicked, this, &MarketplacePage::onBuyClicked);
}

MarketplacePage::~MarketplacePage()
{
    ++gridGenSeq;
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

void MarketplacePage::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    QTimer::singleShot(0, this, [this]() {
        relayoutGrid();
        previewWidget->updateScaling();
    });
}

void MarketplacePage::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    relayoutGrid();
    previewWidget->updateScaling();
}

void MarketplacePage::relayoutGrid()
{
    if (m_cardWidgets.empty()) return;
    const int availW = gridScroll->viewport()->width();
    if (availW < 180) return;
    const int cardStep = 172 + gridLayout->horizontalSpacing();
    const int cols = std::max(1, (availW - 8) / cardStep);
    if (cols == currentGridCols) return;
    currentGridCols = cols;
    while (gridLayout->takeAt(0) != nullptr) {}
    for (int pos = 0; pos < static_cast<int>(m_cardWidgets.size()); ++pos) {
        gridLayout->addWidget(m_cardWidgets[pos], pos / cols, pos % cols);
    }
}

void MarketplacePage::refreshListings()
{
    if (!walletModel) return;

    std::set<QString> myNftIds;
    QString myJson, myErr;
    if (executeWalletRpc("listmynfts", myJson, myErr)) {
        UniValue marr;
        if (marr.read(myJson.toStdString()) && marr.isArray()) {
            for (size_t i = 0; i < marr.size(); ++i) {
                myNftIds.insert(QString::fromStdString(find_value(marr[i], "nft_id").get_str()));
            }
        }
    }

    QString outJson, outErr;
    m_listings.clear();
    if (executeWalletRpc("listlistings 200 0", outJson, outErr)) {
        UniValue arr;
        if (arr.read(outJson.toStdString()) && arr.isArray()) {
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
    const QString sortMode = sortCombo->currentData().toString();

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

    if (sortMode == "price_asc") {
        std::stable_sort(m_filteredIndices.begin(), m_filteredIndices.end(), [this](int a, int b) {
            return m_listings[a].price < m_listings[b].price;
        });
    } else if (sortMode == "price_desc") {
        std::stable_sort(m_filteredIndices.begin(), m_filteredIndices.end(), [this](int a, int b) {
            return m_listings[a].price > m_listings[b].price;
        });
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

        NftCardWidget* card = new NftCardWidget([this, pos]() { selectListing(pos); }, gridContainer);
        QString priceText = QString::number(l.price, 'f', 2) + " PUDIM";
        if (l.restricted) priceText += tr(" • Privado");
        const QString sellerTxt = l.seller_handle.isEmpty() ? l.seller_address.left(14) + "..." : l.seller_handle;
        card->setContent(l.name, priceText, sellerTxt, "#1d4ed8");

        gridLayout->addWidget(card, pos / cols, pos % cols);
        m_cardWidgets.push_back(card);
        QPointer<MarketplacePage> self(this);
        nftpreview::LoadThumbnailAsync(this, card->thumbnailLabel(), l.uri, l.content_hash, [self, gen]() {
            return self && self->gridGenSeq.load() == gen;
        });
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
        m_cardWidgets[i]->setSelected(i == filteredPos);
    }

    if (filteredPos < 0 || filteredPos >= static_cast<int>(m_filteredIndices.size())) {
        selectedNftId.clear();
        currentRenderedNftId.clear();
        previewWidget->clear(tr("Selecione um NFT"));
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
        previewWidget->loadMedia(l.uri, l.content_hash, false);
    }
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
