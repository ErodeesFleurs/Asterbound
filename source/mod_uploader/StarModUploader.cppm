module;
#include <QMainWindow>
#include <QLabel>
#include <QListWidget>
#include <QImage>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QCheckBox>

class QProgressDialog;
#include "steam/steam_api.h"
#include "steam/steam_api_flat.h"
import star.steam_dispatch;

import std;
import star.io_device;
import star.json;
import star.map;
import star.asset_source;
import star.string;
import star.directory_asset_source;
import star.s_plain_text_edit;
import star.logging;
import star.random;
import star.format;

namespace Star {

// The entry point owns these services until the uploader and its callbacks stop.
class ModUploader : public QMainWindow {
public:
    [[nodiscard]] static std::expected<std::unique_ptr<ModUploader>, StarException>
    create(Logger& logger, RandomService& random);
private:
    void select_directory_();
    void load_directory_();
    void select_preview_();
    void write_metadata_();
    void reset_mod_id_();
    void upload_to_steam_();

    ModUploader(Logger& logger, RandomService& random);
    void show_error_(StarException const& error);
    [[nodiscard]] std::expected<void, StarException> load_directory_impl_();
    [[nodiscard]] std::expected<void, StarException> write_metadata_impl_();
    [[nodiscard]] std::expected<void, StarException> save_preview_(QImage const& preview);
    [[nodiscard]] std::expected<void, StarException> reset_mod_id_impl_();
    [[nodiscard]] std::expected<void, StarException>
    upload_to_steam_impl_(QProgressDialog& progress);
    void closeEvent(QCloseEvent* event) override;
    [[nodiscard]] std::expected<void, StarException>
    on_steam_create_item_(CreateItemResult_t& result, bool ioFailure);
    [[nodiscard]] std::expected<void, StarException>
    on_steam_submit_item_(SubmitItemUpdateResult_t& result, bool ioFailure);

    Logger& logger_;
    RandomService& random_;

    // The section outlives its independently owned children during destruction.
    std::unique_ptr<QWidget> editorSection_;
    std::unique_ptr<QPushButton> reloadButton_;
    std::unique_ptr<QLabel> directoryLabel_;
    std::unique_ptr<QLineEdit> nameEditor_;
    std::unique_ptr<QLineEdit> titleEditor_;
    std::unique_ptr<QLineEdit> authorEditor_;
    std::unique_ptr<QLineEdit> versionEditor_;
    std::unique_ptr<SPlainTextEdit> descriptionEditor_;
    std::unique_ptr<QLabel> previewImageLabel_;
    std::unique_ptr<QLabel> modIdLabel_;
    HashMap<String, std::unique_ptr<QCheckBox>> categorySelectors_;

    std::optional<String> modDirectory_;
    std::shared_ptr<DirectoryAssetSource> assetSource_;
    QImage modPreview_;

    SteamDispatch steamDispatch_;
    bool closing_ = false;

    std::optional<std::pair<CreateItemResult_t, bool>> steamItemCreateResult_;
    std::optional<std::pair<SubmitItemUpdateResult_t, bool>> steamItemSubmitResult_;
};

}  // namespace Star

export module star.mod_uploader;

export namespace Star {
using ::Star::ModUploader;
}
