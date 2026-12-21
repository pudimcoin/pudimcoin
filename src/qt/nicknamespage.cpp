#include <qt/nicknamespage.h>

#include <assets/assetdb.h>
#include <assets/protocol.h>
#include <interfaces/node.h>
#include <key_io.h>
#include <qt/clientmodel.h>
#include <qt/platformstyle.h>
#include <qt/walletmodel.h>
#include <script/standard.h>
#include <univalue.h>

#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QShowEvent>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {
QString ExtractRpcError(const UniValue& objError)
{
    const UniValue& msg = find_value(objError, "message");
    if (msg.isStr()) {
        return QString::fromStdString(msg.get_str());
    }
    return QString::fromStdString(objError.write());
}
} // namespace

NicknamesPage::NicknamesPage(const PlatformStyle* platformStyle, QWidget* parent)
    : QWidget(parent), m_platform_style(platformStyle)
{
    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setSpacing(12);

    QGroupBox* lookupGroup = new QGroupBox(tr("Consultar ou Registrar Nickname"), this);
    QVBoxLayout* lookupLayout = new QVBoxLayout(lookupGroup);

    QHBoxLayout* inputRow = new QHBoxLayout();
    m_nick_edit = new QLineEdit(lookupGroup);
    m_nick_edit->setPlaceholderText(tr("@seunick (3 a 30 caracteres: a-z, 0-9, _ - .)"));
    m_check_btn = new QPushButton(tr("Verificar"), lookupGroup);
    m_register_btn = new QPushButton(tr("Registrar (50 PUDIM)"), lookupGroup);
    m_send_checked_btn = new QPushButton(tr("Enviar PUDIM"), lookupGroup);
    m_send_checked_btn->setVisible(false);

    inputRow->addWidget(m_nick_edit, 1);
    inputRow->addWidget(m_check_btn);
    inputRow->addWidget(m_register_btn);
    inputRow->addWidget(m_send_checked_btn);
    lookupLayout->addLayout(inputRow);

    m_status_label = new QLabel(tr("Digite um nickname para verificar disponibilidade ou registrar na blockchain."), lookupGroup);
    m_status_label->setWordWrap(true);
    m_status_label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    lookupLayout->addWidget(m_status_label);

    mainLayout->addWidget(lookupGroup);

    QGroupBox* myGroup = new QGroupBox(tr("Meus Nicknames"), this);
    QVBoxLayout* myLayout = new QVBoxLayout(myGroup);

    m_table = new QTableWidget(0, 4, myGroup);
    m_table->setHorizontalHeaderLabels({tr("Nickname"), tr("Endereço"), tr("Bloco"), tr("UTXO")});
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    myLayout->addWidget(m_table);

    QHBoxLayout* btnRow = new QHBoxLayout();
    m_refresh_btn = new QPushButton(tr("Atualizar"), myGroup);
    m_transfer_btn = new QPushButton(tr("Transferir / Alterar Endereço"), myGroup);
    m_burn_btn = new QPushButton(tr("Queimar Nickname"), myGroup);
    m_transfer_btn->setEnabled(false);
    m_burn_btn->setEnabled(false);

    btnRow->addWidget(m_refresh_btn);
    btnRow->addStretch();
    btnRow->addWidget(m_transfer_btn);
    btnRow->addWidget(m_burn_btn);
    myLayout->addLayout(btnRow);

    mainLayout->addWidget(myGroup, 1);

    connect(m_nick_edit, &QLineEdit::returnPressed, this, &NicknamesPage::onCheckClicked);
    connect(m_check_btn, &QPushButton::clicked, this, &NicknamesPage::onCheckClicked);
    connect(m_register_btn, &QPushButton::clicked, this, &NicknamesPage::onRegisterClicked);
    connect(m_send_checked_btn, &QPushButton::clicked, this, &NicknamesPage::onSendToCheckedClicked);
    connect(m_refresh_btn, &QPushButton::clicked, this, &NicknamesPage::refreshMyNicknames);
    connect(m_transfer_btn, &QPushButton::clicked, this, &NicknamesPage::onTransferClicked);
    connect(m_burn_btn, &QPushButton::clicked, this, &NicknamesPage::onBurnClicked);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, &NicknamesPage::onSelectionChanged);
}

void NicknamesPage::setClientModel(ClientModel* clientModel)
{
    m_client_model = clientModel;
    if (m_client_model) {
        connect(m_client_model, &ClientModel::numBlocksChanged, this, [this](int, const QDateTime&, double, bool) {
            if (isVisible()) {
                refreshMyNicknames();
            }
        });
    }
}

void NicknamesPage::setWalletModel(WalletModel* walletModel)
{
    m_wallet_model = walletModel;
    refreshMyNicknames();
}

void NicknamesPage::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    refreshMyNicknames();
}

std::string NicknamesPage::walletRpcUri() const
{
    if (!m_wallet_model) return "";
    return "/wallet/" + m_wallet_model->getWalletName().toStdString();
}

QString NicknamesPage::selectedNickname() const
{
    int row = m_table->currentRow();
    if (row < 0) return QString();
    QTableWidgetItem* item = m_table->item(row, 0);
    return item ? item->text() : QString();
}

void NicknamesPage::onSelectionChanged()
{
    bool hasSelection = m_table->currentRow() >= 0;
    m_transfer_btn->setEnabled(hasSelection);
    m_burn_btn->setEnabled(hasSelection);
}

void NicknamesPage::onCheckClicked()
{
    m_send_checked_btn->setVisible(false);
    m_last_checked_nick.clear();

    const std::string normalized = assets::NormalizeNickname(m_nick_edit->text().toStdString());
    if (!assets::IsValidNickname(normalized)) {
        m_status_label->setStyleSheet("color: #c0392b;");
        m_status_label->setText(tr("Nickname inválido. Use de 3 a 30 caracteres (a-z, 0-9, _ - .), começando e terminando com letra ou número."));
        return;
    }

    if (!assets::g_assetdb) {
        m_status_label->setStyleSheet("color: #c0392b;");
        m_status_label->setText(tr("Índice de assets ainda não inicializado."));
        return;
    }

    assets::NicknameRecord rec;
    if (assets::g_assetdb->GetNickname(normalized, rec)) {
        CTxDestination dest;
        QString ownerAddr = tr("(script desconhecido)");
        if (ExtractDestination(rec.owner_script, dest)) {
            ownerAddr = QString::fromStdString(EncodeDestination(dest));
        }
        m_last_checked_nick = QString::fromStdString("@" + normalized);
        m_send_checked_btn->setVisible(true);
        m_status_label->setStyleSheet("color: #d35400;");
        m_status_label->setText(
            tr("@%1 já está registrado (bloco #%2).\nEndereço: %3")
                .arg(QString::fromStdString(normalized))
                .arg(rec.registered_height)
                .arg(ownerAddr));
    } else {
        m_status_label->setStyleSheet("color: #27ae60;");
        m_status_label->setText(
            tr("@%1 está disponível! Custo de registro: 50 PUDIM (queimados) + taxa de rede.")
                .arg(QString::fromStdString(normalized)));
    }
}

void NicknamesPage::onSendToCheckedClicked()
{
    if (!m_last_checked_nick.isEmpty()) {
        Q_EMIT sendToNickname(m_last_checked_nick);
    }
}

void NicknamesPage::onRegisterClicked()
{
    if (!m_wallet_model) return;

    const std::string normalized = assets::NormalizeNickname(m_nick_edit->text().toStdString());
    if (!assets::IsValidNickname(normalized)) {
        QMessageBox::warning(this, tr("Nickname inválido"),
            tr("Use de 3 a 30 caracteres (a-z, 0-9, _ - .), começando e terminando com letra ou número."));
        return;
    }

    if (assets::g_assetdb && assets::g_assetdb->NicknameExists(normalized)) {
        QMessageBox::warning(this, tr("Indisponível"),
            tr("@%1 já está registrado na blockchain.").arg(QString::fromStdString(normalized)));
        onCheckClicked();
        return;
    }

    const QString displayNick = QString::fromStdString("@" + normalized);
    auto reply = QMessageBox::question(this, tr("Confirmar registro"),
        tr("Deseja registrar o nickname %1?\n\nSerão queimados 50 PUDIM permanentemente (mais taxa de transação da rede).").arg(displayNick),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (reply != QMessageBox::Yes) return;

    WalletModel::UnlockContext ctx(m_wallet_model->requestUnlock());
    if (!ctx.isValid()) return;

    try {
        UniValue params(UniValue::VARR);
        params.push_back(normalized);
        UniValue res = m_wallet_model->node().executeRpc("registernickname", params, walletRpcUri());
        const QString txid = QString::fromStdString(find_value(res, "txid").get_str());
        const QString addr = QString::fromStdString(find_value(res, "address").get_str());
        QMessageBox::information(this, tr("Registro enviado"),
            tr("Transação de registro para %1 enviada!\n\nEndereço vinculado: %2\nTXID: %3\n\nO nickname ficará ativo assim que a transação for confirmada em um bloco.")
                .arg(displayNick, addr, txid));
        onCheckClicked();
        refreshMyNicknames();
    } catch (const UniValue& err) {
        QMessageBox::critical(this, tr("Erro ao registrar"), ExtractRpcError(err));
    } catch (const std::exception& e) {
        QMessageBox::critical(this, tr("Erro ao registrar"), QString::fromStdString(e.what()));
    }
}

void NicknamesPage::onTransferClicked()
{
    if (!m_wallet_model) return;
    const QString nick = selectedNickname();
    if (nick.isEmpty()) return;

    bool ok = false;
    const QString dest = QInputDialog::getText(this, tr("Transferir Nickname"),
        tr("Digite o endereço Pudimcoin (ou @nickname) de destino para %1:").arg(nick),
        QLineEdit::Normal, QString(), &ok).trimmed();
    if (!ok || dest.isEmpty()) return;

    auto reply = QMessageBox::question(this, tr("Confirmar transferência"),
        tr("Deseja transferir %1 para:\n%2\n\nSe este endereço pertencer a outra pessoa, você perderá a posse do nickname.").arg(nick, dest),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (reply != QMessageBox::Yes) return;

    WalletModel::UnlockContext ctx(m_wallet_model->requestUnlock());
    if (!ctx.isValid()) return;

    try {
        UniValue params(UniValue::VARR);
        params.push_back(nick.toStdString());
        params.push_back(dest.toStdString());
        UniValue res = m_wallet_model->node().executeRpc("transfernickname", params, walletRpcUri());
        const QString txid = QString::fromStdString(find_value(res, "txid").get_str());
        QMessageBox::information(this, tr("Transferência enviada"),
            tr("Transferência de %1 enviada!\n\nTXID: %2\n\nA mudança entra em vigor quando confirmada em um bloco.")
                .arg(nick, txid));
        refreshMyNicknames();
    } catch (const UniValue& err) {
        QMessageBox::critical(this, tr("Erro ao transferir"), ExtractRpcError(err));
    } catch (const std::exception& e) {
        QMessageBox::critical(this, tr("Erro ao transferir"), QString::fromStdString(e.what()));
    }
}

void NicknamesPage::onBurnClicked()
{
    if (!m_wallet_model) return;
    const QString nick = selectedNickname();
    if (nick.isEmpty()) return;

    auto reply = QMessageBox::warning(this, tr("Confirmar queima"),
        tr("Tem certeza que deseja QUEIMAR %1?\n\nEsta ação é irreversível: você perderá o nickname e ele ficará livre para qualquer pessoa registrar novamente.").arg(nick),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (reply != QMessageBox::Yes) return;

    WalletModel::UnlockContext ctx(m_wallet_model->requestUnlock());
    if (!ctx.isValid()) return;

    try {
        UniValue params(UniValue::VARR);
        params.push_back(nick.toStdString());
        UniValue res = m_wallet_model->node().executeRpc("burnnickname", params, walletRpcUri());
        const QString txid = QString::fromStdString(find_value(res, "txid").get_str());
        QMessageBox::information(this, tr("Queima enviada"),
            tr("Transação de queima de %1 enviada!\n\nTXID: %2")
                .arg(nick, txid));
        refreshMyNicknames();
    } catch (const UniValue& err) {
        QMessageBox::critical(this, tr("Erro ao queimar"), ExtractRpcError(err));
    } catch (const std::exception& e) {
        QMessageBox::critical(this, tr("Erro ao queimar"), QString::fromStdString(e.what()));
    }
}

void NicknamesPage::refreshMyNicknames()
{
    m_table->setRowCount(0);
    onSelectionChanged();

    if (!m_wallet_model) return;

    try {
        UniValue params(UniValue::VARR);
        UniValue list = m_wallet_model->node().executeRpc("listmynicknames", params, walletRpcUri());
        if (!list.isArray()) return;

        m_table->setRowCount(static_cast<int>(list.size()));
        for (size_t i = 0; i < list.size(); ++i) {
            const UniValue& item = list[i];
            const UniValue& nickVal = find_value(item, "nickname");
            const UniValue& addrVal = find_value(item, "address");
            const UniValue& heightVal = find_value(item, "registered_height");
            const UniValue& txidVal = find_value(item, "txid");
            const UniValue& voutVal = find_value(item, "vout");

            const QString rawNick = nickVal.isStr() ? QString::fromStdString(nickVal.get_str()) : QString();
            const QString nick = rawNick.startsWith('@') ? rawNick : ("@" + rawNick);
            const QString addr = addrVal.isStr() ? QString::fromStdString(addrVal.get_str()) : QString();
            const QString height = heightVal.isNum() ? QString::number(heightVal.get_int()) : QString();
            const QString utxo = (txidVal.isStr() && voutVal.isNum())
                                     ? QString::fromStdString(txidVal.get_str()).left(12) + "...:" + QString::number(voutVal.get_int())
                                     : QString();

            m_table->setItem(static_cast<int>(i), 0, new QTableWidgetItem(nick));
            m_table->setItem(static_cast<int>(i), 1, new QTableWidgetItem(addr));
            m_table->setItem(static_cast<int>(i), 2, new QTableWidgetItem(height));
            m_table->setItem(static_cast<int>(i), 3, new QTableWidgetItem(utxo));
        }
    } catch (...) {
    }
}
