// Copyright (c) 2011-2019 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <qt/overviewpage.h>
#include <qt/forms/ui_overviewpage.h>

#include <qt/bitcoinunits.h>
#include <qt/clientmodel.h>
#include <qt/guiconstants.h>
#include <qt/guiutil.h>
#include <qt/optionsmodel.h>
#include <qt/platformstyle.h>
#include <qt/transactionfilterproxy.h>
#include <qt/transactionoverviewwidget.h>
#include <qt/transactiontablemodel.h>
#include <qt/walletmodel.h>

#include <QAbstractItemDelegate>
#include <QApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QShowEvent>
#include <QStatusTipEvent>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <map>

#define DECORATION_SIZE 54
#define NUM_ITEMS 5

Q_DECLARE_METATYPE(interfaces::WalletBalances)

class TxViewDelegate : public QAbstractItemDelegate
{
    Q_OBJECT
public:
    explicit TxViewDelegate(const PlatformStyle *_platformStyle, QObject *parent=nullptr):
        QAbstractItemDelegate(parent), unit(BitcoinUnits::BTC),
        platformStyle(_platformStyle)
    {
        connect(this, &TxViewDelegate::width_changed, this, &TxViewDelegate::sizeHintChanged);
    }

    inline void paint(QPainter *painter, const QStyleOptionViewItem &option,
                      const QModelIndex &index ) const override
    {
        painter->save();

        QIcon icon = qvariant_cast<QIcon>(index.data(TransactionTableModel::RawDecorationRole));
        QRect mainRect = option.rect;
        QRect decorationRect(mainRect.topLeft(), QSize(DECORATION_SIZE, DECORATION_SIZE));
        int xspace = DECORATION_SIZE + 8;
        int ypad = 6;
        int halfheight = (mainRect.height() - 2*ypad)/2;
        QRect amountRect(mainRect.left() + xspace, mainRect.top()+ypad, mainRect.width() - xspace, halfheight);
        QRect addressRect(mainRect.left() + xspace, mainRect.top()+ypad+halfheight, mainRect.width() - xspace, halfheight);
        icon = platformStyle->SingleColorIcon(icon);
        icon.paint(painter, decorationRect);

        QDateTime date = index.data(TransactionTableModel::DateRole).toDateTime();
        QString address = index.data(Qt::DisplayRole).toString();
        qint64 amount = index.data(TransactionTableModel::AmountRole).toLongLong();
        bool confirmed = index.data(TransactionTableModel::ConfirmedRole).toBool();
        QVariant value = index.data(Qt::ForegroundRole);
        QColor foreground = option.palette.color(QPalette::Text);
        if(value.canConvert<QBrush>())
        {
            QBrush brush = qvariant_cast<QBrush>(value);
            foreground = brush.color();
        }

        painter->setPen(foreground);
        QRect boundingRect;
        painter->drawText(addressRect, Qt::AlignLeft | Qt::AlignVCenter, address, &boundingRect);
        int address_rect_min_width = boundingRect.width();

        if (index.data(TransactionTableModel::WatchonlyRole).toBool())
        {
            QIcon iconWatchonly = qvariant_cast<QIcon>(index.data(TransactionTableModel::WatchonlyDecorationRole));
            QRect watchonlyRect(boundingRect.right() + 5, mainRect.top()+ypad+halfheight, 16, halfheight);
            iconWatchonly.paint(painter, watchonlyRect);
            address_rect_min_width += 5 + watchonlyRect.width();
        }

        if(amount < 0)
        {
            foreground = COLOR_NEGATIVE;
        }
        else if(!confirmed)
        {
            foreground = COLOR_UNCONFIRMED;
        }
        else
        {
            foreground = option.palette.color(QPalette::Text);
        }
        painter->setPen(foreground);
        QString amountText = BitcoinUnits::formatWithUnit(unit, amount, true, BitcoinUnits::SeparatorStyle::ALWAYS);
        if(!confirmed)
        {
            amountText = QString("[") + amountText + QString("]");
        }

        QRect amount_bounding_rect;
        painter->drawText(amountRect, Qt::AlignRight | Qt::AlignVCenter, amountText, &amount_bounding_rect);

        painter->setPen(option.palette.color(QPalette::Text));
        QRect date_bounding_rect;
        painter->drawText(amountRect, Qt::AlignLeft | Qt::AlignVCenter, GUIUtil::dateTimeStr(date), &date_bounding_rect);

        const int minimum_width = std::max(address_rect_min_width, amount_bounding_rect.width() + date_bounding_rect.width());
        const auto search = m_minimum_width.find(index.row());
        if (search == m_minimum_width.end() || search->second != minimum_width) {
            m_minimum_width[index.row()] = minimum_width;
            Q_EMIT width_changed(index);
        }

        painter->restore();
    }

    inline QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const auto search = m_minimum_width.find(index.row());
        const int minimum_text_width = search == m_minimum_width.end() ? 0 : search->second;
        return {DECORATION_SIZE + 8 + minimum_text_width, DECORATION_SIZE};
    }

    int unit;

Q_SIGNALS:
    //! An intermediate signal for emitting from the `paint() const` member function.
    void width_changed(const QModelIndex& index) const;

private:
    const PlatformStyle* platformStyle;
    mutable std::map<int, int> m_minimum_width;
};

#include <qt/overviewpage.moc>

OverviewPage::OverviewPage(const PlatformStyle *platformStyle, QWidget *parent) :
    QWidget(parent),
    ui(new Ui::OverviewPage),
    clientModel(nullptr),
    walletModel(nullptr),
    txdelegate(new TxViewDelegate(platformStyle, this))
{
    ui->setupUi(this);

    m_balances.balance = -1;

    // use a SingleColorIcon for the "out of sync warning" icon
    QIcon icon = platformStyle->SingleColorIcon(":/icons/warning");
    icon.addPixmap(icon.pixmap(QSize(64,64), QIcon::Normal), QIcon::Disabled); // also set the disabled icon because we are using a disabled QPushButton to work around missing HiDPI support of QLabel (https://bugreports.qt.io/browse/QTBUG-42503)
    ui->labelTransactionsStatus->setIcon(icon);
    ui->labelWalletStatus->setIcon(icon);

    // Recent transactions
    ui->listTransactions->setItemDelegate(txdelegate);
    ui->listTransactions->setIconSize(QSize(DECORATION_SIZE, DECORATION_SIZE));
    ui->listTransactions->setMinimumHeight(NUM_ITEMS * (DECORATION_SIZE + 2));
    ui->listTransactions->setAttribute(Qt::WA_MacShowFocusRect, false);

    connect(ui->listTransactions, &TransactionOverviewWidget::clicked, this, &OverviewPage::handleTransactionClicked);

    // start with displaying the "out of sync" warnings
    showOutOfSyncWarning(true);
    connect(ui->labelWalletStatus, &QPushButton::clicked, this, &OverviewPage::handleOutOfSyncWarningClicks);
    connect(ui->labelTransactionsStatus, &QPushButton::clicked, this, &OverviewPage::handleOutOfSyncWarningClicks);

    auto wrapWithBadge = [this](QLabel* label, const QString& text, const QString& tooltip) -> QWidget* {
        int idx = ui->gridLayout->indexOf(label);
        if (idx < 0) return label;
        int row = 0, col = 0, rs = 1, cs = 1;
        ui->gridLayout->getItemPosition(idx, &row, &col, &rs, &cs);
        ui->gridLayout->removeWidget(label);
        QWidget* box = GUIUtil::createInfoLabel(label, text, tooltip, true, ui->frame);
        ui->gridLayout->addWidget(box, row, col, rs, cs, Qt::AlignLeft | Qt::AlignVCenter);
        return box;
    };

    wrapWithBadge(ui->labelBalanceText, tr("Disponível"),
                  tr("Saldo já confirmado na rede e pronto para enviar ou gastar."));
    m_pending_label_box = wrapWithBadge(ui->labelPendingText, tr("A confirmar"),
                                        tr("Transações recentes aguardando confirmação no próximo bloco."));
    m_immature_label_box = wrapWithBadge(ui->labelImmatureText, tr("Em liberação (mineração)"),
                                         tr("Moedas recém-mineradas aguardando blocos de maturação para poderem ser gastas."));

    m_other_addrs_label_box = GUIUtil::createInfoLabel(
        tr("Outros endereços"),
        tr("Saldo em outros endereços (ou endereços de troco) desta carteira. O saldo exibido acima refere-se apenas ao endereço principal."),
        true, false, ui->frame);
    m_other_addrs_value = new QLabel(ui->frame);
    m_other_addrs_value->setFont(ui->labelBalance->font());
    m_other_addrs_value->setCursor(Qt::IBeamCursor);
    m_other_addrs_value->setAlignment(Qt::AlignRight | Qt::AlignTrailing | Qt::AlignVCenter);
    m_other_addrs_value->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::TextSelectableByKeyboard | Qt::TextSelectableByMouse);
    m_other_addrs_value->setToolTip(tr("Total em outros endereços desta carteira (excluindo o endereço principal e ativos/handles)."));
    m_other_addrs_label_box->setVisible(false);
    m_other_addrs_value->setVisible(false);
    ui->gridLayout->addWidget(m_other_addrs_label_box, 6, 0, Qt::AlignLeft | Qt::AlignVCenter);
    ui->gridLayout->addWidget(m_other_addrs_value, 6, 1, Qt::AlignRight | Qt::AlignVCenter);

    setupIdentityCard();
}

void OverviewPage::setupIdentityCard()
{
    QFrame* idFrame = new QFrame(this);
    idFrame->setObjectName("identityCard");
    idFrame->setFrameShape(QFrame::StyledPanel);
    idFrame->setFrameShadow(QFrame::Raised);
    idFrame->setStyleSheet(
        "QFrame#identityCard {"
        "  background-color: #e4e8ee;"
        "  border: 1px solid #c9d1db;"
        "  border-radius: 6px;"
        "}");

    QVBoxLayout* cardLayout = new QVBoxLayout(idFrame);
    cardLayout->setContentsMargins(12, 10, 12, 10);
    cardLayout->setSpacing(8);

    QFont boldFont = font();
    boldFont.setBold(true);

    QHBoxLayout* nickRow = new QHBoxLayout();
    nickRow->setSpacing(6);
    QWidget* nickTitle = GUIUtil::createInfoLabel(
        tr("Handle"),
        tr("Seu @handle único na blockchain. Outras pessoas podem te enviar PUDIM usando apenas o seu @handle."),
        true, true, idFrame);

    m_primary_nick_label = new QLabel(tr("Nenhum"), idFrame);
    m_primary_nick_label->setFont(boldFont);
    m_primary_nick_label->setTextInteractionFlags(Qt::TextSelectableByMouse);

    m_nick_copy_btn = new QPushButton(tr("Copiar"), idFrame);
    m_nick_copy_btn->setVisible(false);
    connect(m_nick_copy_btn, &QPushButton::clicked, this, [this]() {
        if (!m_primary_nick.isEmpty()) {
            GUIUtil::setClipboard(m_primary_nick);
            m_nick_copy_btn->setText(tr("Copiado!"));
            QTimer::singleShot(1500, this, [this]() {
                m_nick_copy_btn->setText(tr("Copiar"));
            });
        }
    });

    m_nick_manage_btn = new QPushButton(tr("Criar handle"), idFrame);
    connect(m_nick_manage_btn, &QPushButton::clicked, this, [this]() {
        Q_EMIT changeAddressClicked();
    });

    nickRow->addWidget(nickTitle);
    nickRow->addWidget(m_primary_nick_label, 1);
    nickRow->addWidget(m_nick_copy_btn);
    nickRow->addWidget(m_nick_manage_btn);
    cardLayout->addLayout(nickRow);

    QHBoxLayout* addrRow = new QHBoxLayout();
    addrRow->setSpacing(6);
    QWidget* addrTitle = GUIUtil::createInfoLabel(
        tr("Endereço principal"),
        tr("Seu endereço padrão para receber Pudimcoin. Você pode trocar o endereço principal clicando em 'Trocar'."),
        true, true, idFrame);

    m_primary_addr_label = new QLabel(tr("Carregando..."), idFrame);
    m_primary_addr_label->setFont(GUIUtil::fixedPitchFont());
    m_primary_addr_label->setTextInteractionFlags(Qt::TextSelectableByMouse);

    m_copy_addr_btn = new QPushButton(tr("Copiar"), idFrame);
    connect(m_copy_addr_btn, &QPushButton::clicked, this, [this]() {
        if (!m_primary_addr.isEmpty()) {
            GUIUtil::setClipboard(m_primary_addr);
            m_copy_addr_btn->setText(tr("Copiado!"));
            QTimer::singleShot(1500, this, [this]() {
                m_copy_addr_btn->setText(tr("Copiar"));
            });
        }
    });

    m_change_addr_btn = new QPushButton(tr("Trocar"), idFrame);
    m_change_addr_btn->setToolTip(tr("Abrir Meus endereços para escolher o endereço principal ou gerenciar handles"));
    connect(m_change_addr_btn, &QPushButton::clicked, this, [this]() {
        Q_EMIT changeAddressClicked();
    });

    addrRow->addWidget(addrTitle);
    addrRow->addWidget(m_primary_addr_label, 1);
    addrRow->addWidget(m_copy_addr_btn);
    addrRow->addWidget(m_change_addr_btn);
    cardLayout->addLayout(addrRow);

    ui->topLayout->insertWidget(1, idFrame);
    ui->topLayout->insertSpacing(2, 10);
}

void OverviewPage::refreshIdentityCard()
{
    if (!walletModel) return;

    m_primary_addr = walletModel->getPrimaryAddress();
    m_primary_addr_label->setText(m_primary_addr.isEmpty() ? tr("(nenhum endereço)") : m_primary_addr);
    m_copy_addr_btn->setEnabled(!m_primary_addr.isEmpty());

    m_primary_nick = walletModel->getPrimaryHandle();
    if (!m_primary_nick.isEmpty()) {
        m_primary_nick_label->setText(m_primary_nick);
        m_primary_nick_label->setStyleSheet("");
        m_nick_copy_btn->setVisible(true);
        m_nick_manage_btn->setText(tr("Gerenciar"));
    } else {
        m_primary_nick_label->setText(tr("Nenhum"));
        m_primary_nick_label->setStyleSheet("color: #6c757d;");
        m_nick_copy_btn->setVisible(false);
        m_nick_manage_btn->setText(tr("Criar handle"));
    }
}

void OverviewPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    refreshIdentityCard();
    if (walletModel && m_balances.balance != -1) {
        setBalance(m_balances);
    }
}

void OverviewPage::handleTransactionClicked(const QModelIndex &index)
{
    if(filter)
        Q_EMIT transactionClicked(filter->mapToSource(index));
}

void OverviewPage::handleOutOfSyncWarningClicks()
{
    Q_EMIT outOfSyncWarningClicked();
}

void OverviewPage::setPrivacy(bool privacy)
{
    m_privacy = privacy;
    if (m_balances.balance != -1) {
        setBalance(m_balances);
    }

    ui->listTransactions->setVisible(!m_privacy);

    const QString status_tip = m_privacy ? tr("Privacy mode activated for the Overview tab. To unmask the values, uncheck Settings->Mask values.") : "";
    setStatusTip(status_tip);
    QStatusTipEvent event(status_tip);
    QApplication::sendEvent(this, &event);
}

OverviewPage::~OverviewPage()
{
    delete ui;
}

void OverviewPage::setBalance(const interfaces::WalletBalances& balances)
{
    int unit = walletModel->getOptionsModel()->getDisplayUnit();
    m_balances = balances;
    bool showPending = false;
    bool showWatchOnlyPending = balances.unconfirmed_watch_only_balance != 0;
    bool showImmature = false;
    bool showWatchOnlyImmature = balances.immature_watch_only_balance != 0;
    bool showOther = false;

    if (walletModel->wallet().privateKeysDisabled()) {
        ui->labelBalance->setText(BitcoinUnits::formatWithPrivacy(unit, balances.watch_only_balance, BitcoinUnits::SeparatorStyle::ALWAYS, m_privacy));
        ui->labelUnconfirmed->setText(BitcoinUnits::formatWithPrivacy(unit, balances.unconfirmed_watch_only_balance, BitcoinUnits::SeparatorStyle::ALWAYS, m_privacy));
        ui->labelImmature->setText(BitcoinUnits::formatWithPrivacy(unit, balances.immature_watch_only_balance, BitcoinUnits::SeparatorStyle::ALWAYS, m_privacy));
        ui->labelTotal->setText(BitcoinUnits::formatWithPrivacy(unit, balances.watch_only_balance + balances.unconfirmed_watch_only_balance + balances.immature_watch_only_balance, BitcoinUnits::SeparatorStyle::ALWAYS, m_privacy));
    } else {
        const interfaces::PrimaryAddressBalances primary = walletModel->getPrimaryAddressBalances();
        ui->labelBalance->setText(BitcoinUnits::formatWithPrivacy(unit, primary.available, BitcoinUnits::SeparatorStyle::ALWAYS, m_privacy));
        ui->labelUnconfirmed->setText(BitcoinUnits::formatWithPrivacy(unit, primary.pending, BitcoinUnits::SeparatorStyle::ALWAYS, m_privacy));
        ui->labelImmature->setText(BitcoinUnits::formatWithPrivacy(unit, primary.immature, BitcoinUnits::SeparatorStyle::ALWAYS, m_privacy));
        ui->labelTotal->setText(BitcoinUnits::formatWithPrivacy(unit, primary.available + primary.pending + primary.immature, BitcoinUnits::SeparatorStyle::ALWAYS, m_privacy));
        showPending = primary.pending != 0;
        showImmature = primary.immature != 0;
        showOther = primary.other_total > 0;
        if (m_other_addrs_value) {
            m_other_addrs_value->setText(BitcoinUnits::formatWithPrivacy(unit, primary.other_total, BitcoinUnits::SeparatorStyle::ALWAYS, m_privacy));
        }

        if (walletModel->wallet().isLegacy()) {
            ui->labelWatchAvailable->setText(BitcoinUnits::formatWithPrivacy(unit, balances.watch_only_balance, BitcoinUnits::SeparatorStyle::ALWAYS, m_privacy));
            ui->labelWatchPending->setText(BitcoinUnits::formatWithPrivacy(unit, balances.unconfirmed_watch_only_balance, BitcoinUnits::SeparatorStyle::ALWAYS, m_privacy));
            ui->labelWatchImmature->setText(BitcoinUnits::formatWithPrivacy(unit, balances.immature_watch_only_balance, BitcoinUnits::SeparatorStyle::ALWAYS, m_privacy));
            ui->labelWatchTotal->setText(BitcoinUnits::formatWithPrivacy(unit, balances.watch_only_balance + balances.unconfirmed_watch_only_balance + balances.immature_watch_only_balance, BitcoinUnits::SeparatorStyle::ALWAYS, m_privacy));
        }
    }

    bool showTotal = showPending || showWatchOnlyPending || showImmature || showWatchOnlyImmature;

    ui->labelUnconfirmed->setVisible(showPending || showWatchOnlyPending);
    if (m_pending_label_box) m_pending_label_box->setVisible(showPending || showWatchOnlyPending);
    ui->labelWatchPending->setVisible(!walletModel->wallet().privateKeysDisabled() && showWatchOnlyPending);

    ui->labelImmature->setVisible(showImmature || showWatchOnlyImmature);
    if (m_immature_label_box) m_immature_label_box->setVisible(showImmature || showWatchOnlyImmature);
    ui->labelWatchImmature->setVisible(!walletModel->wallet().privateKeysDisabled() && showWatchOnlyImmature);

    ui->line->setVisible(showTotal);
    ui->labelTotalText->setVisible(showTotal);
    ui->labelTotal->setVisible(showTotal);
    ui->lineWatchBalance->setVisible(showTotal && walletModel->wallet().haveWatchOnly() && !walletModel->wallet().privateKeysDisabled());
    ui->labelWatchTotal->setVisible(showTotal && walletModel->wallet().haveWatchOnly() && !walletModel->wallet().privateKeysDisabled());

    if (m_other_addrs_label_box) m_other_addrs_label_box->setVisible(showOther);
    if (m_other_addrs_value) m_other_addrs_value->setVisible(showOther);
}

// show/hide watch-only labels
void OverviewPage::updateWatchOnlyLabels(bool showWatchOnly)
{
    ui->labelSpendable->setVisible(showWatchOnly);      // show spendable label (only when watch-only is active)
    ui->labelWatchonly->setVisible(showWatchOnly);      // show watch-only label
    ui->lineWatchBalance->setVisible(showWatchOnly);    // show watch-only balance separator line
    ui->labelWatchAvailable->setVisible(showWatchOnly); // show watch-only available balance
    ui->labelWatchPending->setVisible(showWatchOnly);   // show watch-only pending balance
    ui->labelWatchTotal->setVisible(showWatchOnly);     // show watch-only total balance

    if (!showWatchOnly)
        ui->labelWatchImmature->hide();
}

void OverviewPage::setClientModel(ClientModel *model)
{
    this->clientModel = model;
    if (model) {
        // Show warning, for example if this is a prerelease version
        connect(model, &ClientModel::alertsChanged, this, &OverviewPage::updateAlerts);
        updateAlerts(model->getStatusBarWarnings());
        connect(model, &ClientModel::numBlocksChanged, this, [this](int, const QDateTime&, double, bool) {
            if (isVisible()) {
                refreshIdentityCard();
            }
        });
    }
}

void OverviewPage::setWalletModel(WalletModel *model)
{
    this->walletModel = model;
    if(model && model->getOptionsModel())
    {
        // Set up transaction list
        filter.reset(new TransactionFilterProxy());
        filter->setSourceModel(model->getTransactionTableModel());
        filter->setLimit(NUM_ITEMS);
        filter->setDynamicSortFilter(true);
        filter->setSortRole(Qt::EditRole);
        filter->setShowInactive(false);
        filter->sort(TransactionTableModel::Date, Qt::DescendingOrder);

        ui->listTransactions->setModel(filter.get());
        ui->listTransactions->setModelColumn(TransactionTableModel::ToAddress);

        // Keep up to date with wallet
        interfaces::Wallet& wallet = model->wallet();
        interfaces::WalletBalances balances = wallet.getBalances();
        setBalance(balances);
        connect(model, &WalletModel::balanceChanged, this, &OverviewPage::setBalance);
        connect(model, &WalletModel::primaryIdentityChanged, this, [this]() {
            refreshIdentityCard();
            if (m_balances.balance != -1) {
                setBalance(m_balances);
            }
        });

        connect(model->getOptionsModel(), &OptionsModel::displayUnitChanged, this, &OverviewPage::updateDisplayUnit);

        updateWatchOnlyLabels(wallet.haveWatchOnly() && !model->wallet().privateKeysDisabled());
        connect(model, &WalletModel::notifyWatchonlyChanged, [this](bool showWatchOnly) {
            updateWatchOnlyLabels(showWatchOnly && !walletModel->wallet().privateKeysDisabled());
        });
    }

    // update the display unit, to not use the default ("BTC")
    updateDisplayUnit();
    refreshIdentityCard();
}

void OverviewPage::updateDisplayUnit()
{
    if(walletModel && walletModel->getOptionsModel())
    {
        if (m_balances.balance != -1) {
            setBalance(m_balances);
        }

        // Update txdelegate->unit with the current unit
        txdelegate->unit = walletModel->getOptionsModel()->getDisplayUnit();

        ui->listTransactions->update();
    }
}

void OverviewPage::updateAlerts(const QString &warnings)
{
    this->ui->labelAlerts->setVisible(!warnings.isEmpty());
    this->ui->labelAlerts->setText(warnings);
}

void OverviewPage::showOutOfSyncWarning(bool fShow)
{
    ui->labelWalletStatus->setVisible(fShow);
    ui->labelTransactionsStatus->setVisible(fShow);
}
