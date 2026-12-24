module;
#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_stdlib.h>
#include <turbojpeg.h>
#include "steam/steam_api.h"
#include "steam/steam_api_flat.h"

module star.mod_uploader;

import std;
import star.format;
import star.output_proxy;
import star.string;
import star.list;
import star.json;
import star.steam_dispatch;
import star.io_device;
import star.map;
import star.asset_source;
import star.directory_asset_source;
import star.file;
import star.lexical_cast;
import star.packed_asset_source;
import star.logging;
import star.random;
import star.tool_window;
import star.byte_array;
import star.buffer;
import star.vector;
import star.image;

namespace Star {
namespace {
using Result = std::expected<void, StarException>;
constexpr std::array CATEGORIES{"Armor and Clothes",
                                "Character Improvements",
                                "Cheats and God Items",
                                "Crafting and Building",
                                "Dungeons",
                                "Food and Farming",
                                "Furniture and Objects",
                                "In-Game Tools",
                                "Mechanics",
                                "Miscellaneous",
                                "Musical Instruments and Songs",
                                "NPCs and Creatures",
                                "Planets and Environments",
                                "Quests",
                                "Ships",
                                "Species",
                                "User Interface",
                                "Vehicles and Mounts",
                                "Weapons"};
constexpr std::array KEYS{"name", "friendlyName", "author", "version", "description"};
constexpr std::array LABELS{"Name", "Title", "Author", "Version", "Description"};

String workshop_url(String const& id) {
    return Star::format("https://steamcommunity.com/sharedfiles/filedetails/?id={}", id);
}

std::expected<Image, StarException> decode_preview(Logger& logger, String const& path) {
    auto file = File::open(path, IOMode::Read);
    if (!file)
        return std::unexpected(std::move(file.error()));
    auto image = Image::read_png(logger, **file);
    if (image)
        return image;
    auto bytes = File::read_file(path);
    if (!bytes)
        return std::unexpected(std::move(bytes.error()));
    std::unique_ptr<void, decltype(&tj3Destroy)> decoder(tj3Init(TJINIT_DECOMPRESS), tj3Destroy);
    auto handle = decoder.get();
    auto data = reinterpret_cast<unsigned char const*>(bytes->span().data());
    if (!handle || tj3Set(handle, TJPARAM_STOPONWARNING, 1) ||
        tj3Set(handle, TJPARAM_SCANLIMIT, 100) || tj3Set(handle, TJPARAM_MAXPIXELS, 64000000) ||
        tj3Set(handle, TJPARAM_MAXMEMORY, 64) || tj3Set(handle, TJPARAM_BOTTOMUP, 1) ||
        tj3DecompressHeader(handle, data, bytes->size()))
        return std::unexpected(StarException("Could not decode preview as PNG or JPEG"));
    Vec2U size(static_cast<unsigned>(tj3Get(handle, TJPARAM_JPEGWIDTH)),
               static_cast<unsigned>(tj3Get(handle, TJPARAM_JPEGHEIGHT)));
    auto decoded = Image::for_overwrite(size, PixelFormat::RGB24);
    if (tj3Decompress8(handle, data, bytes->size(), decoded.span().data(), 0, TJPF_RGB))
        return std::unexpected(StarException("Could not decode JPEG preview"));
    return decoded;
}

// SDL may deliver the selection on another thread, even after the window closes.
using Selection = std::promise<std::expected<std::string, StarException>>;
void SDLCALL selected(void* context, char const* const* files, int) {
    std::unique_ptr<Selection> reply(static_cast<Selection*>(context));
    if (!files)
        reply->set_value(std::unexpected(StarException(SDL_GetError())));
    else
        reply->set_value(std::string(*files ? *files : ""));
}

class ModUploader {
public:
    ModUploader(Logger& logger, RandomService& random, bool offline, std::string_view directory)
        : logger_(logger),
          random_(random),
          offline_(offline),
          directoryInput_(directory),
          loadPending_(!directory.empty()) {}

    std::expected<int, StarException> run() {
        if (!offline_) {
            if (auto result = dispatch_.initialize(); !result)
                return std::unexpected(std::move(result.error()));
        }
        int status = run_tool_window("Steam Mod Uploader", 1120, 800, [this] {
            draw_();
            return true;
        });
        if (packing_.joinable()) {
            packing_.request_stop();
            packing_.join();
        }
        if (auto cleaned = cleanup_(); !cleaned)
            return std::unexpected(std::move(cleaned.error()));
        if (dirty_) {
            if (auto saved = save_(); !saved)
                return std::unexpected(std::move(saved.error()));
        }
        return status;
    }
private:
    void report_(Result result) {
        if (!result) {
            error_ =
                Star::format("{}", output_exception(ExceptionDiagnostic(result.error()), true));
            showError_ = true;
        }
    }

    void browse_(bool preview) {
        auto reply = std::make_unique<Selection>();
        selection_ = reply->get_future();
        selectingPreview_ = preview;
        if (preview) {
            static constexpr SDL_DialogFileFilter filters[] = {{"Images", "png;jpg;jpeg"}};
            SDL_ShowOpenFileDialog(selected, reply.release(), nullptr, filters, 1, nullptr, false);
        } else {
            SDL_ShowOpenFolderDialog(selected, reply.release(), nullptr, nullptr, false);
        }
    }

    Result load_() {
        source_.reset();
        preview_.clear();
        hasPreview_ = false;
        fields_ = {};
        checked_ = {};
        id_ = String{};
        previewInput_.clear();
        auto directory = File::full_path(String(directoryInput_));
        if (!directory)
            return std::unexpected(std::move(directory.error()));
        auto source = DirectoryAssetSource::create(logger_, *directory);
        if (!source)
            return std::unexpected(std::move(source.error()));
        auto const& metadata = (*source)->metadata();
        for (std::size_t i = 0; i < KEYS.size(); ++i) {
            auto field = metadata.value(std::string_view(KEYS[i]), "").as<String>();
            if (!field)
                return std::unexpected(
                    StarException(Star::format("Invalid mod metadata field '{}'", KEYS[i]),
                                  ExceptionDiagnostic(field.error())));
            fields_[i] = field->utf8();
        }
        auto tags = metadata.value("tags", "").as<String>();
        if (!tags)
            return std::unexpected(std::move(tags.error()));
        auto list = tags->split('|');
        if (!list)
            return std::unexpected(std::move(list.error()));
        for (std::size_t i = 0; i < CATEGORIES.size(); ++i) {
            auto found = list->contains(String(std::string_view(CATEGORIES[i])));
            if (!found)
                return std::unexpected(std::move(found.error()));
            checked_[i] = *found;
        }
        auto id = metadata.value("steamContentId", "").as<String>();
        if (!id)
            return std::unexpected(std::move(id.error()));
        id_ = std::move(*id);
        previewPath_ = File::relative_to(*directory, "_previewimage");
        auto exists = File::is_regular_file(previewPath_);
        if (!exists)
            return std::unexpected(std::move(exists.error()));
        if (*exists) {
            if (auto loaded = preview_.load(logger_, previewPath_); !loaded)
                return loaded;
            hasPreview_ = true;
        }
        directoryInput_ = directory->utf8();
        directory_ = std::move(*directory);
        source_ = std::move(*source);
        return {};
    }

    Result save_preview_() {
        auto image = decode_preview(logger_, String(previewInput_));
        if (!image)
            return std::unexpected(std::move(image.error()));
        Buffer encoded;
        if (auto result = image->write_png(logger_, encoded); !result)
            return std::unexpected(std::move(result.error()));
        if (auto result = File::overwrite_file_with_rename(encoded.span(), previewPath_); !result)
            return result;
        hasPreview_ = false;
        auto loaded = preview_.load(logger_, previewPath_);
        hasPreview_ = loaded.has_value();
        return loaded;
    }

    Result save_() {
        auto metadata = source_->metadata();
        auto set = [&](String const& key, String const& value) {
            if (value.empty())
                metadata.remove(key);
            else
                metadata.set(key, value);
        };
        for (std::size_t i = 0; i < KEYS.size(); ++i)
            set(String(std::string_view(KEYS[i])), String(fields_[i]));
        StringList tags;
        for (std::size_t i = 0; i < CATEGORIES.size(); ++i)
            if (checked_[i])
                tags.emplace_back(std::string_view(CATEGORIES[i]));
        set("tags", tags.join("|"));
        auto result = source_->set_metadata(std::move(metadata));
        dirty_ = !result;
        return result;
    }

    Result reset_id_() {
        auto metadata = source_->metadata();
        metadata.remove("steamContentId");
        auto saved = source_->set_metadata(std::move(metadata));
        if (saved)
            id_ = String{};
        return saved;
    }

    Result upload_() {
        if (offline_ || !SteamAPI_SteamUGC() || !SteamAPI_SteamUtils())
            return std::unexpected(StarException(
                "Cannot upload: Steam is unavailable. Make sure Steam is running and online."));
        if (source_->size() == 0)
            return std::unexpected(StarException("Cannot upload, mod has no content"));
        if (!id_.empty())
            return pack_();
        auto call =
            SteamAPI_ISteamUGC_CreateItem(SteamAPI_SteamUGC(),
                                          SteamAPI_ISteamUtils_GetAppID(SteamAPI_SteamUtils()),
                                          k_EWorkshopFileTypeCommunity);
        if (call == k_uAPICallInvalid)
            return std::unexpected(
                StarException("Could not create a new Steam UGC item. Make sure Steam is online."));
        creating_.emplace(dispatch_, call, *this, &ModUploader::created_);
        return {};
    }

    Result created_(CreateItemResult_t& result, bool ioFailure) {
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
        auto id = Star::to_string(static_cast<PublishedFileId_t>(result.m_nPublishedFileId));
        auto metadata = source_->metadata();
        metadata.set("steamContentId", id);
        metadata.set("link", workshop_url(id));
        if (auto written = source_->set_metadata(std::move(metadata)); !written)
            return written;
        id_ = std::move(id);
        return pack_();
    }

    Result pack_() {
        auto id = lexical_cast<PublishedFileId_t>(id_);
        if (!id)
            return std::unexpected(std::move(id.error()));
        publishedId_ = *id;
        auto temporary = File::temporary_directory(random_);
        if (!temporary)
            return std::unexpected(std::move(temporary.error()));
        uploadDir_ = std::move(*temporary);
        progress_ = 0;
        packing_ = std::jthread([this](std::stop_token stop) {
            auto progress = [&](std::size_t i, std::size_t total, String const&,
                                String const& path) -> Result {
                if (stop.stop_requested())
                    return std::unexpected(StarException("Packing cancelled"));
                std::lock_guard lock(mutex_);
                asset_ = path;
                progress_ = total ? static_cast<float>(i) / total : 0;
                return {};
            };
            auto packed =
                PackedAssetSource::build(*source_, File::relative_to(uploadDir_, "contents.pak"),
                                         {}, progress);
            if (!packed)
                packed_ = std::unexpected(std::move(packed.error()));
            finished_ = true;
        });
        return {};
    }

    Result submit_() {
        auto ugc = SteamAPI_SteamUGC();
        update_ =
            SteamAPI_ISteamUGC_StartItemUpdate(ugc,
                                               SteamAPI_ISteamUtils_GetAppID(SteamAPI_SteamUtils()),
                                               publishedId_);
        if (update_ == k_UGCUpdateHandleInvalid)
            return std::unexpected(StarException("Could not start Steam UGC item update"));
        if (!SteamAPI_ISteamUGC_SetItemTitle(ugc, update_, fields_[1].c_str()))
            return std::unexpected(StarException("Steam rejected the item title"));
        if (!SteamAPI_ISteamUGC_SetItemDescription(ugc, update_, fields_[4].c_str()))
            return std::unexpected(StarException("Steam rejected the item description"));
        if (hasPreview_ &&
            !SteamAPI_ISteamUGC_SetItemPreview(ugc, update_, previewPath_.utf8().c_str()))
            return std::unexpected(StarException("Steam rejected the preview image"));
        if (!SteamAPI_ISteamUGC_SetItemContent(ugc, update_, uploadDir_.utf8().c_str()))
            return std::unexpected(StarException("Steam rejected the packed mod content"));
        std::array<char const*, CATEGORIES.size()> tags{};
        std::int32_t count = 0;
        for (std::size_t i = 0; i < CATEGORIES.size(); ++i)
            if (checked_[i])
                tags[count++] = CATEGORIES[i];
        SteamParamStringArray_t itemTags{tags.data(), count};
        if (!SteamAPI_ISteamUGC_SetItemTags(ugc, update_, &itemTags, false))
            return std::unexpected(StarException("Steam rejected the item tags"));
        auto call = SteamAPI_ISteamUGC_SubmitItemUpdate(ugc, update_, nullptr);
        if (call == k_uAPICallInvalid)
            return std::unexpected(StarException(
                "Could not submit changes to the Steam UGC item. Make sure Steam is online."));
        submitting_.emplace(dispatch_, call, *this, &ModUploader::on_submitted_);
        return {};
    }

    Result on_submitted_(SubmitItemUpdateResult_t& result, bool ioFailure) {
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
        submitted_ = true;
        return {};
    }

    Result cleanup_() {
        creating_.reset();
        submitting_.reset();
        if (uploadDir_.empty())
            return {};
        auto removed = File::remove_all(uploadDir_);
        if (!removed)
            return std::unexpected(
                StarException(Star::format("Failed to remove upload directory '{}'", uploadDir_),
                              ExceptionDiagnostic(removed.error())));
        uploadDir_ = String{};
        return {};
    }

    Result pump_() {
        if (packing_.joinable()) {
            if (!finished_) {
                std::lock_guard lock(mutex_);
                ImGui::Text("Packing '%s'", asset_.utf8().c_str());
                ImGui::ProgressBar(progress_);
                return {};
            }
            packing_.join();
            finished_ = false;
            asset_ = String{};
            if (!packed_)
                return std::exchange(packed_, Result{});
            return submit_();
        }
        if (creating_) {
            ImGui::TextUnformatted("Creating new Steam UGC item...");
        } else {
            uint64 processed = 0, total = 0;
            SteamAPI_ISteamUGC_GetItemUpdateProgress(SteamAPI_SteamUGC(), update_, &processed,
                                                     &total);
            ImGui::TextUnformatted("Updating Steam UGC item...");
            ImGui::ProgressBar(total ? static_cast<float>(processed) / total : 0);
        }
        auto dispatched = dispatch_.run_callbacks();
        if (packing_.joinable())
            creating_.reset();
        return dispatched;
    }

    void draw_() {
        if (offline_)
            ImGui::TextUnformatted("Offline - local editing only. Steam publishing is disabled.");
        if (creating_ || packing_.joinable() || submitting_) {
            auto result = pump_();
            if (!result || submitted_) {
                if (packing_.joinable()) {
                    packing_.request_stop();
                    packing_.join();
                    finished_ = false;
                    packed_ = Result{};
                }
                auto cleaned = cleanup_();
                if (!result && !cleaned)
                    report_(std::unexpected(StarException(
                        Star::format("{}\n{}", result.error().what(), cleaned.error().what()))));
                else
                    report_(result ? std::move(cleaned) : std::move(result));
                if (submitted_ && result && cleaned)
                    ImGui::OpenPopup("Upload complete");
                submitted_ = false;
            }
        }
        if (selection_.valid() &&
            selection_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            auto path = selection_.get();
            if (!path)
                report_(std::unexpected(std::move(path.error())));
            else if (!path->empty()) {
                if (selectingPreview_) {
                    previewInput_ = std::move(*path);
                    report_(save_preview_());
                } else {
                    directoryInput_ = std::move(*path);
                    loadPending_ = true;
                }
            }
        }
        if (loadPending_) {
            loadPending_ = false;
            report_(load_());
        }
        ImGui::BeginDisabled(selection_.valid() || creating_ || submitting_ || packing_.joinable());
        bool browse = ImGui::Button("Select Mod Directory");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-ImGui::CalcTextSize("Load/Reload").x -
                                2 * ImGui::GetStyle().FramePadding.x -
                                ImGui::GetStyle().ItemSpacing.x);
        bool load =
            ImGui::InputText("##directory", &directoryInput_, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        load |= ImGui::Button("Load/Reload");
        bool save = false, upload = false, reset = false;
        ImGui::BeginDisabled(!source_);
        if (ImGui::BeginTable("editor", 2, ImGuiTableFlags_BordersInnerV)) {
            ImGui::TableSetupColumn("Mod", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Categories", ImGuiTableColumnFlags_WidthFixed, 350);
            ImGui::TableNextColumn();
            if (source_)
                ImGui::TextWrapped("Editing: %s", directory_.utf8().c_str());
            for (std::size_t i = 0; i < KEYS.size(); ++i) {
                ImGui::SetNextItemWidth(-120);
                if (i == 4)
                    dirty_ |= ImGui::InputTextMultiline(LABELS[i], &fields_[i], ImVec2(-120, 115));
                else
                    dirty_ |= ImGui::InputText(LABELS[i], &fields_[i]);
                save |= ImGui::IsItemDeactivatedAfterEdit();
            }
            save |= ImGui::Button("Save metadata");
            ImGui::SameLine();
            ImGui::TextUnformatted(dirty_ ? "Unsaved changes" : "Auto-save on focus loss");
            ImGui::Separator();
            if (ImGui::Button("Select Preview"))
                browse_(true);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(-90);
            bool apply =
                ImGui::InputText("##preview", &previewInput_, ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine();
            if ((ImGui::Button("Apply") || apply) && !previewInput_.empty())
                report_(save_preview_());
            if (hasPreview_)
                preview_.draw(ImGui::GetContentRegionAvail().x, 170);
            else
                ImGui::TextDisabled("No preview. Choose a PNG or JPEG image.");
            ImGui::TextUnformatted("Mod ID:");
            ImGui::SameLine();
            if (id_.empty())
                ImGui::TextDisabled("Not set");
            else if (ImGui::Button(id_.utf8().c_str()) &&
                     !SDL_OpenURL(workshop_url(id_).utf8().c_str()))
                report_(std::unexpected(StarException(SDL_GetError())));
            ImGui::SameLine();
            reset = ImGui::Button("Reset Steam Mod Information");
            ImGui::TableNextColumn();
            ImGui::TextUnformatted("Categories");
            if (ImGui::BeginChild("categories", {0, 570})) {
                for (std::size_t i = 0; i < CATEGORIES.size(); ++i) {
                    if (ImGui::Checkbox(CATEGORIES[i], &checked_[i]))
                        dirty_ = save = true;
                }
            }
            ImGui::EndChild();
            ImGui::EndTable();
        }
        ImGui::TextUnformatted("By submitting this item, you agree to the");
        ImGui::SameLine();
        if (ImGui::Button("Workshop terms of service") &&
            !SDL_OpenURL("https://steamcommunity.com/sharedfiles/workshoplegalagreement"))
            report_(std::unexpected(StarException(SDL_GetError())));
        ImGui::BeginDisabled(offline_);
        upload = ImGui::Button("Upload to Steam!", ImVec2(-1, 0));
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        if (dirty_ && (save || load || browse || reset || upload))
            report_(save_());
        if (!dirty_) {
            if (browse)
                browse_(false);
            if (load && !directoryInput_.empty()) {
                ImGui::TextUnformatted("Loading mod directory...");
                loadPending_ = true;
            }
            if (reset && !id_.empty())
                ImGui::OpenPopup("Reset Steam Mod Information?");
            if (upload)
                report_(upload_());
        }
        if (ImGui::BeginPopupModal("Reset Steam Mod Information?", nullptr,
                                   ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted(
                "Remove the local Steam item ID? The next upload will create a new item.");
            bool confirm = ImGui::Button("Reset");
            ImGui::SameLine();
            if (ImGui::Button("Cancel") || confirm)
                ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            if (confirm)
                report_(reset_id_());
        }
        if (std::exchange(showError_, false))
            ImGui::OpenPopup("Error");
        if (ImGui::BeginPopupModal("Error", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::PushTextWrapPos(550);
            ImGui::TextUnformatted(error_.utf8().c_str());
            ImGui::PopTextWrapPos();
            if (ImGui::Button("OK"))
                ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if (ImGui::BeginPopupModal("Upload complete", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted("Steam accepted the item update.");
            if (ImGui::Button("OK"))
                ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }

    Logger& logger_;
    RandomService& random_;
    bool offline_;
    std::string directoryInput_, previewInput_;
    bool loadPending_;
    std::future<std::expected<std::string, StarException>> selection_;
    bool selectingPreview_ = false;
    std::shared_ptr<DirectoryAssetSource> source_;
    String directory_, previewPath_, id_, error_;
    ToolImage preview_;
    bool hasPreview_ = false, dirty_ = false, showError_ = false;
    std::array<std::string, KEYS.size()> fields_;
    std::array<bool, CATEGORIES.size()> checked_{};
    SteamDispatch dispatch_;
    std::optional<SteamCallResult<ModUploader, CreateItemResult_t>> creating_;
    std::optional<SteamCallResult<ModUploader, SubmitItemUpdateResult_t>> submitting_;
    bool submitted_ = false;
    PublishedFileId_t publishedId_{};
    UGCUpdateHandle_t update_{};
    String uploadDir_, asset_;
    std::mutex mutex_;
    float progress_ = 0;
    Result packed_;
    std::atomic<bool> finished_ = false;
    std::jthread packing_;
};
}  // namespace

std::expected<int, StarException> run_mod_uploader(Logger& logger, RandomService& random,
                                                   bool offline, std::string_view directory) {
    if (!offline && !SteamAPI_Init())
        return std::unexpected(
            StarException("Could not initialize Steam API. Use --offline for local editing."));
    struct SteamShutdown {
        bool active;
        ~SteamShutdown() {
            if (active)
                SteamAPI_Shutdown();
        }
    } shutdown{!offline};
    return ModUploader(logger, random, offline, directory).run();
}
}  // namespace Star
