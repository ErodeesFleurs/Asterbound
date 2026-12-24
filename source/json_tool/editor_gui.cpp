#include <imgui.h>
#include <imgui_stdlib.h>

import std;
import star.format;
import star.string;
import star.list;
import star.json;

import star.file;
import star.json_tool;
import star.json_editor;
import star.formatted_json;
import star.json_path;
import star.logging;
import star.native_runtime;
import star.tool_window;

using namespace Star;

JsonEditor::JsonEditor(Logger& logger, std::shared_ptr<json_path::Path> const& path,
                       Options const& options, List<String> const& files)
    : logger_(logger),
      path_(path),
      options_(options),
      files_(files) {}

bool JsonEditor::draw() {
    // Replace the texture only after the previous frame has been submitted.
    bool resetScroll = loadPending_;
    if (loadPending_) {
        loadPending_ = false;
        error_.clear();
        warning_.clear();
        preview_.clear();
        value_.clear();
        image_.clear();
        hasImage_ = false;
        editable_ = false;
        auto loaded = load_file_();
        if (!loaded)
            error_ = loaded.error().what();
        focus_ = editable_;
    }

    ImGui::TextUnformatted(status_.utf8().c_str());
    ImGui::TextUnformatted(path_->path().utf8().c_str());
    if (!warning_.empty())
        ImGui::TextWrapped("%s", warning_.c_str());
    if (!error_.empty())
        ImGui::TextWrapped("%s", error_.c_str());

    ImGui::BeginDisabled(fileIndex_ == 0);
    bool back = ImGui::Button("Back");
    ImGui::EndDisabled();
    ImGui::SameLine();
    bool last = fileIndex_ + 1 == files_.size();
    auto label = editable_ ? (last ? "Done" : "Next") : (last ? "Close" : "Skip");
    float buttonWidth = ImGui::CalcTextSize(label).x + 2 * ImGui::GetStyle().FramePadding.x;
    ImGui::SetNextItemWidth(-buttonWidth - ImGui::GetStyle().ItemSpacing.x);
    ImGui::BeginDisabled(!editable_);
    if (focus_) {
        ImGui::SetKeyboardFocusHere();
        focus_ = false;
    }
    // Never carry the input's undo history across files with identical values.
    ImGui::PushID(static_cast<int>(fileIndex_));
    bool enter =
        ImGui::InputText("##value", &value_,
                         ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    bool changed = ImGui::IsItemEdited();
    ImGui::PopID();
    ImGui::EndDisabled();
    ImGui::SameLine();
    bool next = ImGui::Button(label) || enter;

    if (back || (next && !editable_)) {
        if (back)
            --fileIndex_;
        else if (++fileIndex_ == files_.size())
            return false;
        loadPending_ = true;
        return true;
    }

    if (changed || next) {
        error_.clear();
        auto document = edited_document_();
        if (!document) {
            error_ = document.error().what();
        } else {
            if (next) {
                auto saved = File::overwrite_file_with_rename(*document, files_[fileIndex_]);
                if (saved) {
                    if (++fileIndex_ == files_.size())
                        return false;
                    loadPending_ = true;
                    return true;
                }
                error_ = saved.error().what();
            }
            preview_ = document->utf8();
        }
        focus_ = next;
    }

    auto available = ImGui::GetContentRegionAvail();
    float imageWidth = options_.editorImages.empty() ? 0.f : std::min(300.f, available.x / 3);
    float width = available.x - imageWidth - ImGui::GetStyle().ItemSpacing.x;
    if (resetScroll)
        ImGui::SetNextWindowScroll({0.f, 0.f});
    ImGui::InputTextMultiline("##preview", &preview_, {std::max(1.f, width), -1.f},
                              ImGuiInputTextFlags_ReadOnly);
    if (imageWidth > 0) {
        ImGui::SameLine();
        if (hasImage_)
            image_.draw(imageWidth, std::clamp(available.y, 1.f, 600.f));
        else
            ImGui::TextUnformatted("No preview");
    }
    return true;
}

std::expected<String, StarException> JsonEditor::edited_document_() const {
    auto value = options_.editFormat->to_json(value_);
    if (!value)
        return std::unexpected(std::move(value.error()));
    auto updated = add_or_set(false, path_, currentJson_, options_.insertLocation, *value);
    if (!updated)
        return std::unexpected(std::move(updated.error()));
    return repr_with_line_ending(*updated);
}

std::expected<void, StarException> JsonEditor::load_file_() {
    auto const& file = files_[fileIndex_];
    status_ = Star::format("Editing file {}/{} ({}%):    {}", fileIndex_ + 1, files_.size(),
                           (fileIndex_ + 1) * 100 / files_.size(), file);
    auto contents = File::read_file_string(file);
    if (!contents)
        return std::unexpected(std::move(contents.error()));
    auto parsed = FormattedJson::parse(*contents);
    if (!parsed)
        return std::unexpected(std::move(parsed.error()));
    auto repr = parsed->repr();
    if (!repr)
        return std::unexpected(std::move(repr.error()));
    currentJson_ = std::move(*parsed);
    preview_ = repr->utf8();
    auto value = load_value_();
    editable_ = value.has_value();
    auto image = load_image_();
    if (!image) {
        if (!warning_.empty())
            warning_ += '\n';
        warning_ += image.error().what();
    }
    return value;
}

std::expected<void, StarException> JsonEditor::load_value_() {
    auto value = path_->get(currentJson_);
    if (!value) {
        if (!value.error().is<json_path::TraversalException>())
            return std::unexpected(std::move(value.error()));
        value = options_.editFormat->get_default();
        if (!value)
            return std::unexpected(std::move(value.error()));
    }
    auto text = options_.editFormat->from_json(*value);
    if (!text) {
        if (!text.error().is<JsonException>())
            return std::unexpected(std::move(text.error()));
        warning_ = text.error().what();
        auto fallback = options_.editFormat->get_default();
        if (!fallback)
            return std::unexpected(std::move(fallback.error()));
        text = options_.editFormat->from_json(*fallback);
        if (!text)
            return std::unexpected(std::move(text.error()));
    }
    value_ = text->utf8();
    return {};
}

std::expected<void, StarException> JsonEditor::load_image_() {
    for (auto const& imagePath : options_.editorImages) {
        auto value = imagePath->get(currentJson_);
        if (!value) {
            if (value.error().is<json_path::TraversalException>())
                continue;
            return std::unexpected(std::move(value.error()));
        }
        auto image = value->to_json().as<String>();
        if (!image)
            return std::unexpected(std::move(image.error()));
        auto imageFile = image->extract(":");
        if (!imageFile)
            return std::unexpected(std::move(imageFile.error()));
        auto imageName = File::relative_to(File::dir_name(files_[fileIndex_]), *imageFile);
        auto loaded = image_.load(logger_, imageName);
        hasImage_ = loaded.has_value();
        return loaded;
    }
    return {};
}

int main(int argc, char** argv) {
    auto nativeRuntime = NativeRuntime::create(NativeRuntime::StandardStreams::Optional);
    if (!nativeRuntime)
        return report_error(nativeRuntime.error());
    auto parsed = parse_args(argc, argv);
    if (!parsed)
        return report_error(parsed.error());
    if (!*parsed || !std::holds_alternative<EditCommand>((**parsed).command))
        return report_error(JsonException("Usage: json_editor --edit <json-path> <json-file>+"));

    auto const& args = **parsed;
    Logger logger;
    StringList files;
    for (Input const& input : args.inputs) {
        if (std::holds_alternative<FindInput>(input)) {
            auto found = find_files(logger, std::get<FindInput>(input));
            if (!found)
                return report_error(found.error());
            files.append_range(std::move(*found));
        } else {
            files.push_back(std::get<FileInput>(input).filename);
        }
    }
    if (files.empty())
        return 0;
    JsonEditor editor(logger, std::get<EditCommand>(args.command).path, args.options, files);
    return run_tool_window("Json Editor", 1280, 720, [&editor] { return editor.draw(); });
}
