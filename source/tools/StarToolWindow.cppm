module;
struct ImTextureData;
import std;
import star.format;
import star.logging;
import star.string;

export module star.tool_window;

export namespace Star {

// Draw runs inside a borderless ImGui panel. Returning false closes the window.
[[nodiscard]] int run_tool_window(char const* title, int width, int height,
                                  std::function<bool()> const& draw);

class ToolImage {
public:
    ToolImage() = default;
    ToolImage(ToolImage const&) = delete;
    ToolImage& operator=(ToolImage const&) = delete;
    void clear() {
        texture_.reset();
    }
    [[nodiscard]] std::expected<void, StarException> load(Logger& logger, String const& filename);
    void draw(float maxWidth, float maxHeight) const;
private:
    std::shared_ptr<ImTextureData> texture_;
};

}  // namespace Star
