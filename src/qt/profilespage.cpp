#include <qt/profilespage.h>

#include <qt/clientmodel.h>
#include <qt/guiutil.h>
#include <qt/nftpreview.h>
#include <qt/platformstyle.h>
#include <qt/rpcconsole.h>
#include <qt/walletmodel.h>

#include <interfaces/node.h>
#include <univalue.h>

#include <QDialog>
#include <QDialogButtonBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QShowEvent>
#include <QSplitter>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

namespace {

std::string QuoteRpcArg(const QString& s)
{
    UniValue v(UniValue::VSTR, s.toStdString());
    return v.write();
}

} // namespace

ProfilesPage::ProfilesPage(const PlatformStyle* _platformStyle, QWidget* parent)
    : QWidget(parent), platformStyle(_platformStyle)
{
    QVBoxLayout* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 10, 10, 10);
    root->setSpacing(8);

    QHBoxLayout* topBar = new QHBoxLayout();
    searchEdit = new QLineEdit(this);
    searchEdit->setPlaceholderText(tr("Pesquisar usuário por @handle ou endereço Pudimcoin..."));
    QPushButton* searchBtn = new QPushButton(tr("Pesquisar"), this);
    QPushButton* myProfileBtn = new QPushButton(tr("Meu perfil"), this);
    QPushButton* refreshBtn = new QPushButton(tr("Atualizar"), this);

    topBar->addWidget(searchEdit, 1);
    topBar->addWidget(searchBtn);
    topBar->addWidget(myProfileBtn);
    topBar->addWidget(refreshBtn);
    root->addLayout(topBar);

    QSplitter* splitter = new QSplitter(Qt::Horizontal, this);

    QWidget* leftPanel = new QWidget(splitter);
    QVBoxLayout* leftLayout = new QVBoxLayout(leftPanel);
    leftLayout->setContentsMargins(0, 0, 4, 0);
    leftLayout->setSpacing(4);
    QLabel* listTitle = new QLabel(tr("<b>Usuários encontrados</b>"), leftPanel);
    userList = new QListWidget(leftPanel);
    userList->setMinimumWidth(200);
    leftLayout->addWidget(listTitle);
    leftLayout->addWidget(userList, 1);
    splitter->addWidget(leftPanel);

    profileContainer = new QWidget(splitter);
    QVBoxLayout* rightLayout = new QVBoxLayout(profileContainer);
    rightLayout->setContentsMargins(6, 0, 0, 0);
    rightLayout->setSpacing(10);

    QFrame* headerCard = new QFrame(profileContainer);
    headerCard->setFrameShape(QFrame::StyledPanel);
    headerCard->setStyleSheet("QFrame { background: #f6f7f9; border: 1px solid #d5d8de; border-radius: 8px; }");
    QVBoxLayout* headerLayout = new QVBoxLayout(headerCard);
    headerLayout->setContentsMargins(14, 12, 14, 12);
    headerLayout->setSpacing(6);

    QHBoxLayout* titleRow = new QHBoxLayout();
    titleLabel = new QLabel(tr("Selecione ou pesquise um usuário"), headerCard);
    titleLabel->setTextFormat(Qt::PlainText);
    titleLabel->setStyleSheet("QLabel { font-size: 16px; font-weight: bold; color: #1a202c; border: none; background: transparent; }");
    editBioBtn = new QPushButton(tr("Editar bio"), headerCard);
    editBioBtn->setVisible(false);
    titleRow->addWidget(titleLabel, 1);
    titleRow->addWidget(editBioBtn);
    headerLayout->addLayout(titleRow);

    QHBoxLayout* addrRow = new QHBoxLayout();
    addressLabel = new QLabel(headerCard);
    addressLabel->setTextFormat(Qt::PlainText);
    addressLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    addressLabel->setStyleSheet("QLabel { color: #555; font-family: monospace; font-size: 11px; border: none; background: transparent; }");
    copyAddrBtn = new QPushButton(tr("Copiar endereço"), headerCard);
    copyAddrBtn->setVisible(false);
    addrRow->addWidget(addressLabel, 1);
    addrRow->addWidget(copyAddrBtn);
    headerLayout->addLayout(addrRow);

    bioLabel = new QLabel(headerCard);
    bioLabel->setTextFormat(Qt::PlainText);
    bioLabel->setWordWrap(true);
    bioLabel->setStyleSheet("QLabel { color: #2d3748; font-size: 12px; padding-top: 2px; border: none; background: transparent; }");
    headerLayout->addWidget(bioLabel);

    bioHintLabel = new QLabel(headerCard);
    bioHintLabel->setTextFormat(Qt::PlainText);
    bioHintLabel->setWordWrap(true);
    bioHintLabel->setStyleSheet("QLabel { color: #666; font-size: 11px; font-style: italic; border: none; background: transparent; }");
    bioHintLabel->setVisible(false);
    headerLayout->addWidget(bioHintLabel);

    QHBoxLayout* actionRow = new QHBoxLayout();
    sendPudimBtn = new QPushButton(tr("Enviar PUDIM"), headerCard);
    proposeTradeBtn = new QPushButton(tr("Propor Troca de NFTs"), headerCard);
    sendPudimBtn->setEnabled(false);
    proposeTradeBtn->setEnabled(false);
    actionRow->addWidget(sendPudimBtn);
    actionRow->addWidget(proposeTradeBtn);
    actionRow->addStretch();
    headerLayout->addLayout(actionRow);

    rightLayout->addWidget(headerCard);

    nftsHeaderLabel = new QLabel(tr("NFTs do usuário"), profileContainer);
    nftsHeaderLabel->setTextFormat(Qt::PlainText);
    nftsHeaderLabel->setStyleSheet("QLabel { font-weight: bold; font-size: 13px; color: #222; }");
    rightLayout->addWidget(nftsHeaderLabel);

    gridScroll = new QScrollArea(profileContainer);
    gridScroll->setWidgetResizable(true);
    gridScroll->setFrameShape(QFrame::NoFrame);
    gridContainer = new QWidget(gridScroll);
    gridLayout = new QGridLayout(gridContainer);
    gridLayout->setSpacing(10);
    gridLayout->setContentsMargins(4, 4, 4, 4);
    gridLayout->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    gridScroll->setWidget(gridContainer);
    rightLayout->addWidget(gridScroll, 1);

    splitter->addWidget(profileContainer);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({230, 620});
    root->addWidget(splitter, 1);

    connect(searchBtn, &QPushButton::clicked, this, &ProfilesPage::onSearchClicked);
    connect(searchEdit, &QLineEdit::returnPressed, this, &ProfilesPage::onSearchClicked);
    connect(myProfileBtn, &QPushButton::clicked, this, &ProfilesPage::onMyProfileClicked);
    connect(refreshBtn, &QPushButton::clicked, this, &ProfilesPage::refreshUsers);
    connect(userList, &QListWidget::currentRowChanged, this, &ProfilesPage::onUserListSelectionChanged);
    connect(copyAddrBtn, &QPushButton::clicked, this, &ProfilesPage::onCopyAddressClicked);
    connect(editBioBtn, &QPushButton::clicked, this, &ProfilesPage::onEditBioClicked);
    connect(sendPudimBtn, &QPushButton::clicked, this, &ProfilesPage::onSendPudimClicked);
    connect(proposeTradeBtn, &QPushButton::clicked, this, &ProfilesPage::onProposeTradeClicked);
    connect(splitter, &QSplitter::splitterMoved, this, [this](int, int) { relayoutNftGrid(); });
}

ProfilesPage::~ProfilesPage()
{
    m_gridGenSeq.fetch_add(1);
}

void ProfilesPage::setClientModel(ClientModel* _clientModel)
{
    clientModel = _clientModel;
    if (clientModel) {
        connect(clientModel, &ClientModel::numBlocksChanged, this, &ProfilesPage::refreshUsers);
    }
}

void ProfilesPage::setWalletModel(WalletModel* _walletModel)
{
    walletModel = _walletModel;
    if (walletModel) {
        refreshUsers();
    }
}

void ProfilesPage::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    QTimer::singleShot(0, this, [this]() { relayoutNftGrid(); });
}

void ProfilesPage::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    relayoutNftGrid();
}

bool ProfilesPage::executeWalletRpc(const std::string& command, QString& outJson, QString& outError) const
{
    if (!walletModel) {
        outError = tr("Nenhuma carteira carregada.");
        return false;
    }
    std::string result;
    try {
        if (!RPCConsole::RPCExecuteCommandLine(walletModel->node(), result, command, nullptr, walletModel)) {
            outError = QString::fromStdString(result);
            return false;
        }
        outJson = QString::fromStdString(result);
        return true;
    } catch (const UniValue& objError) {
        const UniValue& msg = find_value(objError, "message");
        outError = QString::fromStdString(msg.isStr() ? msg.get_str() : objError.write());
        return false;
    } catch (const std::exception& e) {
        outError = QString::fromUtf8(e.what());
        return false;
    }
}

void ProfilesPage::refreshMyHandlesCache()
{
    m_myHandles.clear();
    m_myAddresses.clear();
    if (!walletModel) return;

    QString outJson, outErr;
    if (executeWalletRpc("listmyhandles", outJson, outErr)) {
        UniValue arr;
        if (arr.read(outJson.toStdString()) && arr.isArray()) {
            for (size_t i = 0; i < arr.size(); ++i) {
                const QString h = QString::fromStdString(find_value(arr[i], "handle").get_str()).toLower();
                const QString a = QString::fromStdString(find_value(arr[i], "address").get_str());
                if (!h.isEmpty()) m_myHandles.insert(h);
                if (!a.isEmpty()) m_myAddresses.insert(a);
            }
        }
    }
    if (executeWalletRpc("listreceivedbyaddress 0 true", outJson, outErr)) {
        UniValue arr;
        if (arr.read(outJson.toStdString()) && arr.isArray()) {
            for (size_t i = 0; i < arr.size(); ++i) {
                const QString a = QString::fromStdString(find_value(arr[i], "address").get_str());
                if (!a.isEmpty()) m_myAddresses.insert(a);
            }
        }
    }
}

void ProfilesPage::refreshUsers()
{
    if (!walletModel) return;
    refreshMyHandlesCache();

    const QString query = searchEdit->text().trimmed();
    QString outJson, outErr;
    const std::string cmd = query.isEmpty() ? "searchusers \"\" 50" : ("searchusers " + QuoteRpcArg(query) + " 50");
    if (!executeWalletRpc(cmd, outJson, outErr)) {
        return;
    }

    UniValue arr;
    if (!arr.read(outJson.toStdString()) || !arr.isArray()) return;

    const QString prevSelectedAddr = m_currentAddress;
    m_users.clear();
    userList->blockSignals(true);
    userList->clear();

    int restoreRow = -1;
    for (size_t i = 0; i < arr.size(); ++i) {
        const UniValue& obj = arr[i];
        UserSummary u;
        u.handle = QString::fromStdString(find_value(obj, "handle").get_str());
        u.address = QString::fromStdString(find_value(obj, "address").get_str());
        u.bio = QString::fromStdString(find_value(obj, "bio").get_str());
        u.nft_count = find_value(obj, "nft_count").isNum() ? find_value(obj, "nft_count").get_int() : 0;

        const QString label = u.handle.isEmpty() ? (u.address.left(20) + "...") : u.handle;
        userList->addItem(label);

        if (!prevSelectedAddr.isEmpty() && u.address == prevSelectedAddr) {
            restoreRow = static_cast<int>(m_users.size());
        }
        m_users.push_back(std::move(u));
    }
    userList->blockSignals(false);

    if (restoreRow >= 0) {
        userList->setCurrentRow(restoreRow);
    } else if (!m_hasLoadedProfile && !m_users.empty()) {
        userList->setCurrentRow(0);
    } else if (m_hasLoadedProfile && !m_currentAddress.isEmpty()) {
        loadProfile(m_currentHandle.isEmpty() ? m_currentAddress : m_currentHandle);
    }
}

void ProfilesPage::onSearchClicked()
{
    const QString query = searchEdit->text().trimmed();
    refreshUsers();
    if (!query.isEmpty()) {
        if (m_users.size() == 1) {
            userList->setCurrentRow(0);
        } else if (m_users.empty()) {
            loadProfile(query);
        }
    }
}

void ProfilesPage::onMyProfileClicked()
{
    refreshMyHandlesCache();
    if (!m_myHandles.empty()) {
        loadProfile(*m_myHandles.begin());
        return;
    }
    if (!m_myAddresses.empty()) {
        loadProfile(*m_myAddresses.begin());
        return;
    }
    QString outJson, outErr;
    if (executeWalletRpc("getnewaddress", outJson, outErr)) {
        const QString addr = outJson.trimmed().remove('"');
        if (!addr.isEmpty()) {
            refreshMyHandlesCache();
            loadProfile(addr);
        }
    }
}

void ProfilesPage::onUserListSelectionChanged()
{
    const int row = userList->currentRow();
    if (row < 0 || static_cast<size_t>(row) >= m_users.size()) return;
    const UserSummary& u = m_users[row];
    loadProfile(u.handle.isEmpty() ? u.address : u.handle);
}

void ProfilesPage::loadProfile(const QString& query)
{
    if (query.trimmed().isEmpty() || !walletModel) return;

    QString outJson, outErr;
    if (!executeWalletRpc("getprofile " + QuoteRpcArg(query.trimmed()), outJson, outErr)) {
        QMessageBox::warning(this, tr("Usuário não encontrado"), outErr);
        return;
    }

    UniValue obj;
    if (!obj.read(outJson.toStdString()) || !obj.isObject()) return;

    m_hasLoadedProfile = true;
    m_currentHandle = QString::fromStdString(find_value(obj, "handle").get_str());
    m_currentAddress = QString::fromStdString(find_value(obj, "address").get_str());
    m_currentBio = QString::fromStdString(find_value(obj, "bio").get_str());

    m_profileNfts.clear();
    const UniValue& nftsArr = find_value(obj, "nfts");
    if (nftsArr.isArray()) {
        for (size_t i = 0; i < nftsArr.size(); ++i) {
            const UniValue& n = nftsArr[i];
            ProfileNft item;
            item.nft_id = QString::fromStdString(find_value(n, "nft_id").get_str());
            item.name = QString::fromStdString(find_value(n, "name").get_str());
            item.description = QString::fromStdString(find_value(n, "description").get_str());
            const UniValue& colName = find_value(n, "collection_name");
            item.collection_name = colName.isStr() ? QString::fromStdString(colName.get_str()) : QString();
            const QString ch = QString::fromStdString(find_value(n, "creator_handle").get_str());
            const QString ca = QString::fromStdString(find_value(n, "creator_address").get_str());
            item.creator_display = ch.isEmpty() ? ca : ch;
            item.uri = QString::fromStdString(find_value(n, "uri").get_str());
            item.content_hash = QString::fromStdString(find_value(n, "content_hash").get_str());
            item.listed = find_value(n, "listed").isBool() && find_value(n, "listed").get_bool();
            const UniValue& lp = find_value(n, "listing_price");
            item.listing_price = lp.isNum() ? lp.get_real() : 0.0;
            const UniValue& lr = find_value(n, "listing_restricted");
            item.listing_restricted = lr.isBool() && lr.get_bool();
            m_profileNfts.push_back(std::move(item));
        }
    }

    renderProfileHeader();
    rebuildNftGrid();
}

void ProfilesPage::renderProfileHeader()
{
    if (!m_hasLoadedProfile) return;

    const bool isMyHandle = !m_currentHandle.isEmpty() && m_myHandles.count(m_currentHandle.toLower()) > 0;
    const bool isMyAddr = m_myAddresses.count(m_currentAddress) > 0;

    titleLabel->setText(m_currentHandle.isEmpty() ? tr("Usuário sem @handle") : m_currentHandle);
    addressLabel->setText(m_currentAddress);
    copyAddrBtn->setVisible(!m_currentAddress.isEmpty());

    if (m_currentBio.isEmpty()) {
        bioLabel->setText(tr("Nenhuma descrição de perfil definida."));
        bioLabel->setStyleSheet("QLabel { color: #777; font-size: 12px; font-style: italic; padding-top: 2px; border: none; background: transparent; }");
    } else {
        bioLabel->setText(m_currentBio);
        bioLabel->setStyleSheet("QLabel { color: #2d3748; font-size: 12px; padding-top: 2px; border: none; background: transparent; }");
    }

    editBioBtn->setVisible(isMyHandle || isMyAddr);
    bioHintLabel->setVisible(false);

    sendPudimBtn->setEnabled(!m_currentAddress.isEmpty());
    proposeTradeBtn->setEnabled(!m_currentAddress.isEmpty() && !isMyHandle && !isMyAddr);

    const QString who = m_currentHandle.isEmpty() ? m_currentAddress.left(16) + "..." : m_currentHandle;
    nftsHeaderLabel->setText(tr("NFTs de %1 (%2)").arg(who).arg(static_cast<int>(m_profileNfts.size())));
}

void ProfilesPage::rebuildNftGrid()
{
    const uint64_t gen = m_gridGenSeq.fetch_add(1) + 1;
    while (QLayoutItem* item = gridLayout->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }
    m_cardWidgets.clear();
    m_currentGridCols = 0;

    if (m_profileNfts.empty()) {
        QLabel* emptyLbl = new QLabel(tr("Este usuário ainda não possui NFTs."), gridContainer);
        emptyLbl->setStyleSheet("QLabel { color: #777; padding: 12px; }");
        gridLayout->addWidget(emptyLbl, 0, 0);
        return;
    }

    for (size_t i = 0; i < m_profileNfts.size(); ++i) {
        const ProfileNft& nft = m_profileNfts[i];
        const ProfileNft itemCopy = nft;
        NftCardWidget* card = new NftCardWidget([this, itemCopy]() { openNftDetailDialog(itemCopy); }, gridContainer);

        if (nft.listed) {
            QString priceText = tr("À venda: %1 PUDIM").arg(QString::number(nft.listing_price, 'f', 2));
            if (nft.listing_restricted) priceText += tr(" • Privado");
            card->setContent(nft.name, priceText, nft.collection_name.isEmpty() ? tr("NFT individual") : nft.collection_name, "#0b7a3e");
        } else {
            card->setContent(nft.name, nft.collection_name.isEmpty() ? tr("NFT individual") : nft.collection_name, QString(), "#666666");
        }

        m_cardWidgets.push_back(card);
        QPointer<ProfilesPage> self(this);
        nftpreview::LoadThumbnailAsync(this, card->thumbnailLabel(), nft.uri, nft.content_hash, [self, gen]() {
            return self && self->m_gridGenSeq.load() == gen;
        });
    }

    relayoutNftGrid();
}

void ProfilesPage::relayoutNftGrid()
{
    if (m_cardWidgets.empty()) return;
    const int availW = gridScroll->viewport()->width();
    const int cardStep = 172 + gridLayout->horizontalSpacing();
    const int cols = std::max(1, (availW - 8) / cardStep);
    if (cols == m_currentGridCols && gridLayout->count() == static_cast<int>(m_cardWidgets.size())) {
        return;
    }
    m_currentGridCols = cols;
    while (gridLayout->takeAt(0) != nullptr) {}
    for (size_t i = 0; i < m_cardWidgets.size(); ++i) {
        const int row = static_cast<int>(i) / cols;
        const int col = static_cast<int>(i) % cols;
        gridLayout->addWidget(m_cardWidgets[i], row, col);
    }
}

void ProfilesPage::openNftDetailDialog(const ProfileNft& item)
{
    QDialog dlg(this);
    dlg.setWindowTitle(item.name);
    dlg.resize(440, 520);

    QVBoxLayout* layout = new QVBoxLayout(&dlg);
    NftPreviewWidget* preview = new NftPreviewWidget(230, &dlg);
    layout->addWidget(preview);
    preview->loadMedia(item.uri, item.content_hash);

    QLabel* nameLbl = new QLabel(item.name, &dlg);
    nameLbl->setTextFormat(Qt::PlainText);
    nameLbl->setStyleSheet("QLabel { font-size: 15px; font-weight: bold; }");
    layout->addWidget(nameLbl);

    QLabel* metaLbl = new QLabel(&dlg);
    metaLbl->setTextFormat(Qt::PlainText);
    metaLbl->setWordWrap(true);
    QString meta = tr("Criador: %1").arg(item.creator_display);
    if (!item.collection_name.isEmpty()) meta += tr("\nColeção: %1").arg(item.collection_name);
    if (item.listed) {
        meta += tr("\nStatus: À venda no Marketplace por %1 PUDIM%2")
                    .arg(QString::number(item.listing_price, 'f', 4))
                    .arg(item.listing_restricted ? tr(" (Venda Privada)") : "");
    }
    if (!item.description.isEmpty()) meta += tr("\n\n%1").arg(item.description);
    metaLbl->setText(meta);
    layout->addWidget(metaLbl);

    layout->addStretch();

    QHBoxLayout* btnRow = new QHBoxLayout();
    if (item.listed) {
        QPushButton* marketBtn = new QPushButton(tr("Ver no Marketplace"), &dlg);
        connect(marketBtn, &QPushButton::clicked, &dlg, [this, &dlg]() {
            dlg.accept();
            Q_EMIT openMarketplaceRequested();
        });
        btnRow->addWidget(marketBtn);
    }
    btnRow->addStretch();
    QPushButton* closeBtn = new QPushButton(tr("Fechar"), &dlg);
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    btnRow->addWidget(closeBtn);
    layout->addLayout(btnRow);

    dlg.exec();
}

void ProfilesPage::onCopyAddressClicked()
{
    if (!m_currentAddress.isEmpty()) {
        GUIUtil::setClipboard(m_currentAddress);
    }
}

void ProfilesPage::onEditBioClicked()
{
    if (m_currentAddress.isEmpty() || !walletModel) return;

    const QString displayWho = m_currentHandle.isEmpty() ? m_currentAddress.left(18) + "..." : m_currentHandle;
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Editar bio de %1").arg(displayWho));
    dlg.resize(440, 220);

    QVBoxLayout* layout = new QVBoxLayout(&dlg);
    QLabel* info = new QLabel(tr("Sua bio fica registrada no endereço %1 na blockchain Pudimcoin (custa apenas a taxa mínima de rede).").arg(m_currentAddress), &dlg);
    info->setWordWrap(true);
    layout->addWidget(info);

    QPlainTextEdit* bioEdit = new QPlainTextEdit(&dlg);
    bioEdit->setPlainText(m_currentBio);
    bioEdit->setPlaceholderText(tr("Escreva uma breve descrição sobre você..."));
    layout->addWidget(bioEdit);

    QLabel* countLbl = new QLabel(&dlg);
    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dlg);
    QPushButton* saveBtn = buttons->button(QDialogButtonBox::Save);
    saveBtn->setText(tr("Salvar na blockchain"));

    auto updateCounter = [bioEdit, countLbl, saveBtn]() {
        const int bytes = bioEdit->toPlainText().toUtf8().size();
        countLbl->setText(QString("%1 / 250 bytes").arg(bytes));
        const bool ok = (bytes <= 250);
        countLbl->setStyleSheet(ok ? "QLabel { color: #555; font-size: 11px; }" : "QLabel { color: #c53030; font-weight: bold; font-size: 11px; }");
        saveBtn->setEnabled(ok);
    };
    connect(bioEdit, &QPlainTextEdit::textChanged, &dlg, updateCounter);
    updateCounter();

    layout->addWidget(countLbl);
    layout->addWidget(buttons);

    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    if (dlg.exec() != QDialog::Accepted) return;

    const QString newBio = bioEdit->toPlainText().trimmed();
    WalletModel::UnlockContext ctx(walletModel->requestUnlock());
    if (!ctx.isValid()) return;

    try {
        UniValue params(UniValue::VARR);
        params.push_back(newBio.toStdString());
        params.push_back(m_currentAddress.toStdString());
        const QString wname = walletModel->getWalletName();
        const std::string uri = wname.isEmpty() ? "" : ("/wallet/" + QUrl::toPercentEncoding(wname).toStdString());
        walletModel->node().executeRpc("setprofilebio", params, uri);
    } catch (const UniValue& objError) {
        const UniValue& msg = find_value(objError, "message");
        QMessageBox::critical(this, tr("Erro ao atualizar bio"),
            QString::fromStdString(msg.isStr() ? msg.get_str() : objError.write()));
        return;
    } catch (const std::exception& e) {
        QMessageBox::critical(this, tr("Erro ao atualizar bio"), QString::fromUtf8(e.what()));
        return;
    }

    QMessageBox::information(this, tr("Bio enviada"),
        tr("A atualização da bio de %1 foi enviada para a rede! Assim que o próximo bloco confirmar, ela aparecerá para todos.").arg(displayWho));
    m_currentBio = newBio;
    renderProfileHeader();
}

void ProfilesPage::onSendPudimClicked()
{
    if (m_currentAddress.isEmpty()) return;
    Q_EMIT sendCoinsRequested(m_currentHandle.isEmpty() ? m_currentAddress : m_currentHandle);
}

void ProfilesPage::onProposeTradeClicked()
{
    if (m_currentAddress.isEmpty()) return;
    Q_EMIT tradeRequested(m_currentHandle.isEmpty() ? m_currentAddress : m_currentHandle);
}
