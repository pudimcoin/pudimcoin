#ifndef BITCOIN_QT_NICKNAMESPAGE_H
#define BITCOIN_QT_NICKNAMESPAGE_H

#include <QWidget>

class ClientModel;
class PlatformStyle;
class WalletModel;

QT_BEGIN_NAMESPACE
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;
QT_END_NAMESPACE

class NicknamesPage : public QWidget
{
    Q_OBJECT

public:
    explicit NicknamesPage(const PlatformStyle* platformStyle, QWidget* parent = nullptr);

    void setClientModel(ClientModel* clientModel);
    void setWalletModel(WalletModel* walletModel);

public Q_SLOTS:
    void refreshMyNicknames();

Q_SIGNALS:
    void sendToNickname(const QString& nickname);

protected:
    void showEvent(QShowEvent* event) override;

private Q_SLOTS:
    void onCheckClicked();
    void onRegisterClicked();
    void onSendToCheckedClicked();
    void onTransferClicked();
    void onBurnClicked();
    void onSelectionChanged();

private:
    std::string walletRpcUri() const;
    QString selectedNickname() const;

    const PlatformStyle* m_platform_style{nullptr};
    ClientModel* m_client_model{nullptr};
    WalletModel* m_wallet_model{nullptr};

    QLineEdit* m_nick_edit{nullptr};
    QPushButton* m_check_btn{nullptr};
    QPushButton* m_register_btn{nullptr};
    QPushButton* m_send_checked_btn{nullptr};
    QLabel* m_status_label{nullptr};

    QTableWidget* m_table{nullptr};
    QPushButton* m_refresh_btn{nullptr};
    QPushButton* m_transfer_btn{nullptr};
    QPushButton* m_burn_btn{nullptr};

    QString m_last_checked_nick;
};

#endif // BITCOIN_QT_NICKNAMESPAGE_H
