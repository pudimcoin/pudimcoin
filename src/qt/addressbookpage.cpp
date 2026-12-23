// Copyright (c) 2011-2019 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#if defined(HAVE_CONFIG_H)
#include <config/bitcoin-config.h>
#endif

#include <qt/addressbookpage.h>
#include <qt/forms/ui_addressbookpage.h>

#include <qt/addresstablemodel.h>
#include <qt/csvmodelwriter.h>
#include <qt/editaddressdialog.h>
#include <qt/guiutil.h>
#include <qt/platformstyle.h>
#include <qt/walletmodel.h>

#include <assets/assetdb.h>
#include <assets/protocol.h>
#include <interfaces/node.h>
#include <key_io.h>
#include <script/standard.h>
#include <univalue.h>

#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QShowEvent>
#include <QSortFilterProxyModel>
#include <QTableWidget>
#include <QUrl>
#include <QVBoxLayout>

class AddressBookSortFilterProxyModel final : public QSortFilterProxyModel
{
    const QString m_type;

public:
    AddressBookSortFilterProxyModel(const QString& type, QObject* parent)
        : QSortFilterProxyModel(parent)
        , m_type(type)
    {
        setDynamicSortFilter(true);
        setFilterCaseSensitivity(Qt::CaseInsensitive);
        setSortCaseSensitivity(Qt::CaseInsensitive);
    }

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override
    {
        auto model = sourceModel();
        auto label = model->index(row, AddressTableModel::Label, parent);

        if (model->data(label, AddressTableModel::TypeRole).toString() != m_type) {
            return false;
        }

        auto address = model->index(row, AddressTableModel::Address, parent);
        auto handle = model->index(row, AddressTableModel::Handle, parent);

        if (filterRegExp().indexIn(model->data(address).toString()) < 0 &&
            filterRegExp().indexIn(model->data(label).toString()) < 0 &&
            filterRegExp().indexIn(model->data(handle).toString()) < 0) {
            return false;
        }

        return true;
    }
};

AddressBookPage::AddressBookPage(const PlatformStyle *platformStyle, Mode _mode, Tabs _tab, QWidget *parent) :
    QDialog(parent),
    ui(new Ui::AddressBookPage),
    model(nullptr),
    mode(_mode),
    tab(_tab)
{
    ui->setupUi(this);

    if (!platformStyle->getImagesOnButtons()) {
        ui->newAddress->setIcon(QIcon());
        ui->copyAddress->setIcon(QIcon());
        ui->deleteAddress->setIcon(QIcon());
        ui->exportButton->setIcon(QIcon());
    } else {
        ui->newAddress->setIcon(platformStyle->SingleColorIcon(":/icons/add"));
        ui->copyAddress->setIcon(platformStyle->SingleColorIcon(":/icons/editcopy"));
        ui->deleteAddress->setIcon(platformStyle->SingleColorIcon(":/icons/remove"));
        ui->exportButton->setIcon(platformStyle->SingleColorIcon(":/icons/export"));
    }

    switch(mode)
    {
    case ForSelection:
        switch(tab)
        {
        case SendingTab: setWindowTitle(tr("Choose the address to send coins to")); break;
        case ReceivingTab: setWindowTitle(tr("Choose the address to receive coins with")); break;
        }
        connect(ui->tableView, &QTableView::doubleClicked, this, &QDialog::accept);
        ui->tableView->setEditTriggers(QAbstractItemView::NoEditTriggers);
        ui->tableView->setFocus();
        ui->closeButton->setText(tr("C&hoose"));
        ui->exportButton->hide();
        break;
    case ForEditing:
        switch(tab)
        {
        case SendingTab: setWindowTitle(tr("Sending addresses")); break;
        case ReceivingTab: setWindowTitle(tr("Meus endereços")); break;
        }
        break;
    }
    switch(tab)
    {
    case SendingTab:
        ui->labelExplanation->setText(tr("These are your Pudimcoin addresses for sending payments. Always check the amount and the receiving address before sending coins."));
        ui->deleteAddress->setVisible(true);
        ui->newAddress->setVisible(true);
        break;
    case ReceivingTab:
        ui->labelExplanation->setText(tr("Gerencie seus endereços de recebimento e @handles. Selecione um endereço para defini-lo como Principal ou gerenciar o @handle vinculado a ele."));
        ui->deleteAddress->setVisible(false);
        ui->newAddress->setVisible(mode == ForEditing);
        if (mode == ForEditing) {
            ui->newAddress->setText(tr("&Novo endereço"));
            ui->newAddress->setToolTip(tr("Criar um novo endereço de recebimento na sua carteira"));
            setupHandleControls();
            m_set_primary_btn = new QPushButton(tr("Definir como Principal"), this);
            m_set_primary_btn->setEnabled(false);
            ui->horizontalLayout->insertWidget(2, m_set_primary_btn);
            connect(m_set_primary_btn, &QPushButton::clicked, this, &AddressBookPage::onSetPrimaryClicked);

            m_transfer_nick_btn = new QPushButton(tr("Transferir Handle"), this);
            m_transfer_nick_btn->setVisible(false);
            ui->horizontalLayout->insertWidget(3, m_transfer_nick_btn);
            connect(m_transfer_nick_btn, &QPushButton::clicked, this, &AddressBookPage::onTransferHandleClicked);

            m_burn_nick_btn = new QPushButton(tr("Queimar Handle"), this);
            m_burn_nick_btn->setVisible(false);
            ui->horizontalLayout->insertWidget(4, m_burn_nick_btn);
            connect(m_burn_nick_btn, &QPushButton::clicked, this, &AddressBookPage::onBurnHandleClicked);
        }
        break;
    }

    // Context menu actions
    QAction *copyAddressAction = new QAction(tr("&Copy Address"), this);
    QAction *copyLabelAction = new QAction(tr("Copy &Label"), this);
    QAction *editAction = new QAction(tr("&Edit"), this);
    deleteAction = new QAction(ui->deleteAddress->text(), this);

    // Build context menu
    contextMenu = new QMenu(this);
    contextMenu->addAction(copyAddressAction);
    contextMenu->addAction(copyLabelAction);
    contextMenu->addAction(editAction);
    if (tab == ReceivingTab && mode == ForEditing) {
        m_set_primary_action = new QAction(tr("Definir como Principal"), this);
        connect(m_set_primary_action, &QAction::triggered, this, &AddressBookPage::onSetPrimaryClicked);
        contextMenu->addAction(m_set_primary_action);

        m_transfer_nick_action = new QAction(tr("Transferir Handle"), this);
        connect(m_transfer_nick_action, &QAction::triggered, this, &AddressBookPage::onTransferHandleClicked);
        contextMenu->addAction(m_transfer_nick_action);

        m_burn_nick_action = new QAction(tr("Queimar Handle"), this);
        connect(m_burn_nick_action, &QAction::triggered, this, &AddressBookPage::onBurnHandleClicked);
        contextMenu->addAction(m_burn_nick_action);
    }
    if(tab == SendingTab)
        contextMenu->addAction(deleteAction);
    contextMenu->addSeparator();

    // Connect signals for context menu actions
    connect(copyAddressAction, &QAction::triggered, this, &AddressBookPage::on_copyAddress_clicked);
    connect(copyLabelAction, &QAction::triggered, this, &AddressBookPage::onCopyLabelAction);
    connect(editAction, &QAction::triggered, this, &AddressBookPage::onEditAction);
    connect(deleteAction, &QAction::triggered, this, &AddressBookPage::on_deleteAddress_clicked);

    connect(ui->tableView, &QWidget::customContextMenuRequested, this, &AddressBookPage::contextualMenu);

    connect(ui->closeButton, &QPushButton::clicked, this, &QDialog::accept);

    GUIUtil::handleCloseWindowShortcut(this);
}

AddressBookPage::~AddressBookPage()
{
    delete ui;
}

void AddressBookPage::setModel(AddressTableModel *_model)
{
    this->model = _model;
    if(!_model)
        return;

    auto type = tab == ReceivingTab ? AddressTableModel::Receive : AddressTableModel::Send;
    proxyModel = new AddressBookSortFilterProxyModel(type, this);
    proxyModel->setSourceModel(_model);

    connect(ui->searchLineEdit, &QLineEdit::textChanged, proxyModel, &QSortFilterProxyModel::setFilterWildcard);

    ui->tableView->setModel(proxyModel);
    ui->tableView->sortByColumn(0, Qt::AscendingOrder);

    // Set column widths
    ui->tableView->horizontalHeader()->setSectionResizeMode(AddressTableModel::Label, QHeaderView::Stretch);
    ui->tableView->horizontalHeader()->setSectionResizeMode(AddressTableModel::Address, QHeaderView::ResizeToContents);
    ui->tableView->horizontalHeader()->setSectionResizeMode(AddressTableModel::Handle, QHeaderView::ResizeToContents);

    connect(ui->tableView->selectionModel(), &QItemSelectionModel::selectionChanged,
        this, &AddressBookPage::selectionChanged);
    connect(proxyModel, &QAbstractItemModel::dataChanged, this, [this](const QModelIndex&, const QModelIndex&) {
        selectionChanged();
        refreshPendingOffers();
    });

    // Select row for newly created address
    connect(_model, &AddressTableModel::rowsInserted, this, &AddressBookPage::selectNewAddress);

    selectDefaultAddress();
    selectionChanged();
    refreshPendingOffers();
}

void AddressBookPage::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    selectDefaultAddress();
}

void AddressBookPage::selectDefaultAddress()
{
    if (tab != ReceivingTab || !proxyModel || !ui->tableView->selectionModel()) return;
    if (ui->tableView->selectionModel()->hasSelection()) return;

    const int rows = proxyModel->rowCount();
    if (rows <= 0) return;

    QString primaryAddr;
    if (model && model->getWalletModel()) {
        primaryAddr = model->getWalletModel()->getPrimaryAddress();
    }
    int targetRow = 0;
    if (!primaryAddr.isEmpty()) {
        for (int r = 0; r < rows; ++r) {
            const QModelIndex idx = proxyModel->index(r, AddressTableModel::Address);
            if (idx.data(Qt::EditRole).toString() == primaryAddr) {
                targetRow = r;
                break;
            }
        }
    }
    ui->tableView->selectRow(targetRow);
}

void AddressBookPage::on_copyAddress_clicked()
{
    GUIUtil::copyEntryData(ui->tableView, AddressTableModel::Address);
}

void AddressBookPage::onCopyLabelAction()
{
    GUIUtil::copyEntryData(ui->tableView, AddressTableModel::Label);
}

void AddressBookPage::onEditAction()
{
    if(!model)
        return;

    if(!ui->tableView->selectionModel())
        return;
    QModelIndexList indexes = ui->tableView->selectionModel()->selectedRows();
    if(indexes.isEmpty())
        return;

    EditAddressDialog dlg(
        tab == SendingTab ?
        EditAddressDialog::EditSendingAddress :
        EditAddressDialog::EditReceivingAddress, this);
    dlg.setModel(model);
    QModelIndex origIndex = proxyModel->mapToSource(indexes.at(0));
    dlg.loadRow(origIndex.row());
    dlg.exec();
}

void AddressBookPage::on_newAddress_clicked()
{
    if(!model)
        return;

    if (tab == ReceivingTab) {
        bool ok = false;
        const QString label = QInputDialog::getText(this, tr("Novo endereço"),
            tr("Apelido opcional para o novo endereço:"),
            QLineEdit::Normal, QString(), &ok).trimmed();
        if (!ok) return;

        const QString addr = model->addRow(AddressTableModel::Receive, label, QString(), model->GetDefaultAddressType());
        if (addr.isEmpty()) {
            QMessageBox::warning(this, tr("Erro ao criar endereço"),
                tr("Não foi possível gerar um novo endereço. Verifique se a carteira está desbloqueada."));
            return;
        }
        newAddressToSelect = addr;
        return;
    }

    EditAddressDialog dlg(EditAddressDialog::NewSendingAddress, this);
    dlg.setModel(model);
    if(dlg.exec())
    {
        newAddressToSelect = dlg.getAddress();
    }
}

void AddressBookPage::on_deleteAddress_clicked()
{
    QTableView *table = ui->tableView;
    if(!table->selectionModel())
        return;

    QModelIndexList indexes = table->selectionModel()->selectedRows();
    if(!indexes.isEmpty())
    {
        table->model()->removeRow(indexes.at(0).row());
    }
}

void AddressBookPage::selectionChanged()
{
    // Set button states based on selected tab and selection
    QTableView *table = ui->tableView;
    if(!table->selectionModel())
        return;

    if(table->selectionModel()->hasSelection())
    {
        switch(tab)
        {
        case SendingTab:
            // In sending tab, allow deletion of selection
            ui->deleteAddress->setEnabled(true);
            ui->deleteAddress->setVisible(true);
            deleteAction->setEnabled(true);
            break;
        case ReceivingTab:
            // Deleting receiving addresses, however, is not allowed
            ui->deleteAddress->setEnabled(false);
            ui->deleteAddress->setVisible(false);
            deleteAction->setEnabled(false);
            break;
        }
        ui->copyAddress->setEnabled(true);
        if (m_set_primary_btn) m_set_primary_btn->setEnabled(true);
        if (m_set_primary_action) m_set_primary_action->setEnabled(true);

        const QString selAddr = selectedAddress();
        const bool hasConfirmedNick = !selectedPrimaryHandle().isEmpty();
        const int pendingAction = (!selAddr.isEmpty() && model && model->getWalletModel())
                                      ? model->getWalletModel()->getPendingHandleActionForAddress(selAddr)
                                      : 0;
        bool hasConfirmedOffer = false;
        if (hasConfirmedNick && assets::g_assetdb) {
            const CTxDestination dest = DecodeDestination(selAddr.toStdString());
            if (IsValidDestination(dest)) {
                const auto recs = assets::g_assetdb->ListHandlesByOwner(GetScriptForDestination(dest));
                if (!recs.empty()) hasConfirmedOffer = recs.front().has_offer;
            }
        }
        const bool canManageNick = hasConfirmedNick && pendingAction == 0 && !hasConfirmedOffer;
        const bool hasAnyNick = hasConfirmedNick || pendingAction == 1;

        if (m_transfer_nick_btn) m_transfer_nick_btn->setVisible(canManageNick);
        if (m_burn_nick_btn) m_burn_nick_btn->setVisible(canManageNick);
        if (m_transfer_nick_action) m_transfer_nick_action->setVisible(canManageNick);
        if (m_burn_nick_action) m_burn_nick_action->setVisible(canManageNick);
        if (m_nick_register_btn) {
            m_nick_register_btn->setEnabled(!hasAnyNick);
            m_nick_register_btn->setToolTip(hasAnyNick
                ? tr("Este endereço já possui um @handle. Selecione um endereço sem handle ou clique em 'Novo endereço'.")
                : tr("Registrar @handle vinculado ao endereço selecionado."));
        }
    }
    else
    {
        ui->deleteAddress->setEnabled(false);
        ui->copyAddress->setEnabled(false);
        if (m_set_primary_btn) m_set_primary_btn->setEnabled(false);
        if (m_set_primary_action) m_set_primary_action->setEnabled(false);
        if (m_transfer_nick_btn) m_transfer_nick_btn->setVisible(false);
        if (m_burn_nick_btn) m_burn_nick_btn->setVisible(false);
        if (m_transfer_nick_action) m_transfer_nick_action->setVisible(false);
        if (m_burn_nick_action) m_burn_nick_action->setVisible(false);
        if (m_nick_register_btn) {
            m_nick_register_btn->setEnabled(false);
            m_nick_register_btn->setToolTip(tr("Selecione um endereço sem handle para registrar o @handle."));
        }
    }
}

void AddressBookPage::setupHandleControls()
{
    QGroupBox* nickGroup = new QGroupBox(tr("Consultar ou Registrar @handle"), this);
    QVBoxLayout* nickLayout = new QVBoxLayout(nickGroup);
    nickLayout->setSpacing(6);

    QHBoxLayout* inputRow = new QHBoxLayout();
    m_nick_edit = new QLineEdit(nickGroup);
    m_nick_edit->setPlaceholderText(tr("@handle (3 a 30 caracteres: a-z, 0-9, _ - .)"));
    m_nick_check_btn = new QPushButton(tr("Verificar"), nickGroup);
    m_nick_register_btn = new QPushButton(tr("Registrar (50 PUDIM)"), nickGroup);
    m_nick_send_btn = new QPushButton(tr("Enviar PUDIM"), nickGroup);
    m_nick_send_btn->setVisible(false);

    inputRow->addWidget(m_nick_edit, 1);
    inputRow->addWidget(m_nick_check_btn);
    inputRow->addWidget(m_nick_register_btn);
    inputRow->addWidget(m_nick_send_btn);
    nickLayout->addLayout(inputRow);

    m_nick_status_label = new QLabel(tr("Digite um @handle para verificar disponibilidade ou registrar (vincula ao endereço selecionado)."), nickGroup);
    m_nick_status_label->setWordWrap(true);
    m_nick_status_label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    nickLayout->addWidget(m_nick_status_label);

    connect(m_nick_edit, &QLineEdit::returnPressed, this, &AddressBookPage::onCheckHandleClicked);
    connect(m_nick_check_btn, &QPushButton::clicked, this, &AddressBookPage::onCheckHandleClicked);
    connect(m_nick_register_btn, &QPushButton::clicked, this, &AddressBookPage::onRegisterHandleClicked);
    connect(m_nick_send_btn, &QPushButton::clicked, this, &AddressBookPage::onSendCheckedHandleClicked);

    ui->verticalLayout->insertWidget(0, nickGroup);

    m_offers_group = new QGroupBox(tr("Transferências de Handle pendentes"), this);
    QVBoxLayout* offersLayout = new QVBoxLayout(m_offers_group);
    offersLayout->setSpacing(6);

    m_offers_table = new QTableWidget(0, 3, m_offers_group);
    m_offers_table->setHorizontalHeaderLabels({tr("Handle"), tr("Situação"), tr("Outro endereço")});
    m_offers_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_offers_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_offers_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_offers_table->verticalHeader()->setVisible(false);
    m_offers_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_offers_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_offers_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_offers_table->setMaximumHeight(120);
    offersLayout->addWidget(m_offers_table);

    QHBoxLayout* offerBtnRow = new QHBoxLayout();
    m_accept_offer_btn = new QPushButton(tr("Aceitar Handle"), m_offers_group);
    m_reject_offer_btn = new QPushButton(tr("Recusar"), m_offers_group);
    m_cancel_offer_btn = new QPushButton(tr("Cancelar transferência"), m_offers_group);
    m_accept_offer_btn->setVisible(false);
    m_reject_offer_btn->setVisible(false);
    m_cancel_offer_btn->setVisible(false);
    offerBtnRow->addWidget(m_accept_offer_btn);
    offerBtnRow->addWidget(m_reject_offer_btn);
    offerBtnRow->addWidget(m_cancel_offer_btn);
    offerBtnRow->addStretch();
    offersLayout->addLayout(offerBtnRow);

    connect(m_offers_table, &QTableWidget::itemSelectionChanged, this, &AddressBookPage::onOfferSelectionChanged);
    connect(m_accept_offer_btn, &QPushButton::clicked, this, &AddressBookPage::onAcceptOfferClicked);
    connect(m_reject_offer_btn, &QPushButton::clicked, this, &AddressBookPage::onRejectOfferClicked);
    connect(m_cancel_offer_btn, &QPushButton::clicked, this, &AddressBookPage::onCancelOfferClicked);

    m_offers_group->setVisible(false);
    ui->verticalLayout->insertWidget(1, m_offers_group);
    resize(840, 560);
}

void AddressBookPage::refreshPendingOffers()
{
    if (!m_offers_group || !m_offers_table || !model || !model->getWalletModel()) return;
    m_offers_table->setRowCount(0);

    try {
        UniValue params(UniValue::VARR);
        UniValue list = model->getWalletModel()->node().executeRpc("listhandleoffers", params, walletRpcUri());
        if (!list.isArray() || list.empty()) {
            m_offers_group->setVisible(false);
            onOfferSelectionChanged();
            return;
        }

        m_offers_group->setVisible(true);
        m_offers_table->setRowCount(static_cast<int>(list.size()));
        for (size_t i = 0; i < list.size(); ++i) {
            const UniValue& item = list[i];
            const QString nick = QString::fromStdString(find_value(item, "handle").get_str());
            const QString dir = QString::fromStdString(find_value(item, "direction").get_str());
            const QString fromAddr = QString::fromStdString(find_value(item, "from_address").get_str());
            const QString toAddr = QString::fromStdString(find_value(item, "to_address").get_str());

            const bool incoming = (dir == "incoming");
            QTableWidgetItem* nickItem = new QTableWidgetItem(nick);
            nickItem->setData(Qt::UserRole, dir);
            nickItem->setData(Qt::UserRole + 1, toAddr);
            m_offers_table->setItem(static_cast<int>(i), 0, nickItem);
            m_offers_table->setItem(static_cast<int>(i), 1, new QTableWidgetItem(
                incoming ? tr("Recebido — aguarda seu aceite") : tr("Enviado — aguardando aceite")));
            m_offers_table->setItem(static_cast<int>(i), 2, new QTableWidgetItem(incoming ? fromAddr : toAddr));
        }
    } catch (...) {
        m_offers_group->setVisible(false);
    }
    onOfferSelectionChanged();
}

void AddressBookPage::onOfferSelectionChanged()
{
    if (!m_offers_table) return;
    const int row = m_offers_table->currentRow();
    if (row < 0) {
        if (m_accept_offer_btn) m_accept_offer_btn->setVisible(false);
        if (m_reject_offer_btn) m_reject_offer_btn->setVisible(false);
        if (m_cancel_offer_btn) m_cancel_offer_btn->setVisible(false);
        return;
    }
    QTableWidgetItem* item = m_offers_table->item(row, 0);
    const QString dir = item ? item->data(Qt::UserRole).toString() : QString();
    const bool incoming = (dir == "incoming");
    if (m_accept_offer_btn) m_accept_offer_btn->setVisible(incoming);
    if (m_reject_offer_btn) m_reject_offer_btn->setVisible(incoming);
    if (m_cancel_offer_btn) m_cancel_offer_btn->setVisible(!incoming);
}

void AddressBookPage::onAcceptOfferClicked()
{
    if (!model || !model->getWalletModel() || !m_offers_table) return;
    const int row = m_offers_table->currentRow();
    if (row < 0) return;
    QTableWidgetItem* item = m_offers_table->item(row, 0);
    if (!item) return;
    const QString nick = item->text();

    WalletModel* wm = model->getWalletModel();
    WalletModel::UnlockContext ctx(wm->requestUnlock());
    if (!ctx.isValid()) return;

    try {
        UniValue params(UniValue::VARR);
        params.push_back(nick.toStdString());
        UniValue res = wm->node().executeRpc("accepthandle", params, walletRpcUri());
        const QString txid = QString::fromStdString(find_value(res, "txid").get_str());
        const QString addr = QString::fromStdString(find_value(res, "address").get_str());
        QMessageBox::information(this, tr("Handle aceito"),
            tr("Aceite de %1 enviado!\n\nEndereço: %2\nTXID: %3\n\nO handle será ativado assim que confirmar em um bloco.")
                .arg(nick, addr, txid));
        Q_EMIT wm->primaryIdentityChanged();
    } catch (const UniValue& err) {
        const UniValue& msg = find_value(err, "message");
        QMessageBox::critical(this, tr("Erro ao aceitar"),
            msg.isStr() ? QString::fromStdString(msg.get_str()) : QString::fromStdString(err.write()));
    } catch (const std::exception& e) {
        QMessageBox::critical(this, tr("Erro ao aceitar"), QString::fromStdString(e.what()));
    }
}

void AddressBookPage::onRejectOfferClicked()
{
    if (!model || !model->getWalletModel() || !m_offers_table) return;
    const int row = m_offers_table->currentRow();
    if (row < 0) return;
    QTableWidgetItem* item = m_offers_table->item(row, 0);
    if (!item) return;
    const QString nick = item->text();

    WalletModel* wm = model->getWalletModel();
    WalletModel::UnlockContext ctx(wm->requestUnlock());
    if (!ctx.isValid()) return;

    try {
        UniValue params(UniValue::VARR);
        params.push_back(nick.toStdString());
        UniValue res = wm->node().executeRpc("rejecthandle", params, walletRpcUri());
        const QString txid = QString::fromStdString(find_value(res, "txid").get_str());
        QMessageBox::information(this, tr("Oferta recusada"),
            tr("Recusa de %1 enviada!\n\nTXID: %2").arg(nick, txid));
        Q_EMIT wm->primaryIdentityChanged();
    } catch (const UniValue& err) {
        const UniValue& msg = find_value(err, "message");
        QMessageBox::critical(this, tr("Erro ao recusar"),
            msg.isStr() ? QString::fromStdString(msg.get_str()) : QString::fromStdString(err.write()));
    } catch (const std::exception& e) {
        QMessageBox::critical(this, tr("Erro ao recusar"), QString::fromStdString(e.what()));
    }
}

void AddressBookPage::onCancelOfferClicked()
{
    if (!model || !model->getWalletModel() || !m_offers_table) return;
    const int row = m_offers_table->currentRow();
    if (row < 0) return;
    QTableWidgetItem* item = m_offers_table->item(row, 0);
    if (!item) return;
    const QString nick = item->text();

    WalletModel* wm = model->getWalletModel();
    WalletModel::UnlockContext ctx(wm->requestUnlock());
    if (!ctx.isValid()) return;

    try {
        UniValue params(UniValue::VARR);
        params.push_back(nick.toStdString());
        UniValue res = wm->node().executeRpc("cancelhandletransfer", params, walletRpcUri());
        const QString txid = QString::fromStdString(find_value(res, "txid").get_str());
        QMessageBox::information(this, tr("Transferência cancelada"),
            tr("Cancelamento da transferência de %1 enviado!\n\nTXID: %2").arg(nick, txid));
        Q_EMIT wm->primaryIdentityChanged();
    } catch (const UniValue& err) {
        const UniValue& msg = find_value(err, "message");
        QMessageBox::critical(this, tr("Erro ao cancelar"),
            msg.isStr() ? QString::fromStdString(msg.get_str()) : QString::fromStdString(err.write()));
    } catch (const std::exception& e) {
        QMessageBox::critical(this, tr("Erro ao cancelar"), QString::fromStdString(e.what()));
    }
}

std::string AddressBookPage::walletRpcUri() const
{
    if (!model || !model->getWalletModel()) return "";
    const QString wname = model->getWalletModel()->getWalletName();
    return wname.isEmpty() ? "" : ("/wallet/" + QUrl::toPercentEncoding(wname).toStdString());
}

QString AddressBookPage::selectedAddress() const
{
    if (!ui->tableView->selectionModel()) return QString();
    QModelIndexList indexes = ui->tableView->selectionModel()->selectedRows(AddressTableModel::Address);
    if (indexes.isEmpty()) return QString();
    return indexes.at(0).data(Qt::EditRole).toString();
}

QString AddressBookPage::selectedPrimaryHandle() const
{
    if (!assets::g_assetdb) return QString();
    const QString addr = selectedAddress();
    if (addr.isEmpty()) return QString();
    const CTxDestination dest = DecodeDestination(addr.toStdString());
    if (!IsValidDestination(dest)) return QString();
    const auto recs = assets::g_assetdb->ListHandlesByOwner(GetScriptForDestination(dest));
    if (recs.empty()) return QString();
    return QString::fromStdString("@" + recs.front().handle);
}

void AddressBookPage::onSetPrimaryClicked()
{
    if (!model || !model->getWalletModel()) return;
    const QString addr = selectedAddress();
    if (!addr.isEmpty()) {
        model->getWalletModel()->setPrimaryAddress(addr);
    }
}

void AddressBookPage::onCheckHandleClicked()
{
    m_nick_send_btn->setVisible(false);
    m_last_checked_nick.clear();

    const std::string normalized = assets::NormalizeHandle(m_nick_edit->text().toStdString());
    if (!assets::IsValidHandle(normalized)) {
        m_nick_status_label->setStyleSheet("color: #c0392b;");
        m_nick_status_label->setText(tr("Handle inválido. Use de 3 a 30 caracteres (a-z, 0-9, _ - .), começando e terminando com letra ou número."));
        return;
    }
    if (!assets::g_assetdb) {
        m_nick_status_label->setStyleSheet("color: #c0392b;");
        m_nick_status_label->setText(tr("Índice de assets ainda não inicializado."));
        return;
    }

    assets::HandleRecord rec;
    if (assets::g_assetdb->GetHandle(normalized, rec)) {
        CTxDestination dest;
        QString ownerAddr = tr("(script desconhecido)");
        if (ExtractDestination(rec.owner_script, dest)) {
            ownerAddr = QString::fromStdString(EncodeDestination(dest));
        }
        m_last_checked_nick = QString::fromStdString("@" + normalized);
        m_nick_send_btn->setVisible(true);
        m_nick_status_label->setStyleSheet("color: #d35400;");
        m_nick_status_label->setText(
            tr("@%1 já está registrado (bloco #%2) — Endereço: %3")
                .arg(QString::fromStdString(normalized))
                .arg(rec.registered_height)
                .arg(ownerAddr));
    } else {
        m_nick_status_label->setStyleSheet("color: #27ae60;");
        m_nick_status_label->setText(
            tr("@%1 está disponível! Custo de registro: 50 PUDIM (queimados) + taxa de rede.")
                .arg(QString::fromStdString(normalized)));
    }
}

void AddressBookPage::onSendCheckedHandleClicked()
{
    if (!m_last_checked_nick.isEmpty()) {
        Q_EMIT sendCoins(m_last_checked_nick);
        hide();
    }
}

void AddressBookPage::onRegisterHandleClicked()
{
    if (!model || !model->getWalletModel()) return;
    WalletModel* wm = model->getWalletModel();

    const std::string normalized = assets::NormalizeHandle(m_nick_edit->text().toStdString());
    if (!assets::IsValidHandle(normalized)) {
        QMessageBox::warning(this, tr("Handle inválido"),
            tr("Use de 3 a 30 caracteres (a-z, 0-9, _ - .), começando e terminando com letra ou número."));
        return;
    }
    if (assets::g_assetdb && assets::g_assetdb->HandleExists(normalized)) {
        QMessageBox::warning(this, tr("Indisponível"),
            tr("@%1 já está registrado na blockchain.").arg(QString::fromStdString(normalized)));
        onCheckHandleClicked();
        return;
    }

    const QString selAddr = selectedAddress();
    if (selAddr.isEmpty()) {
        QMessageBox::warning(this, tr("Selecione um endereço"),
            tr("Selecione um endereço da lista para vincular o @handle."));
        return;
    }
    const bool hasConfirmedOnSel = !selectedPrimaryHandle().isEmpty();
    const bool hasPendingOnSel = !wm->getPendingHandleForAddress(selAddr).isEmpty();
    if (hasConfirmedOnSel || hasPendingOnSel) {
        QMessageBox::warning(this, tr("Endereço já possui handle"),
            tr("O endereço selecionado já possui um @handle.\n\nSelecione um endereço sem handle ou clique em 'Novo endereço' para criar um novo."));
        return;
    }

    const QString displayNick = QString::fromStdString("@" + normalized);
    auto reply = QMessageBox::question(this, tr("Confirmar registro"),
        tr("Deseja registrar o handle %1?\nEndereço vinculado: %2\n\nSerão queimados 50 PUDIM permanentemente (mais taxa de transação da rede).")
            .arg(displayNick, selAddr),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (reply != QMessageBox::Yes) return;

    WalletModel::UnlockContext ctx(wm->requestUnlock());
    if (!ctx.isValid()) return;

    try {
        UniValue params(UniValue::VARR);
        params.push_back(normalized);
        params.push_back(selAddr.toStdString());
        UniValue res = wm->node().executeRpc("registerhandle", params, walletRpcUri());
        const QString txid = QString::fromStdString(find_value(res, "txid").get_str());
        const QString addr = QString::fromStdString(find_value(res, "address").get_str());
        QMessageBox::information(this, tr("Registro enviado"),
            tr("Transação de registro para %1 enviada!\n\nEndereço: %2\nTXID: %3\n\nO handle ficará ativo assim que for confirmado em um bloco.")
                .arg(displayNick, addr, txid));
        Q_EMIT wm->primaryIdentityChanged();
        onCheckHandleClicked();
        selectionChanged();
    } catch (const UniValue& err) {
        const UniValue& msg = find_value(err, "message");
        QMessageBox::critical(this, tr("Erro ao registrar"),
            msg.isStr() ? QString::fromStdString(msg.get_str()) : QString::fromStdString(err.write()));
    } catch (const std::exception& e) {
        QMessageBox::critical(this, tr("Erro ao registrar"), QString::fromStdString(e.what()));
    }
}

void AddressBookPage::onTransferHandleClicked()
{
    if (!model || !model->getWalletModel()) return;
    WalletModel* wm = model->getWalletModel();
    const QString nick = selectedPrimaryHandle();
    if (nick.isEmpty()) return;

    bool ok = false;
    const QString dest = QInputDialog::getText(this, tr("Transferir Handle"),
        tr("Digite o endereço Pudimcoin de destino para %1 (ou um @handle se quiser transferir para o endereço dele):").arg(nick),
        QLineEdit::Normal, QString(), &ok).trimmed();
    if (!ok || dest.isEmpty()) return;

    if (dest == selectedAddress()) {
        QMessageBox::warning(this, tr("Endereço inválido"),
            tr("Este endereço já é o dono atual de %1.").arg(nick));
        return;
    }

    auto reply = QMessageBox::question(this, tr("Confirmar transferência"),
        tr("Deseja enviar uma proposta de transferência de %1 para:\n%2\n\nO destinatário precisará aceitar a transferência na carteira dele. Você pode cancelar antes do aceite.").arg(nick, dest),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (reply != QMessageBox::Yes) return;

    WalletModel::UnlockContext ctx(wm->requestUnlock());
    if (!ctx.isValid()) return;

    try {
        UniValue params(UniValue::VARR);
        params.push_back(nick.toStdString());
        params.push_back(dest.toStdString());
        UniValue res = wm->node().executeRpc("transferhandle", params, walletRpcUri());
        const QString txid = QString::fromStdString(find_value(res, "txid").get_str());
        QMessageBox::information(this, tr("Proposta de transferência enviada"),
            tr("Proposta de transferência de %1 enviada!\n\nTXID: %2\n\nAssim que confirmar em um bloco, o destinatário poderá aceitar ou recusar.")
                .arg(nick, txid));
        Q_EMIT wm->primaryIdentityChanged();
        selectionChanged();
    } catch (const UniValue& err) {
        const UniValue& msg = find_value(err, "message");
        QMessageBox::critical(this, tr("Erro ao transferir"),
            msg.isStr() ? QString::fromStdString(msg.get_str()) : QString::fromStdString(err.write()));
    } catch (const std::exception& e) {
        QMessageBox::critical(this, tr("Erro ao transferir"), QString::fromStdString(e.what()));
    }
}

void AddressBookPage::onBurnHandleClicked()
{
    if (!model || !model->getWalletModel()) return;
    WalletModel* wm = model->getWalletModel();
    const QString nick = selectedPrimaryHandle();
    if (nick.isEmpty()) return;

    auto reply = QMessageBox::warning(this, tr("Confirmar queima"),
        tr("Tem certeza que deseja QUEIMAR %1?\n\nEsta ação é irreversível: você perderá o handle e ele ficará livre para qualquer pessoa registrar novamente.").arg(nick),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (reply != QMessageBox::Yes) return;

    WalletModel::UnlockContext ctx(wm->requestUnlock());
    if (!ctx.isValid()) return;

    try {
        UniValue params(UniValue::VARR);
        params.push_back(nick.toStdString());
        UniValue res = wm->node().executeRpc("burnhandle", params, walletRpcUri());
        const QString txid = QString::fromStdString(find_value(res, "txid").get_str());
        QMessageBox::information(this, tr("Queima enviada"),
            tr("Transação de queima de %1 enviada!\n\nTXID: %2").arg(nick, txid));
        Q_EMIT wm->primaryIdentityChanged();
        selectionChanged();
    } catch (const UniValue& err) {
        const UniValue& msg = find_value(err, "message");
        QMessageBox::critical(this, tr("Erro ao queimar"),
            msg.isStr() ? QString::fromStdString(msg.get_str()) : QString::fromStdString(err.write()));
    } catch (const std::exception& e) {
        QMessageBox::critical(this, tr("Erro ao queimar"), QString::fromStdString(e.what()));
    }
}

void AddressBookPage::done(int retval)
{
    QTableView *table = ui->tableView;
    if(!table->selectionModel() || !table->model())
        return;

    // Figure out which address was selected, and return it
    QModelIndexList indexes = table->selectionModel()->selectedRows(AddressTableModel::Address);

    for (const QModelIndex& index : indexes) {
        QVariant address = table->model()->data(index);
        returnValue = address.toString();
    }

    if(returnValue.isEmpty())
    {
        // If no address entry selected, return rejected
        retval = Rejected;
    }

    QDialog::done(retval);
}

void AddressBookPage::on_exportButton_clicked()
{
    // CSV is currently the only supported format
    QString filename = GUIUtil::getSaveFileName(this,
        tr("Export Address List"), QString(),
        tr("Comma separated file (*.csv)"), nullptr);

    if (filename.isNull())
        return;

    CSVModelWriter writer(filename);

    // name, column, role
    writer.setModel(proxyModel);
    writer.addColumn("Label", AddressTableModel::Label, Qt::EditRole);
    writer.addColumn("Address", AddressTableModel::Address, Qt::EditRole);
    writer.addColumn("Handle", AddressTableModel::Handle, Qt::DisplayRole);

    if(!writer.write()) {
        QMessageBox::critical(this, tr("Exporting Failed"),
            tr("There was an error trying to save the address list to %1. Please try again.").arg(filename));
    }
}

void AddressBookPage::contextualMenu(const QPoint &point)
{
    QModelIndex index = ui->tableView->indexAt(point);
    if(index.isValid())
    {
        contextMenu->exec(QCursor::pos());
    }
}

void AddressBookPage::selectNewAddress(const QModelIndex &parent, int begin, int /*end*/)
{
    QModelIndex idx = proxyModel->mapFromSource(model->index(begin, AddressTableModel::Address, parent));
    if(idx.isValid() && (idx.data(Qt::EditRole).toString() == newAddressToSelect))
    {
        // Select row of newly created address, once
        ui->tableView->setFocus();
        ui->tableView->selectRow(idx.row());
        newAddressToSelect.clear();
    }
}
