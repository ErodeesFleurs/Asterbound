module;
import std;
import star.format;
import star.json_tool;
import star.string;
import star.json;
import star.list;
import star.formatted_json;
import star.json_path;
import star.logging;
import star.tool_window;

namespace Star {

class JsonEditor {
public:
    JsonEditor(Logger& logger, std::shared_ptr<json_path::Path> const& path, Options const& options,
               List<String> const& files);
    bool draw();
private:
    std::expected<void, StarException> load_file_();
    std::expected<void, StarException> load_value_();
    std::expected<void, StarException> load_image_();
    std::expected<String, StarException> edited_document_() const;

    Logger& logger_;
    std::shared_ptr<json_path::Path> const& path_;
    Options const& options_;
    List<String> const& files_;
    std::size_t fileIndex_ = 0;
    bool loadPending_ = true;
    bool focus_ = false;
    bool editable_ = false;
    bool hasImage_ = false;
    ToolImage image_;
    FormattedJson currentJson_;
    String status_;
    std::string value_;
    std::string preview_;
    std::string warning_;
    std::string error_;
};

}  // namespace Star

export module star.json_editor;

export namespace Star {
using ::Star::JsonEditor;
}  // namespace Star
