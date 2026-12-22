#include <QApplication>
#include <QErrorMessage>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPushButton>
#include <QScrollBar>
#include <QTextEdit>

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

using namespace Star;

int const IMAGE_PREVIEW_WIDTH = 300;
int const IMAGE_PREVIEW_HEIGHT = 600;

JsonEditor::JsonEditor(std::shared_ptr<::Star::json_path::Path> const& path, Options const& options,
                       List<String> const& files)
    : QMainWindow(),
      path_(path),
      editFormat_(options.editFormat),
      options_(options),
      files_(files),
      fileIndex_(0) {
    auto& background = *new QWidget(this);
    background.setObjectName("background");
    setCentralWidget(&background);
    setWindowTitle("Json Editor");
    resize(1280, 720);

    auto& layout = *new QGridLayout(&background);

    QFont font("Monospace");
    font.setStyleHint(QFont::StyleHint::Monospace);

    jsonDocument_ = std::make_unique<QTextDocument>("Hello world");
    jsonDocument_->setDefaultFont(font);

    statusLabel_ = std::make_unique<QLabel>(&background);
    layout.addWidget(statusLabel_.get(), 0, 0, 1, 5);

    jsonPreview_ = std::make_unique<QTextEdit>(this);
    jsonPreview_->setReadOnly(true);
    jsonPreview_->setDocument(jsonDocument_.get());
    layout.addWidget(jsonPreview_.get(), 1, 0, 1, 5);

    backButton_ = std::make_unique<QPushButton>(&background);
    backButton_->setText("« Back");
    layout.addWidget(backButton_.get(), 2, 0);
    connect(backButton_.get(), &QPushButton::pressed, this, &JsonEditor::back_);

    pathLabel_ = std::make_unique<QLabel>(&background);
    layout.addWidget(pathLabel_.get(), 2, 1);

    imageLabel_ = std::make_unique<QLabel>(&background);
    imageLabel_->setMaximumSize(IMAGE_PREVIEW_WIDTH, IMAGE_PREVIEW_HEIGHT);
    imageLabel_->setMinimumSize(IMAGE_PREVIEW_WIDTH, IMAGE_PREVIEW_HEIGHT);
    imageLabel_->setAlignment(Qt::AlignCenter);
    if (!options_.editorImages.empty())
        layout.addWidget(imageLabel_.get(), 1, 5);

    valueEditor_ = std::make_unique<QLineEdit>(&background);
    valueEditor_->setFont(font);
    layout.addWidget(valueEditor_.get(), 2, 2);
    connect(valueEditor_.get(), &QLineEdit::returnPressed, this, &JsonEditor::next_);
    connect(valueEditor_.get(), &QLineEdit::textChanged, this, &JsonEditor::update_preview_);

    nextButton_ = std::make_unique<QPushButton>(&background);
    nextButton_->setText("Next »");
    nextButton_->setDefault(true);
    layout.addWidget(nextButton_.get(), 2, 3);
    connect(nextButton_.get(), &QPushButton::pressed, this, &JsonEditor::next_);

    errorDialog_ = std::make_unique<QErrorMessage>(this);
    errorDialog_->setModal(true);

    display_current_file_();
}

void JsonEditor::next_() {
    if (!valueEditor_->isEnabled() || save_changes_()) {
        ++fileIndex_;
        if (fileIndex_ >= files_.size()) {
            close();
            return;
        }

        display_current_file_();
    }
}

void JsonEditor::back_() {
    if (fileIndex_ == 0)
        return;

    --fileIndex_;
    display_current_file_();
}

void JsonEditor::update_preview_(QString const& valueStr) {
    if (!valueEditor_->isEnabled())
        return;
    auto value = editFormat_->to_json(valueStr.toStdString());
    if (!value) {
        if (!value.error().is<JsonException>() && !value.error().is<JsonParsingException>())
            errorDialog_->showMessage(QString::fromStdString(value.error().what()));
        return;
    }
    auto preview = add_or_set(false, path_, currentJson_, options_.insertLocation, *value);
    if (!preview) {
        if (!preview.error().is<JsonException>() && !preview.error().is<JsonParsingException>())
            errorDialog_->showMessage(QString::fromStdString(preview.error().what()));
        return;
    }
    auto repr = preview->repr();
    if (!repr) {
        errorDialog_->showMessage(QString::fromStdString(repr.error().what()));
        return;
    }
    jsonDocument_->setPlainText(repr->utf8().c_str());
}

bool JsonEditor::save_changes_() {
    auto value = editFormat_->to_json(valueEditor_->text().toStdString());
    if (!value) {
        errorDialog_->showMessage(QString::fromStdString(value.error().what()));
        return false;
    }
    auto updated = add_or_set(false, path_, currentJson_, options_.insertLocation, *value);
    if (!updated) {
        errorDialog_->showMessage(QString::fromStdString(updated.error().what()));
        return false;
    }
    auto repr = repr_with_line_ending(*updated);
    if (!repr) {
        errorDialog_->showMessage(QString::fromStdString(repr.error().what()));
        return false;
    }
    auto saved = File::overwrite_file_with_rename(*repr, files_[fileIndex_]);
    if (!saved) {
        errorDialog_->showMessage(QString::fromStdString(saved.error().what()));
        return false;
    }
    currentJson_ = std::move(*updated);
    return true;
}

void JsonEditor::display_current_file_() {
    String const& file = files_[fileIndex_];

    std::size_t progress = (fileIndex_ + 1) * 100 / files_.size();
    String status = Star::format("Editing file {}/{} ({}%):    {}", fileIndex_ + 1, files_.size(),
                                 progress, file);
    statusLabel_->setText(status.utf8().c_str());

    backButton_->setEnabled(fileIndex_ != 0);
    nextButton_->setText(fileIndex_ == files_.size() - 1 ? "Done" : "Next »");

    auto const& documentPath = path_->path();
    pathLabel_->setText(documentPath.utf8().c_str());

    imageLabel_->setText("No preview");
    jsonDocument_->setPlainText("");
    valueEditor_->setEnabled(false);
    valueEditor_->setText("");

    auto load = [&]() -> std::expected<void, StarException> {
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
        jsonDocument_->setPlainText(repr->utf8().c_str());
        update_value_editor_();
        update_image_preview_();
        return {};
    };
    auto loaded = load();
    if (!loaded)
        errorDialog_->showMessage(QString::fromStdString(loaded.error().what()));

    jsonPreview_->moveCursor(QTextCursor::Start);

    valueEditor_->selectAll();
    valueEditor_->setFocus(Qt::FocusReason::OtherFocusReason);
}

void JsonEditor::update_value_editor_() {
    auto value = path_->get(currentJson_);
    if (!value) {
        if (!value.error().is<json_path::TraversalException>()) {
            errorDialog_->showMessage(QString::fromStdString(value.error().what()));
            return;
        }
        value = editFormat_->get_default();
        if (!value) {
            errorDialog_->showMessage(QString::fromStdString(value.error().what()));
            return;
        }
    }
    auto text = editFormat_->from_json(*value);
    if (!text) {
        errorDialog_->showMessage(QString::fromStdString(text.error().what()));
        if (!text.error().is<JsonException>())
            return;
        auto fallback = editFormat_->get_default();
        if (!fallback) {
            errorDialog_->showMessage(QString::fromStdString(fallback.error().what()));
            return;
        }
        text = editFormat_->from_json(*fallback);
        if (!text) {
            errorDialog_->showMessage(QString::fromStdString(text.error().what()));
            return;
        }
    }
    valueEditor_->setText(text->utf8().c_str());
    valueEditor_->setEnabled(true);
}

void JsonEditor::update_image_preview_() {
    String const& file = files_[fileIndex_];
    for (auto const& imagePath : options_.editorImages) {
        auto value = imagePath->get(currentJson_);
        if (!value) {
            if (value.error().is<json_path::TraversalException>())
                continue;
            errorDialog_->showMessage(QString::fromStdString(value.error().what()));
            return;
        }
        auto image = value->to_json().as<String>();
        if (!image) {
            errorDialog_->showMessage(QString::fromStdString(image.error().what()));
            return;
        }
        auto imageFile = image->extract(":");
        if (!imageFile) {
            errorDialog_->showMessage(QString::fromStdString(imageFile.error().what()));
            return;
        }
        String imageName = File::relative_to(File::dir_name(file), *imageFile);
        QPixmap pixmap = QPixmap(imageName.utf8().c_str()).scaledToWidth(IMAGE_PREVIEW_WIDTH);
        if (pixmap.height() > IMAGE_PREVIEW_HEIGHT)
            pixmap = pixmap.scaledToHeight(IMAGE_PREVIEW_HEIGHT);
        imageLabel_->setPixmap(pixmap);
        break;
    }
}

std::expected<int, StarException> Star::edit(Logger& logger, int argc, char* argv[],
                                             std::shared_ptr<::Star::json_path::Path> const& path,
                                             Options const& options, List<Input> const& inputs) {
    QApplication app(argc, argv);
    StringList files;
    for (Input const& input : inputs) {
        if (std::holds_alternative<FindInput>(input)) {
            auto found = find_files(logger, std::get<FindInput>(input));
            if (!found)
                return std::unexpected(std::move(found.error()));
            files.append_range(std::move(*found));
        } else {
            files.push_back(std::get<FileInput>(input).filename);
        }
    }
    if (files.empty())
        return 0;
    JsonEditor editor(path, options, files);
    editor.show();
    return app.exec();
}
