module;
#include <QString>

import std;
import star.string;

namespace Star {

inline String to_s_string(QString const& str) {
    auto utf8 = str.toUtf8();
    return String(std::string_view(utf8.constData()));
}

inline QString to_q_string(String const& str) {
    return QString::fromUtf8(str.utf8().data(), str.utf8_size());
}

}  // namespace Star

export module star.string_conversion;

export namespace Star {
using ::Star::to_s_string;
using ::Star::to_q_string;
}  // namespace Star
