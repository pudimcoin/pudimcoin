// Copyright (c) 2011-2018 The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_QT_ADDRESSBOOKPAGE_H
#define BITCOIN_QT_ADDRESSBOOKPAGE_H

#include <QDialog>

class AddressBookSortFilterProxyModel;
class AddressTableModel;
class PlatformStyle;

namespace Ui {
    class AddressBookPage;
}

QT_BEGIN_NAMESPACE
class QGroupBox;
class QItemSelection;
class QLabel;
class QLineEdit;
class QMenu;
class QModelIndex;
class QPushButton;
class QShowEvent;
class QTableWidget;
QT_END_NAMESPACE

/** Widget that shows a list of sending or receiving addresses.
  */
class AddressBookPage : public QDialog
{
    Q_OBJECT

public:
    enum Tabs {
        SendingTab = 0,
        ReceivingTab = 1
    };

    enum Mode {
        ForSelection, /**< Open address book to pick address */
        ForEditing  /**< Open address book for editing */
    };

    explicit AddressBookPage(const PlatformStyle *platformStyle, Mode mode, Tabs tab, QWidget *parent = nullptr);
    ~AddressBookPage();

    void setModel(AddressTableModel *model);
    const QString &getReturnValue() const { return returnValue; }

public Q_SLOTS:
    void done(int retval) override;

protected:
    void showEvent(QShowEvent *event) override;

private:
    Ui::AddressBookPage *ui;
    AddressTableModel *model;
    Mode mode;
    Tabs tab;
    QString returnValue;
    AddressBookSortFilterProxyModel *proxyModel;
    QMenu *contextMenu;
    QAction *deleteAction; // to be able to explicitly disable it
    QAction *m_set_primary_action{nullptr};
    QAction *m_transfer_nick_action{nullptr};
    QAction *m_burn_nick_action{nullptr};
    QPushButton *m_set_primary_btn{nullptr};
    QPushButton *m_transfer_nick_btn{nullptr};
    QPushButton *m_burn_nick_btn{nullptr};
    QLineEdit *m_nick_edit{nullptr};
    QPushButton *m_nick_check_btn{nullptr};
    QPushButton *m_nick_register_btn{nullptr};
    QPushButton *m_nick_send_btn{nullptr};
    QLabel *m_nick_status_label{nullptr};
    QGroupBox *m_offers_group{nullptr};
    QTableWidget *m_offers_table{nullptr};
    QPushButton *m_accept_offer_btn{nullptr};
    QPushButton *m_reject_offer_btn{nullptr};
    QPushButton *m_cancel_offer_btn{nullptr};
    QString m_last_checked_nick;
    QString newAddressToSelect;

    void setupHandleControls();
    void selectDefaultAddress();
    void refreshPendingOffers();
    void onOfferSelectionChanged();
    QString selectedAddress() const;
    QString selectedPrimaryHandle() const;
    std::string walletRpcUri() const;

private Q_SLOTS:
    /** Delete currently selected address entry */
    void on_deleteAddress_clicked();
    /** Create a new address for receiving coins and / or add a new address book entry */
    void on_newAddress_clicked();
    /** Copy address of currently selected address entry to clipboard */
    void on_copyAddress_clicked();
    /** Copy label of currently selected address entry to clipboard (no button) */
    void onCopyLabelAction();
    /** Edit currently selected address entry (no button) */
    void onEditAction();
    /** Export button clicked */
    void on_exportButton_clicked();
    void onSetPrimaryClicked();
    void onCheckHandleClicked();
    void onRegisterHandleClicked();
    void onSendCheckedHandleClicked();
    void onTransferHandleClicked();
    void onBurnHandleClicked();
    void onAcceptOfferClicked();
    void onRejectOfferClicked();
    void onCancelOfferClicked();

    /** Set button states based on selected tab and selection */
    void selectionChanged();
    /** Spawn contextual menu (right mouse menu) for address book entry */
    void contextualMenu(const QPoint &point);
    /** New entry/entries were added to address table */
    void selectNewAddress(const QModelIndex &parent, int begin, int /*end*/);

Q_SIGNALS:
    void sendCoins(QString addr);
};

#endif // BITCOIN_QT_ADDRESSBOOKPAGE_H
