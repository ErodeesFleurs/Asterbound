module;

import std;
import star.format;
import star.list;
import star.string;

namespace Star {

class UserGeneratedContentService {
public:
    enum class UGCState { NoDownload = 0, InProgress = 1, Finished = 2 };

    virtual ~UserGeneratedContentService() = default;

    struct Content {
        String id;
        std::expected<std::optional<String>, StarException> directory;
    };

    // Subscription order; missing installations and lookup errors are per item.
    [[nodiscard]] virtual List<Content> subscribed_content() const = 0;

    // Starts or polls background downloads; failures retain their real diagnostic.
    [[nodiscard]] virtual std::expected<UserGeneratedContentService::UGCState, StarException>
    trigger_content_download() = 0;
};

}  // namespace Star

export module star.user_generated_content_service;

export namespace Star {
using ::Star::UserGeneratedContentService;
}
