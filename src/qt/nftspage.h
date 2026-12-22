#ifndef BITCOIN_QT_NFTSPAGE_H
#define BITCOIN_QT_NFTSPAGE_H

#include <QPixmap>
#include <QWidget>

#include <atomic>
#include <string>
#include <utility>
#include <vector>

class ClientModel;
class PlatformStyle;
class WalletModel;

class QLabel;
class QLineEdit;
class QListWidget;
class QMovie;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QResizeEvent;
class QDoubleSpinBox;
class QStackedWidget;
class QTableWidget;
class QTabWidget;
class QTimer;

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
    void onPlayAudioClicked();
    void onOpenLinkClicked();
    void onForceDownloadClicked();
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
    void clearMediaPreview();
    void updatePreviewScaling();
    void renderVerifiedMedia(const QByteArray& data, const QString& uri, const QString& contentType, const QString& expectedHash);
    void loadMediaAsync(const QString& nftId, const QString& uri, const QString& expectedHash, bool allowLarge = false);

    const PlatformStyle* platformStyle{nullptr};
    ClientModel* clientModel{nullptr};
    WalletModel* walletModel{nullptr};

    QTabWidget* tabs{nullptr};
    QTableWidget* nftTable{nullptr};
    QTableWidget* collectionTable{nullptr};

    QStackedWidget* previewStack{nullptr};
    QLabel* previewLabel{nullptr};
    QWidget* audioPlayerWidget{nullptr};
    QLabel* audioTimeLabel{nullptr};
    QProgressBar* audioProgressBar{nullptr};
    QTimer* audioTimer{nullptr};
    QPixmap currentFullPixmap;
    QMovie* activeMovie{nullptr};
    QPushButton* playAudioBtn{nullptr};
    QPushButton* forceDownloadBtn{nullptr};
    QPushButton* openLinkBtn{nullptr};
    QLabel* hashBadgeLabel{nullptr};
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

    QString currentAudioPath;
    bool audioPlaying{false};
    QString currentRenderedNftId;
    QString currentRenderedUri;
    std::atomic<uint64_t> mediaLoadSeq{0};

    std::vector<NftItem> m_nfts;
    std::vector<CollectionItem> m_collections;
};

#endif // BITCOIN_QT_NFTSPAGE_H
