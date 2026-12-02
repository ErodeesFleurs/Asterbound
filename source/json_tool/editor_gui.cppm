module;
#include <QErrorMessage>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPushButton>
#include <QScrollBar>
#include <QTextEdit>
#include <QTextDocument>

import star.json_tool;
import std;
import star.string;
import star.list;
import star.formatted_json;
import star.json_path;
import star.logging;
import star.format;

namespace Star {

class JsonEditor : public QMainWindow {
public:
    explicit JsonEditor(std::shared_ptr<json_path::Path> const& path, Options const& options,
                        List<String> const& files);
private:
    void next_();
    void back_();
    void update_preview_(QString const& valueStr);

    // Returns false if the change can't be made or the edit is invalid Json
    bool save_changes_();

    void display_current_file_();
    void update_value_editor_();
    void update_image_preview_();

    std::unique_ptr<QLabel> statusLabel_;
    std::unique_ptr<QLabel> pathLabel_;
    std::unique_ptr<QLabel> imageLabel_;
    std::unique_ptr<QTextDocument> jsonDocument_;
    std::unique_ptr<QTextEdit> jsonPreview_;
    std::unique_ptr<QLineEdit> valueEditor_;
    std::unique_ptr<QErrorMessage> errorDialog_;
    std::unique_ptr<QPushButton> backButton_;
    std::unique_ptr<QPushButton> nextButton_;

    std::shared_ptr<json_path::Path> path_;
    std::shared_ptr<JsonInputFormat> editFormat_;
    Options options_;
    List<String> files_;
    std::size_t fileIndex_;
    FormattedJson currentJson_;
};

[[nodiscard]] std::expected<int, StarException> edit(Logger& logger, int argc, char* argv[],
                                                     std::shared_ptr<json_path::Path> const& path,
                                                     Options const& options,
                                                     List<Input> const& inputs);

}  // namespace Star

export module star.json_editor;

export namespace Star {
using ::Star::JsonEditor;
using ::Star::edit;
}  // namespace Star
