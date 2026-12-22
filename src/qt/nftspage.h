#ifndef BITCOIN_QT_NFTSPAGE_H
#define BITCOIN_QT_NFTSPAGE_H

#include <QPixmap>
#include <QWidget>

#include <atomic>
#include <string>
#include <utility>
#include <vector>

class ClientModel;
class NftPreviewWidget;
class PlatformStyle;
class WalletModel;

class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QResizeEvent;
class QDoubleSpinBox;
class QTableWidget;
class QTabWidget;

class NftsPage : public QWidget
{
    Q_OBJECT

public:
    explicit NftsPage(const PlatformStyle* platformStyle, QWidget* parent = nullptr);
    ~NftsPage();

    void setClientModel(ClientModel* clientModel);
    void setWalletModel(WalletModel* walletModel);

public Q_SLOTS:
    void refreshAll();
    void openTradeWith(const QString& counterparty);

private Q_SLOTS:
    void onNftSelectionChanged();
    void onCollectionSelectionChanged();
    void onCreateCollectionClicked();
    void onMintNftClicked(const QString& preselectedCollectionId = QString());
    void onTransferNftClicked();
    void onSellNftClicked();
    void onCancelListingClicked();
    void onUpdateUriClicked();
    void onBurnNftClicked();
    void onCopyNftIdClicked();
    void onCopyCollectionIdClicked();
    void onMintInSelectedCollectionClicked();
    void onLoadCounterpartyNftsClicked();
    void onCreateTradeOfferClicked();
    void onInspectTradeOfferClicked();
    void onAcceptTradeOfferClicked();

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    struct NftItem {
        QString nft_id;
        QString collection_id;
        QString collection_name;
        QString name;
        QString description;
        QString uri;
        QString content_hash;
        QString owner_address;
        QString owner_handle;
        QString creator_address;
        QString creator_handle;
        bool listed{false};
        double listing_price{0.0};
        int minted_height{0};
        bool pending{false};
        QString pending_action;
    };

    struct CollectionItem {
        QString collection_id;
        QString name;
        QString description;
        int max_supply{0};
        int minted_count{0};
        bool pending{false};
    };

    bool executeWalletRpc(const std::string& command, QString& outJson, QString& outError) const;
    void updateNftDetailPanel();

    const PlatformStyle* platformStyle{nullptr};
    ClientModel* clientModel{nullptr};
    WalletModel* walletModel{nullptr};

    QTabWidget* tabs{nullptr};
    QTableWidget* nftTable{nullptr};
    QTableWidget* collectionTable{nullptr};

    NftPreviewWidget* previewWidget{nullptr};
    QLabel* detailNameLabel{nullptr};
    QLabel* detailCreatorLabel{nullptr};
    QLabel* detailCollectionLabel{nullptr};
    QLabel* detailDescLabel{nullptr};
    QLabel* detailUriLabel{nullptr};
    QLabel* detailIdLabel{nullptr};
    QLabel* detailStatusLabel{nullptr};

    QPushButton* transferNftBtn{nullptr};
    QPushButton* sellNftBtn{nullptr};
    QPushButton* cancelListingBtn{nullptr};
    QPushButton* updateUriBtn{nullptr};
    QPushButton* burnNftBtn{nullptr};
    QPushButton* copyNftIdBtn{nullptr};

    QLineEdit* tradeCounterpartyEdit{nullptr};
    QListWidget* tradeMyNftsList{nullptr};
    QListWidget* tradeTheirNftsList{nullptr};
    QDoubleSpinBox* tradeMyPudimSpin{nullptr};
    QPlainTextEdit* tradeOutCodeEdit{nullptr};
    QPlainTextEdit* tradeInCodeEdit{nullptr};
    QLabel* tradeInspectLabel{nullptr};
    QPushButton* tradeAcceptBtn{nullptr};

    QPushButton* mintInColBtn{nullptr};
    QPushButton* copyColIdBtn{nullptr};

    QString currentRenderedNftId;
    QString currentRenderedUri;

    std::vector<NftItem> m_nfts;
    std::vector<CollectionItem> m_collections;
};

#endif // BITCOIN_QT_NFTSPAGE_H
