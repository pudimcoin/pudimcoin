#ifndef BITCOIN_QT_MARKETPLACEPAGE_H
#define BITCOIN_QT_MARKETPLACEPAGE_H

#include <QPixmap>
#include <QWidget>

#include <atomic>
#include <map>
#include <string>
#include <vector>

class ClientModel;
class PlatformStyle;
class WalletModel;

class QComboBox;
class QGridLayout;
class QLabel;
class QLineEdit;
class QMovie;
class QProgressBar;
class QPushButton;
class QResizeEvent;
class QScrollArea;
class QShowEvent;
class QStackedWidget;
class QTimer;

class MarketplacePage : public QWidget
{
    Q_OBJECT

public:
    explicit MarketplacePage(const PlatformStyle* platformStyle, QWidget* parent = nullptr);
    ~MarketplacePage();

    void setClientModel(ClientModel* clientModel);
    void setWalletModel(WalletModel* walletModel);

public Q_SLOTS:
    void refreshListings();

protected:
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private Q_SLOTS:
    void onBuyClicked();
    void onPlayAudioClicked();
    void onOpenLinkClicked();
    void onForceDownloadClicked();
    void rebuildGrid();

private:
    struct ListingItem {
        QString nft_id;
        QString name;
        QString collection_name;
        QString seller_address;
        QString seller_handle;
        QString creator_address;
        QString creator_handle;
        QString description;
        QString uri;
        QString content_hash;
        double price{0.0};
        bool restricted{false};
        bool is_mine{false};
        QString allowed_buyers_text;
    };

    bool executeWalletRpc(const std::string& command, QString& outJson, QString& outError) const;
    void relayoutGrid();
    void selectListing(int index);
    void clearDetailPreview();
    void updateDetailScaling();
    void renderVerifiedDetail(const QByteArray& data, const QString& uri, const QString& contentType, const QString& expectedHash);
    void loadDetailMediaAsync(const QString& nftId, const QString& uri, const QString& expectedHash, bool allowLarge = false);
    void loadCardThumbAsync(const QString& nftId, const QString& uri, const QString& expectedHash, QLabel* thumbLabel, uint64_t gridGen);

    const PlatformStyle* platformStyle{nullptr};
    ClientModel* clientModel{nullptr};
    WalletModel* walletModel{nullptr};

    QLineEdit* searchEdit{nullptr};
    QComboBox* filterCombo{nullptr};
    QScrollArea* gridScroll{nullptr};
    QWidget* gridContainer{nullptr};
    QGridLayout* gridLayout{nullptr};

    QStackedWidget* previewStack{nullptr};
    QLabel* previewLabel{nullptr};
    QWidget* audioPlayerWidget{nullptr};
    QPushButton* playAudioBtn{nullptr};
    QProgressBar* audioProgressBar{nullptr};
    QLabel* audioTimeLabel{nullptr};
    QTimer* audioTimer{nullptr};
    QPushButton* forceDownloadBtn{nullptr};
    QPushButton* openLinkBtn{nullptr};
    QLabel* hashBadgeLabel{nullptr};

    QLabel* detailNameLabel{nullptr};
    QLabel* detailPriceLabel{nullptr};
    QLabel* detailSellerLabel{nullptr};
    QLabel* detailCreatorLabel{nullptr};
    QLabel* detailCollectionLabel{nullptr};
    QLabel* detailAccessLabel{nullptr};
    QLabel* detailDescLabel{nullptr};
    QPushButton* buyBtn{nullptr};

    QPixmap currentFullPixmap;
    QMovie* activeMovie{nullptr};
    QString currentAudioPath;
    bool audioPlaying{false};
    QString selectedNftId;
    QString currentRenderedNftId;
    int selectedIndex{-1};
    int currentGridCols{0};

    std::atomic<uint64_t> detailLoadSeq{0};
    std::atomic<uint64_t> gridGenSeq{0};
    std::vector<ListingItem> m_listings;
    std::vector<int> m_filteredIndices;
    std::vector<QWidget*> m_cardWidgets;
};

#endif // BITCOIN_QT_MARKETPLACEPAGE_H
