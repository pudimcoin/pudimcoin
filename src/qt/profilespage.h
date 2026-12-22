#ifndef BITCOIN_QT_PROFILESPAGE_H
#define BITCOIN_QT_PROFILESPAGE_H

#include <QWidget>

#include <atomic>
#include <set>
#include <string>
#include <vector>

class ClientModel;
class PlatformStyle;
class WalletModel;

class NftCardWidget;
class QGridLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QResizeEvent;
class QScrollArea;
class QShowEvent;

class ProfilesPage : public QWidget
{
    Q_OBJECT

public:
    explicit ProfilesPage(const PlatformStyle* platformStyle, QWidget* parent = nullptr);
    ~ProfilesPage();

    void setClientModel(ClientModel* clientModel);
    void setWalletModel(WalletModel* walletModel);

public Q_SLOTS:
    void refreshUsers();
    void loadProfile(const QString& query);

Q_SIGNALS:
    void sendCoinsRequested(const QString& addressOrHandle);
    void tradeRequested(const QString& addressOrHandle);
    void openMarketplaceRequested();

protected:
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private Q_SLOTS:
    void onSearchClicked();
    void onMyProfileClicked();
    void onUserListSelectionChanged();
    void onCopyAddressClicked();
    void onEditBioClicked();
    void onSendPudimClicked();
    void onProposeTradeClicked();

private:
    struct UserSummary {
        QString handle;
        QString address;
        QString bio;
        int nft_count{0};
    };

    struct ProfileNft {
        QString nft_id;
        QString name;
        QString description;
        QString collection_name;
        QString creator_display;
        QString uri;
        QString content_hash;
        bool listed{false};
        double listing_price{0.0};
        bool listing_restricted{false};
    };

    bool executeWalletRpc(const std::string& command, QString& outJson, QString& outError) const;
    void refreshMyHandlesCache();
    void renderProfileHeader();
    void rebuildNftGrid();
    void relayoutNftGrid();
    void openNftDetailDialog(const ProfileNft& item);

    const PlatformStyle* platformStyle{nullptr};
    ClientModel* clientModel{nullptr};
    WalletModel* walletModel{nullptr};

    QLineEdit* searchEdit{nullptr};
    QListWidget* userList{nullptr};

    QWidget* profileContainer{nullptr};
    QLabel* titleLabel{nullptr};
    QLabel* addressLabel{nullptr};
    QPushButton* copyAddrBtn{nullptr};
    QLabel* bioLabel{nullptr};
    QLabel* bioHintLabel{nullptr};
    QPushButton* editBioBtn{nullptr};
    QPushButton* sendPudimBtn{nullptr};
    QPushButton* proposeTradeBtn{nullptr};
    QLabel* nftsHeaderLabel{nullptr};

    QScrollArea* gridScroll{nullptr};
    QWidget* gridContainer{nullptr};
    QGridLayout* gridLayout{nullptr};

    std::vector<UserSummary> m_users;
    std::set<QString> m_myHandles;
    std::set<QString> m_myAddresses;

    bool m_hasLoadedProfile{false};
    QString m_currentHandle;
    QString m_currentAddress;
    QString m_currentBio;
    std::vector<ProfileNft> m_profileNfts;
    std::vector<NftCardWidget*> m_cardWidgets;
    int m_currentGridCols{0};
    std::atomic<uint64_t> m_gridGenSeq{0};
};

#endif // BITCOIN_QT_PROFILESPAGE_H
