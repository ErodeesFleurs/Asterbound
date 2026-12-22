#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QCloseEvent>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressDialog>
#include <QPushButton>
#include <QVBoxLayout>

#include "steam/steam_api.h"
#include "steam/steam_api_flat.h"

import std;
import star.format;
import star.output_proxy;
import star.string;
import star.list;
import star.json;

import star.mod_uploader;
import star.steam_dispatch;
import star.s_plain_text_edit;
import star.io_device;
import star.map;
import star.asset_source;
import star.directory_asset_source;
import star.file;
import star.thread;
import star.lexical_cast;
import star.string_conversion;
import star.packed_asset_source;
import star.logging;
import star.random;

namespace Star {
std::expected<std::unique_ptr<ModUploader>, StarException>
ModUploader::create(Logger& logger, RandomService& random) {
    auto uploader = std::unique_ptr<ModUploader>(new ModUploader(logger, random));
    auto initialized = uploader->steamDispatch_.initialize();
    if (!initialized)
        return std::unexpected(std::move(initialized.error()));
    return uploader;
}

void ModUploader::show_error_(StarException const& error) {
    QMessageBox::critical(this, "Error",
                          to_q_string(String(
                              Star::format("{}", Star::output_exception(ExceptionDiagnostic(error),
                                                                        true)))));
}

ModUploader::ModUploader(Logger& logger, RandomService& random)
    : QMainWindow(),
      logger_(logger),
      random_(random) {
    connect(QApplication::instance(), &QCoreApplication::aboutToQuit, this,
            [this] { closing_ = true; });

    auto& selectDirectoryButton = *new QPushButton("Select Mod Directory", this);
    directoryLabel_ = std::make_unique<QLabel>();
    reloadButton_ = std::make_unique<QPushButton>("Reload");
    nameEditor_ = std::make_unique<QLineEdit>();
    titleEditor_ = std::make_unique<QLineEdit>();
    authorEditor_ = std::make_unique<QLineEdit>();
    versionEditor_ = std::make_unique<QLineEdit>();
    descriptionEditor_ = std::make_unique<SPlainTextEdit>();
    previewImageLabel_ = std::make_unique<QLabel>();
    auto& selectPreviewImageButton = *new QPushButton("Select", this);
    modIdLabel_ = std::make_unique<QLabel>();
    auto& resetModIdButton = *new QPushButton("Reset Steam Mod Information", this);
    auto& userAgreementLabel = *new QLabel("By submitting this item, you agree to the <a "
                                           "href=\"http://steamcommunity.com/sharedfiles/"
                                           "workshoplegalagreement\">workshop terms of service</a>",
                                           this);
    auto& uploadButton = *new QPushButton("Upload to Steam!", this);

    categorySelectors_.set("Armor and Clothes", std::make_unique<QCheckBox>("Armor and Clothes"));
    categorySelectors_.set("Character Improvements",
                           std::make_unique<QCheckBox>("Character Improvements"));
    categorySelectors_.set("Cheats and God Items",
                           std::make_unique<QCheckBox>("Cheats and God Items"));
    categorySelectors_.set("Crafting and Building",
                           std::make_unique<QCheckBox>("Crafting and Building"));
    categorySelectors_.set("Dungeons", std::make_unique<QCheckBox>("Dungeons"));
    categorySelectors_.set("Food and Farming", std::make_unique<QCheckBox>("Food and Farming"));
    categorySelectors_.set("Furniture and Objects",
                           std::make_unique<QCheckBox>("Furniture and Objects"));
    categorySelectors_.set("In-Game Tools", std::make_unique<QCheckBox>("In-Game Tools"));
    categorySelectors_.set("Mechanics", std::make_unique<QCheckBox>("Mechanics"));
    categorySelectors_.set("Miscellaneous", std::make_unique<QCheckBox>("Miscellaneous"));
    categorySelectors_.set("Musical Instruments and Songs",
                           std::make_unique<QCheckBox>("Musical Instruments and Songs"));
    categorySelectors_.set("NPCs and Creatures", std::make_unique<QCheckBox>("NPCs and Creatures"));
    categorySelectors_.set("Planets and Environments",
                           std::make_unique<QCheckBox>("Planets and Environments"));
    categorySelectors_.set("Quests", std::make_unique<QCheckBox>("Quests"));
    categorySelectors_.set("Species", std::make_unique<QCheckBox>("Species"));
    categorySelectors_.set("Ships", std::make_unique<QCheckBox>("Ships"));
    categorySelectors_.set("User Interface", std::make_unique<QCheckBox>("User Interface"));
    categorySelectors_.set("Vehicles and Mounts",
                           std::make_unique<QCheckBox>("Vehicles and Mounts"));
    categorySelectors_.set("Weapons", std::make_unique<QCheckBox>("Weapons"));

    modIdLabel_->setOpenExternalLinks(true);
    userAgreementLabel.setOpenExternalLinks(true);

    connect(&selectDirectoryButton, &QPushButton::clicked, this, &ModUploader::select_directory_);
    connect(reloadButton_.get(), &QPushButton::clicked, this, &ModUploader::load_directory_);
    connect(&selectPreviewImageButton, &QPushButton::clicked, this, &ModUploader::select_preview_);
    connect(nameEditor_.get(), &QLineEdit::editingFinished, this, &ModUploader::write_metadata_);
    connect(titleEditor_.get(), &QLineEdit::editingFinished, this, &ModUploader::write_metadata_);
    connect(authorEditor_.get(), &QLineEdit::editingFinished, this, &ModUploader::write_metadata_);
    connect(versionEditor_.get(), &QLineEdit::editingFinished, this, &ModUploader::write_metadata_);
    connect(descriptionEditor_.get(), &SPlainTextEdit::editingFinished, this,
            &ModUploader::write_metadata_);
    connect(&resetModIdButton, &QPushButton::clicked, this, &ModUploader::reset_mod_id_);
    connect(&uploadButton, &QPushButton::clicked, this, &ModUploader::upload_to_steam_);

    for (auto const& pair : categorySelectors_) {
        connect(pair.second.get(), &QCheckBox::clicked, this, &ModUploader::write_metadata_);
    }

    auto& loadDirectoryLayout = *new QHBoxLayout();
    loadDirectoryLayout.addWidget(&selectDirectoryButton);
    loadDirectoryLayout.addWidget(directoryLabel_.get(), 1);
    loadDirectoryLayout.addWidget(reloadButton_.get());

    auto& editorLeftLayout = *new QGridLayout();
    editorLeftLayout.addWidget(new QLabel("Name"), 0, 0);
    editorLeftLayout.addWidget(nameEditor_.get(), 0, 1, 1, 2);

    editorLeftLayout.addWidget(new QLabel("Title"), 1, 0);
    editorLeftLayout.addWidget(titleEditor_.get(), 1, 1, 1, 2);

    editorLeftLayout.addWidget(new QLabel("Author"), 2, 0);
    editorLeftLayout.addWidget(authorEditor_.get(), 2, 1, 1, 2);

    editorLeftLayout.addWidget(new QLabel("Version"), 3, 0);
    editorLeftLayout.addWidget(versionEditor_.get(), 3, 1, 1, 2);

    editorLeftLayout.addWidget(new QLabel("Description"), 4, 0);
    editorLeftLayout.addWidget(descriptionEditor_.get(), 4, 1, 1, 2);

    editorLeftLayout.addWidget(new QLabel("Preview Image"), 5, 0);
    editorLeftLayout.addWidget(previewImageLabel_.get(), 5, 1);
    editorLeftLayout.addWidget(&selectPreviewImageButton, 5, 2);

    editorLeftLayout.addWidget(new QLabel("Mod ID"), 6, 0);
    editorLeftLayout.addWidget(modIdLabel_.get(), 6, 1);
    editorLeftLayout.addWidget(&resetModIdButton, 6, 2);

    editorLeftLayout.addWidget(&userAgreementLabel, 7, 0, 1, 3, Qt::AlignCenter);
    editorLeftLayout.addWidget(&uploadButton, 8, 0, 1, 3);

    editorLeftLayout.setColumnStretch(1, 1);

    auto& categoryLayout = *new QVBoxLayout();
    categoryLayout.addWidget(new QLabel("Categories"));
    auto categoryKeys = categorySelectors_.keys();
    categoryKeys.sort();
    for (auto const& k : categoryKeys) {
        categoryLayout.addWidget(categorySelectors_[k].get());
    }
    categoryLayout.addWidget(new QWidget(), 1);

    auto& editorLayout = *new QHBoxLayout();
    editorLayout.addLayout(&editorLeftLayout, 1);
    editorLayout.addLayout(&categoryLayout);

    editorSection_ = std::make_unique<QWidget>();
    editorSection_->setLayout(&editorLayout);

    auto& mainLayout = *new QVBoxLayout();
    mainLayout.addLayout(&loadDirectoryLayout);
    mainLayout.addWidget(editorSection_.get());

    auto& background = *new QWidget(this);
    background.setLayout(&mainLayout);
    setCentralWidget(&background);

    reloadButton_->setEnabled(false);
    editorSection_->setEnabled(false);

    setWindowTitle("Steam Mod Uploader");
    resize(1000, 600);
}

void ModUploader::select_directory_() {
    QString dir = QFileDialog::getExistingDirectory(this, "Select the top-level mod directory");
    if (dir.isEmpty())
        return;
    modDirectory_ = to_s_string(dir);
    load_directory_();
}

void ModUploader::load_directory_() {
    QProgressDialog progress("Loading mod directory...", "", 0, 0, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setCancelButton(nullptr);
    progress.setAutoReset(false);
    progress.show();

    auto loaded = load_directory_impl_();
    if (!loaded) {
        assetSource_.reset();
        editorSection_->setEnabled(false);
        show_error_(loaded.error());
    }
}

std::expected<void, StarException> ModUploader::load_directory_impl_() {
    if (modDirectory_) {
        auto directory = File::is_directory(*modDirectory_);
        if (!directory)
            return std::unexpected(std::move(directory.error()));
        if (!*directory)
            modDirectory_.reset();
    }

    reloadButton_->setEnabled(modDirectory_.has_value());
    directoryLabel_->setText(modDirectory_ ? to_q_string(*modDirectory_) : QString());
    if (!modDirectory_) {
        editorSection_->setEnabled(false);
        assetSource_.reset();
        return {};
    }

    auto source = DirectoryAssetSource::create(logger_, *modDirectory_);
    if (!source)
        return std::unexpected(std::move(source.error()));

    auto const& metadata = (*source)->metadata();
    std::array<String, 7> fields;
    std::array<std::string_view, 7> keys = {"name",          "friendlyName", "author",
                                            "version",       "description",  "tags",
                                            "steamContentId"};
    for (std::size_t i = 0; i < keys.size(); ++i) {
        auto field = metadata.value(keys[i], "").as<String>();
        if (!field)
            return std::unexpected(
                StarException(Star::format("Invalid mod metadata field '{}'", keys[i]),
                              ExceptionDiagnostic(field.error())));
        fields[i] = std::move(*field);
    }
    auto tags = fields[5].split('|');
    if (!tags)
        return std::unexpected(std::move(tags.error()));

    // Commit the source and editors only after all metadata has been validated.
    assetSource_ = std::move(*source);
    nameEditor_->setText(to_q_string(fields[0]));
    titleEditor_->setText(to_q_string(fields[1]));
    authorEditor_->setText(to_q_string(fields[2]));
    versionEditor_->setText(to_q_string(fields[3]));
    descriptionEditor_->setPlainText(to_q_string(fields[4]));
    for (auto const& pair : categorySelectors_) {
        auto selected = tags->contains(pair.first);
        if (!selected)
            return std::unexpected(std::move(selected.error()));
        pair.second->setChecked(*selected);
    }

    modIdLabel_->setText(to_q_string(String(
        Star::format("<a href=\"https://steamcommunity.com/sharedfiles/filedetails/?id={}\">{}</a>",
                     fields[6], fields[6]))));
    String previewFile = File::relative_to(*modDirectory_, "_previewimage");
    auto previewExists = File::is_regular_file(previewFile);
    if (!previewExists)
        return std::unexpected(std::move(previewExists.error()));
    if (*previewExists) {
        QImage preview(to_q_string(previewFile), "PNG");
        if (preview.isNull())
            return std::unexpected(StarException("Could not load mod preview image"));
        modPreview_ = std::move(preview);
    } else {
        modPreview_ = {};
    }
    previewImageLabel_->setPixmap(QPixmap::fromImage(modPreview_));
    editorSection_->setEnabled(true);
    return {};
}

void ModUploader::select_preview_() {
    QString image = QFileDialog::getOpenFileName(this, "Select a mod preview image", "",
                                                 "Images (*.png *.jpg)");
    if (image.isEmpty())
        return;

    QImage preview(image);
    if (preview.isNull()) {
        show_error_(StarException("Could not load preview image"));
        return;
    }
    auto saved = save_preview_(preview);
    if (!saved) {
        show_error_(saved.error());
        return;
    }
    modPreview_ = std::move(preview);
    previewImageLabel_->setPixmap(QPixmap::fromImage(modPreview_));
}

void ModUploader::write_metadata_() {
    auto written = write_metadata_impl_();
    if (!written)
        show_error_(written.error());
}

std::expected<void, StarException> ModUploader::write_metadata_impl_() {
    if (!assetSource_)
        return {};

    auto metadata = assetSource_->metadata();
    auto setMetadata = [&metadata](String const& key, String const& value) {
        if (value.empty())
            metadata.remove(key);
        else
            metadata.set(key, value);
    };
    setMetadata("name", to_s_string(nameEditor_->text()));
    setMetadata("friendlyName", to_s_string(titleEditor_->text()));
    setMetadata("author", to_s_string(authorEditor_->text()));
    setMetadata("version", to_s_string(versionEditor_->text()));
    setMetadata("description", to_s_string(descriptionEditor_->toPlainText()));

    StringList tags;
    for (auto const& pair : categorySelectors_) {
        if (pair.second->isChecked())
            tags.push_back(pair.first);
    }
    setMetadata("tags", tags.join("|"));
    return assetSource_->set_metadata(std::move(metadata));
}

std::expected<void, StarException> ModUploader::save_preview_(QImage const& preview) {
    if (!modDirectory_ || !assetSource_)
        return std::unexpected(
            StarException("Select a mod directory before saving a preview image"));

    QByteArray encoded;
    QBuffer buffer(&encoded);
    if (!buffer.open(QIODevice::WriteOnly) || !preview.save(&buffer, "PNG"))
        return std::unexpected(StarException("Could not encode preview image"));
    buffer.close();
    return File::overwrite_file_with_rename(std::span(encoded.constData(),
                                                      static_cast<std::size_t>(encoded.size())),
                                            File::relative_to(*modDirectory_, "_previewimage"));
}

void ModUploader::reset_mod_id_() {
    auto reset = reset_mod_id_impl_();
    if (!reset)
        show_error_(reset.error());
}

std::expected<void, StarException> ModUploader::reset_mod_id_impl_() {
    if (!assetSource_)
        return {};
    auto metadata = assetSource_->metadata();
    metadata.remove("steamContentId");
    auto written = assetSource_->set_metadata(std::move(metadata));
    if (!written)
        return std::unexpected(std::move(written.error()));
    modIdLabel_->setText("");
    return {};
}

void ModUploader::closeEvent(QCloseEvent* event) {
    QMainWindow::closeEvent(event);
    if (event->isAccepted())
        closing_ = true;
}

void ModUploader::upload_to_steam_() {
    if (!modDirectory_ || !assetSource_ || closing_)
        return;

    QProgressDialog progress("Uploading to Steam...", "", 0, 0, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setCancelButton(nullptr);
    progress.setAutoReset(false);
    progress.show();

    auto uploaded = upload_to_steam_impl_(progress);
    if (!uploaded)
        show_error_(uploaded.error());
}

std::expected<void, StarException> ModUploader::upload_to_steam_impl_(QProgressDialog& progress) {
    if (!SteamAPI_SteamUGC() || !SteamAPI_SteamUtils())
        return std::unexpected(StarException(
            "Cannot upload: Steam is unavailable. Make sure Steam is running and online."));
    if (assetSource_->size() == 0)
        return std::unexpected(StarException("Cannot upload, mod has no content"));

    steamItemCreateResult_.reset();
    steamItemSubmitResult_.reset();
    auto metadata = assetSource_->metadata();
    auto modIdField = metadata.value("steamContentId", "").as<String>();
    if (!modIdField)
        return std::unexpected(std::move(modIdField.error()));
    String modIdString = std::move(*modIdField);
    if (modIdString.empty()) {
        auto call =
            SteamAPI_ISteamUGC_CreateItem(SteamAPI_SteamUGC(),
                                          SteamAPI_ISteamUtils_GetAppID(SteamAPI_SteamUtils()),
                                          k_EWorkshopFileTypeCommunity);
        if (call == k_uAPICallInvalid)
            return std::unexpected(
                StarException("Could not create a new Steam UGC item. Make sure Steam is online."));
        SteamCallResult<ModUploader, CreateItemResult_t>
            callResultCreate(steamDispatch_, call, *this, &ModUploader::on_steam_create_item_);

        progress.setLabelText("Creating new Steam UGC Item");
        while (!steamItemCreateResult_ && !closing_) {
            QApplication::processEvents();
            if (!closing_) {
                auto dispatched = steamDispatch_.run_callbacks();
                if (!dispatched)
                    return std::unexpected(std::move(dispatched.error()));
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        if (closing_)
            return {};
        auto const& [result, ioFailure] = *steamItemCreateResult_;
        if (ioFailure)
            return std::unexpected(
                StarException("There was an IO error creating a new Steam UGC item"));
        if (result.m_bUserNeedsToAcceptWorkshopLegalAgreement)
            return std::unexpected(StarException(
                "The current Steam user has not agreed to the workshop legal agreement"));
        if (result.m_eResult == k_EResultInsufficientPrivilege)
            return std::unexpected(
                StarException("Insufficient privileges to create a new Steam UGC item"));
        if (result.m_eResult != k_EResultOK)
            return std::unexpected(
                StarException(Star::format("Error creating new Steam UGC Item ({})",
                                           static_cast<int>(result.m_eResult))));

        modIdString = Star::to_string(static_cast<PublishedFileId_t>(result.m_nPublishedFileId));
        String modUrl =
            Star::format("https://steamcommunity.com/sharedfiles/filedetails/?id={}", modIdString);
        metadata.set("steamContentId", modIdString);
        metadata.set("link", modUrl);
        auto written = assetSource_->set_metadata(std::move(metadata));
        if (!written)
            return std::unexpected(std::move(written.error()));
        modIdLabel_->setText(
            to_q_string(String(Star::format("<a href=\"{}\">{}</a>", modUrl, modIdString))));
    }

    auto modId = lexical_cast<PublishedFileId_t>(modIdString);
    if (!modId)
        return std::unexpected(std::move(modId.error()));
    auto temporary = File::temporary_directory(random_);
    if (!temporary)
        return std::unexpected(std::move(temporary.error()));
    String steamUploadDir = std::move(*temporary);
    auto upload = [&]() -> std::expected<void, StarException> {
        auto progressCallback =
            [&progress](std::size_t i, std::size_t total, String const&,
                        String const& assetPath) -> std::expected<void, StarException> {
            progress.setLabelText(to_q_string(String(Star::format("Packing '{}'", assetPath))));
            progress.setMaximum(static_cast<int>(
                std::min(total, static_cast<std::size_t>(std::numeric_limits<int>::max()))));
            progress.setValue(static_cast<int>(
                std::min(i, static_cast<std::size_t>(std::numeric_limits<int>::max()))));
            QApplication::processEvents();
            return {};
        };
        auto packed = PackedAssetSource::build(*assetSource_,
                                               File::relative_to(steamUploadDir, "contents.pak"),
                                               {}, progressCallback);
        if (!packed)
            return std::unexpected(std::move(packed.error()));
        if (closing_)
            return {};

        UGCUpdateHandle_t updateHandle =
            SteamAPI_ISteamUGC_StartItemUpdate(SteamAPI_SteamUGC(),
                                               SteamAPI_ISteamUtils_GetAppID(SteamAPI_SteamUtils()),
                                               *modId);
        if (updateHandle == k_UGCUpdateHandleInvalid)
            return std::unexpected(StarException("Could not start Steam UGC item update"));
        auto title = to_s_string(titleEditor_->text());
        if (!SteamAPI_ISteamUGC_SetItemTitle(SteamAPI_SteamUGC(), updateHandle,
                                             title.utf8().c_str()))
            return std::unexpected(StarException("Steam rejected the item title"));
        auto description = to_s_string(descriptionEditor_->toPlainText());
        if (!SteamAPI_ISteamUGC_SetItemDescription(SteamAPI_SteamUGC(), updateHandle,
                                                   description.utf8().c_str()))
            return std::unexpected(StarException("Steam rejected the item description"));
        if (!modPreview_.isNull()) {
            auto previewPath = File::relative_to(*modDirectory_, "_previewimage");
            if (!SteamAPI_ISteamUGC_SetItemPreview(SteamAPI_SteamUGC(), updateHandle,
                                                   previewPath.utf8().c_str()))
                return std::unexpected(StarException("Steam rejected the preview image"));
        }
        if (!SteamAPI_ISteamUGC_SetItemContent(SteamAPI_SteamUGC(), updateHandle,
                                               steamUploadDir.utf8().c_str()))
            return std::unexpected(StarException("Steam rejected the packed mod content"));

        StringList tags;
        for (auto const& entry : categorySelectors_) {
            if (entry.second->isChecked())
                tags.push_back(entry.first);
        }
        List<char const*> tagStrings(tags.size(), nullptr);
        for (std::size_t i = 0; i < tags.size(); ++i)
            tagStrings[i] = tags[i].utf8().c_str();
        SteamParamStringArray_t itemTags = {tagStrings.data(),
                                            static_cast<std::int32_t>(tags.size())};
        if (!SteamAPI_ISteamUGC_SetItemTags(SteamAPI_SteamUGC(), updateHandle, &itemTags, false))
            return std::unexpected(StarException("Steam rejected the item tags"));

        auto call = SteamAPI_ISteamUGC_SubmitItemUpdate(SteamAPI_SteamUGC(), updateHandle, nullptr);
        if (call == k_uAPICallInvalid)
            return std::unexpected(StarException(
                "Could not submit changes to the Steam UGC item. Make sure Steam is online."));
        SteamCallResult<ModUploader, SubmitItemUpdateResult_t>
            callResultSubmit(steamDispatch_, call, *this, &ModUploader::on_steam_submit_item_);
        progress.setLabelText("Updating Steam UGC Item");
        while (!steamItemSubmitResult_ && !closing_) {
            uint64 bytesProcessed = 0;
            uint64 bytesTotal = 0;
            SteamAPI_ISteamUGC_GetItemUpdateProgress(SteamAPI_SteamUGC(), updateHandle,
                                                     &bytesProcessed, &bytesTotal);
            auto maximum = static_cast<uint64>(std::numeric_limits<int>::max());
            progress.setMaximum(static_cast<int>(std::min(bytesTotal, maximum)));
            progress.setValue(static_cast<int>(std::min(bytesProcessed, maximum)));
            QApplication::processEvents();
            if (!closing_) {
                auto dispatched = steamDispatch_.run_callbacks();
                if (!dispatched)
                    return std::unexpected(std::move(dispatched.error()));
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        if (closing_)
            return {};
        auto const& [result, ioFailure] = *steamItemSubmitResult_;
        if (ioFailure)
            return std::unexpected(
                StarException("There was an IO error submitting changes to the Steam UGC item"));
        if (result.m_bUserNeedsToAcceptWorkshopLegalAgreement)
            return std::unexpected(StarException(
                "The current Steam user has not agreed to the workshop legal agreement"));
        if (result.m_eResult != k_EResultOK)
            return std::unexpected(
                StarException(Star::format("Error submitting changes to the Steam UGC item ({})",
                                           static_cast<int>(result.m_eResult))));
        return {};
    }();
    auto cleanup = File::remove_all(steamUploadDir);
    if (!cleanup) {
        if (!upload)
            return std::unexpected(StarException(Star::format("{}\nAdditionally failed to remove "
                                                              "upload directory '{}': {}",
                                                              upload.error().what(), steamUploadDir,
                                                              cleanup.error().what()),
                                                 ExceptionDiagnostic(upload.error())));
        return std::unexpected(
            StarException(Star::format("Failed to remove upload directory '{}'", steamUploadDir),
                          ExceptionDiagnostic(cleanup.error())));
    }
    return upload;
}

std::expected<void, StarException> ModUploader::on_steam_create_item_(CreateItemResult_t& result,
                                                                      bool ioFailure) {
    steamItemCreateResult_ = std::make_pair(result, ioFailure);
    return {};
}

std::expected<void, StarException>
ModUploader::on_steam_submit_item_(SubmitItemUpdateResult_t& result, bool ioFailure) {
    steamItemSubmitResult_ = std::make_pair(result, ioFailure);
    return {};
}

}  // namespace Star
