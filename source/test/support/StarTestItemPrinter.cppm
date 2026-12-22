module;
import star.item_descriptor;
import star.text_formatter;
import std;

namespace Star {
// NOLINTNEXTLINE(readability-identifier-naming): GoogleTest discovers the ItemDescriptor printer by ADL under this exact name.
inline void PrintTo(ItemDescriptor const& descriptor, std::ostream* stream) {
    TextBuffer output;
    auto printed = write_text(output, descriptor);
    if (!printed)
        *stream << "<ItemDescriptor rendering failed: " << printed.error().what() << ">";
    else
        *stream << output.view();
}

}  // namespace Star

export module star.test_item_printer;
export namespace Star {
using ::Star::PrintTo;
}  // namespace Star
