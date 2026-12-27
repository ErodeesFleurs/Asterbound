import std;
import star.text_formatter;
import star.string;
import star.format;
import star.string_view;
import star.vector;
import star.color;

import star.unicode;
namespace Star {

Color const Color::PALETTE_RED = Color::rgba(255, 73, 66, 255);
Color const Color::PALETTE_ORANGE = Color::rgba(255, 180, 47, 255);
Color const Color::PALETTE_YELLOW = Color::rgba(255, 239, 30, 255);
Color const Color::PALETTE_GREEN = Color::rgba(79, 230, 70, 255);
Color const Color::PALETTE_BLUE = Color::rgba(38, 96, 255, 255);
Color const Color::PALETTE_INDIGO = Color::rgba(75, 0, 130, 255);
Color const Color::PALETTE_VIOLET = Color::rgba(160, 119, 255, 255);
Color const Color::PALETTE_BLACK = Color::rgba(0, 0, 0, 255);
Color const Color::PALETTE_WHITE = Color::rgba(255, 255, 255, 255);
Color const Color::PALETTE_MAGENTA = Color::rgba(221, 92, 249, 255);
Color const Color::PALETTE_DARK_MAGENTA = Color::rgba(142, 33, 144, 255);
Color const Color::PALETTE_CYAN = Color::rgba(0, 220, 233, 255);
Color const Color::PALETTE_DARK_CYAN = Color::rgba(0, 137, 165, 255);
Color const Color::PALETTE_CORNFLOWER_BLUE = Color::rgba(100, 149, 237, 255);
Color const Color::PALETTE_GRAY = Color::rgba(160, 160, 160, 255);
Color const Color::PALETTE_LIGHT_GRAY = Color::rgba(192, 192, 192, 255);
Color const Color::PALETTE_DARK_GRAY = Color::rgba(128, 128, 128, 255);
Color const Color::PALETTE_DARK_GREEN = Color::rgba(0, 128, 0, 255);
Color const Color::PALETTE_PINK = Color::rgba(255, 162, 187, 255);
Color const Color::PALETTE_CLEAR = Color::rgba(0, 0, 0, 0);

namespace {
constexpr std::array<std::pair<std::string_view, std::reference_wrapper<Color const>>, 20>
    NAMED_PALETTE{{{"red", std::cref(Color::PALETTE_RED)},
                   {"orange", std::cref(Color::PALETTE_ORANGE)},
                   {"yellow", std::cref(Color::PALETTE_YELLOW)},
                   {"green", std::cref(Color::PALETTE_GREEN)},
                   {"blue", std::cref(Color::PALETTE_BLUE)},
                   {"indigo", std::cref(Color::PALETTE_INDIGO)},
                   {"violet", std::cref(Color::PALETTE_VIOLET)},
                   {"black", std::cref(Color::PALETTE_BLACK)},
                   {"white", std::cref(Color::PALETTE_WHITE)},
                   {"magenta", std::cref(Color::PALETTE_MAGENTA)},
                   {"darkmagenta", std::cref(Color::PALETTE_DARK_MAGENTA)},
                   {"cyan", std::cref(Color::PALETTE_CYAN)},
                   {"darkcyan", std::cref(Color::PALETTE_DARK_CYAN)},
                   {"cornflowerblue", std::cref(Color::PALETTE_CORNFLOWER_BLUE)},
                   {"gray", std::cref(Color::PALETTE_GRAY)},
                   {"lightgray", std::cref(Color::PALETTE_LIGHT_GRAY)},
                   {"darkgray", std::cref(Color::PALETTE_DARK_GRAY)},
                   {"darkgreen", std::cref(Color::PALETTE_DARK_GREEN)},
                   {"pink", std::cref(Color::PALETTE_PINK)},
                   {"clear", std::cref(Color::PALETTE_CLEAR)}}};

std::uint8_t rounded_byte(double value) {
    return static_cast<std::uint8_t>(std::round(value));
}

// Measure hue in sixth-turns multiplied by chroma. In byte space this keeps
// the original hue exact, without dividing by chroma only to multiply it later.
double hue_numerator(Vec3D const& rgb, double maximum, double chroma) {
    if (maximum == rgb[0])
        return rgb[1] - rgb[2];
    if (maximum == rgb[1])
        return 2 * chroma + rgb[2] - rgb[0];
    return 4 * chroma + rgb[0] - rgb[1];
}

double shifted_hue_numerator(double hue, double chroma, double turns) {
    if (turns <= -1.0 || turns >= 1.0)
        turns = std::fmod(turns, 1.0);
    double period = 6 * chroma;
    // Wrap the initial red sector before adding a possibly negative shift.
    if (hue < 0)
        hue += period;
    hue += turns * period;
    if (hue < 0)
        return hue + period;
    if (hue >= period)
        return hue - period;
    return hue;
}

Vec3D rgb_from_hue_numerator(double hue, double minimum, double maximum, double chroma) {
    if (hue < 3 * chroma) {
        if (hue < chroma)
            return {maximum, minimum + hue, minimum};
        if (hue < 2 * chroma)
            return {maximum - (hue - chroma), maximum, minimum};
        return {minimum, maximum, minimum + (hue - 2 * chroma)};
    }
    if (hue < 4 * chroma)
        return {minimum, maximum - (hue - 3 * chroma), maximum};
    if (hue < 5 * chroma)
        return {minimum + (hue - 4 * chroma), minimum, maximum};
    return {maximum, minimum, maximum - (hue - 5 * chroma)};
}

Vec3D shifted_rgb(Vec3D const& rgb, float turns) {
    auto [minimum, maximum] = std::minmax({rgb[0], rgb[1], rgb[2]});
    auto chroma = maximum - minimum;
    if (chroma == 0.0)
        return rgb;
    double hue = shifted_hue_numerator(hue_numerator(rgb, maximum, chroma), chroma, turns);
    return rgb_from_hue_numerator(hue, minimum, maximum, chroma);
}
}  // namespace

Color Color::rgb_f(const Vec3F& c) {
    return rgba_f(c[0], c[1], c[2], 1.0f);
}

Color Color::rgba_f(const Vec4F& c) {
    return rgba_f(c[0], c[1], c[2], c[3]);
}

Color Color::rgb_f(float r, float g, float b) {
    return rgba_f(r, g, b, 1.0f);
}

Color Color::rgba_f(float r, float g, float b, float a) {
    Color c;
    c.data_[0] = std::clamp(r, 0.0f, 1.0f);
    c.data_[1] = std::clamp(g, 0.0f, 1.0f);
    c.data_[2] = std::clamp(b, 0.0f, 1.0f);
    c.data_[3] = std::clamp(a, 0.0f, 1.0f);
    return c;
}

Color Color::rgb(std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    return rgba(r, g, b, 255);
}

Color Color::rgba(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
    Color c;
    c.data_[0] = color_detail::normalized_byte(r);
    c.data_[1] = color_detail::normalized_byte(g);
    c.data_[2] = color_detail::normalized_byte(b);
    c.data_[3] = color_detail::normalized_byte(a);
    return c;
}

Color Color::from_argb32(std::uint32_t v) {
    return rgba(static_cast<std::uint8_t>((v >> 16) & 0xff),
                static_cast<std::uint8_t>((v >> 8) & 0xff), static_cast<std::uint8_t>(v & 0xff),
                static_cast<std::uint8_t>((v >> 24) & 0xff));
}

Color Color::temperature(float temp) {
    // Magic numbers ahoy!
    Color c;
    c.set_alpha(255);

    double scaledTemperature = std::clamp<double>(temp, 1000, 40000) / 100.0;

    double r, g, b;
    if (scaledTemperature <= 66) {
        r = 255;
        g = std::clamp<double>(99.4708025861 * std::log(scaledTemperature) - 161.1195681661, 0,
                               255);
        if (scaledTemperature <= 19) {
            b = 0;
        } else {
            b = std::clamp<double>(138.5177312231 * std::log(scaledTemperature - 10) -
                                       305.0447927307,
                                   0, 255);
        }
    } else {
        r = std::clamp<double>(329.698727446 * std::pow(scaledTemperature - 60, -0.1332047592), 0,
                               255);
        g = std::clamp<double>(288.1221695283 * std::pow(scaledTemperature - 60, -0.0755148492), 0,
                               255);
        b = 255;
    }

    c.set_red_f(static_cast<float>(r / 255.0));
    c.set_green_f(static_cast<float>(g / 255.0));
    c.set_blue_f(static_cast<float>(b / 255.0));

    return c;
}

Color Color::rgb(Vec3B const& c) {
    return rgb(c[0], c[1], c[2]);
}

Color Color::rgba(Vec4B const& c) {
    return rgba(c[0], c[1], c[2], c[3]);
}

Color Color::hsv(float h, float s, float v) {
    return hsva(h, s, v, 1.0f);
}

Color Color::hsva(float h, float s, float v, float a) {
    double hue = std::clamp(h, 0.0f, 1.0f);
    double maximum = std::clamp(v, 0.0f, 1.0f);
    double chroma = maximum * std::clamp(s, 0.0f, 1.0f);
    if (chroma == 0.0)
        return rgba_f(v, v, v, a);
    if (hue == 1.0)
        hue = 0.0;
    auto rgb = rgb_from_hue_numerator(hue * (6.0 * chroma), maximum - chroma, maximum, chroma);
    return rgba_f(Vec4F(Vec3F(rgb), a));
}

Color Color::hsv(Vec3F const& c) {
    return Color::hsv(c[0], c[1], c[2]);
}

Color Color::hsva(Vec4F const& c) {
    return Color::hsva(c[0], c[1], c[2], c[3]);
}

Color Color::gray_f(float g) {
    return Color::rgb_f(g, g, g);
}

Color Color::gray(std::uint8_t g) {
    return Color::rgb(g, g, g);
}

Color::Color() = default;

std::expected<Color, StarException> Color::create(StringView name) {
    auto bytes = name.utf8();
    if (bytes.starts_with('#'))
        return from_hex(bytes.substr(1));
    // Validate the full extent before lookup, including unknown names and NULs.
    if (auto validated = for_each_codepoint(bytes, [](Utf32Type, std::size_t, std::size_t) {});
        !validated)
        return std::unexpected(std::move(validated.error()));
    for (auto const& [key, color] : NAMED_PALETTE) {
        if (bytes.size() != key.size())
            continue;
        bool matches = true;
        for (std::size_t i = 0; i != key.size(); ++i) {
            auto c = bytes[i];
            if (c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
            if (c != key[i]) {
                matches = false;
                break;
            }
        }
        if (matches)
            return color.get();
    }
    return std::unexpected(ColorException(Star::format("Named color {} not found", name), false));
}

float Color::red_f() const {
    return data_[0];
}

float Color::green_f() const {
    return data_[1];
}

float Color::blue_f() const {
    return data_[2];
}

float Color::alpha_f() const {
    return data_[3];
}

bool Color::is_clear() const {
    return data_[3] == 0;
}

std::uint8_t Color::red() const {
    return rounded_byte(double(data_[0]) * 255.0);
}

std::uint8_t Color::green() const {
    return rounded_byte(double(data_[1]) * 255.0);
}

std::uint8_t Color::blue() const {
    return rounded_byte(double(data_[2]) * 255.0);
}

std::uint8_t Color::alpha() const {
    return color_detail::truncated_byte(data_[3]);
}

void Color::set_red_f(float r) {
    data_[0] = std::clamp(r, 0.0f, 1.0f);
}

void Color::set_green_f(float g) {
    data_[1] = std::clamp(g, 0.0f, 1.0f);
}

void Color::set_blue_f(float b) {
    data_[2] = std::clamp(b, 0.0f, 1.0f);
}

void Color::set_alpha_f(float a) {
    data_[3] = std::clamp(a, 0.0f, 1.0f);
}

void Color::set_red(std::uint8_t r) {
    data_[0] = color_detail::normalized_byte(r);
}

void Color::set_green(std::uint8_t g) {
    data_[1] = color_detail::normalized_byte(g);
}

void Color::set_blue(std::uint8_t b) {
    data_[2] = color_detail::normalized_byte(b);
}

void Color::set_alpha(std::uint8_t a) {
    data_[3] = color_detail::normalized_byte(a);
}

std::uint32_t Color::to_argb32() const {
    return (std::uint32_t(alpha()) << 24) | (std::uint32_t(red()) << 16) |
           (std::uint32_t(green()) << 8) | std::uint32_t(blue());
}

std::expected<Color, StarException> Color::from_hex(StringView s) {
    auto bytes = parse_rgba_hex(s);
    if (!bytes)
        return std::unexpected(std::move(bytes.error()));
    return Color::rgba(*bytes);
}

Vec4B Color::to_rgba() const {
    return Vec4B(red(), green(), blue(), alpha());
}

Vec3B Color::to_rgb() const {
    return Vec3B(red(), green(), blue());
}

Vec4F Color::to_rgba_f() const {
    return Vec4F(red_f(), green_f(), blue_f(), alpha_f());
}

Vec3F Color::to_rgb_f() const {
    return Vec3F(red_f(), green_f(), blue_f());
}

Vec4F const& Color::rgba_channels() const& {
    return data_;
}

Vec4F Color::to_hsva() const {
    Vec3D rgb(to_rgb_f());
    auto [minimum, maximum] = std::minmax({rgb[0], rgb[1], rgb[2]});
    double chroma = maximum - minimum;
    if (chroma == 0.0)
        return Vec4F(0.0f, 0.0f, static_cast<float>(maximum), alpha_f());
    auto hue = static_cast<float>(
        shifted_hue_numerator(hue_numerator(rgb, maximum, chroma), chroma, 0.0) / (6 * chroma));
    return Vec4F(hue < 1.0f ? hue : 0.0f, static_cast<float>(chroma / maximum),
                 static_cast<float>(maximum), alpha_f());
}

float Color::hue() const {
    return to_hsva()[0];
}

float Color::saturation() const {
    auto [minimum, maximum] = std::minmax({data_[0], data_[1], data_[2]});
    return maximum == 0 ? 0.0f : static_cast<float>((double(maximum) - minimum) / maximum);
}

float Color::value() const {
    return std::max(std::max(data_[0], data_[1]), data_[2]);
}

void Color::set_hue(float h) {
    auto [minimum, maximum] = std::minmax({data_[0], data_[1], data_[2]});
    double hue = std::clamp(h, 0.0f, 1.0f);
    double chroma = double(maximum) - minimum;
    if (chroma != 0.0) {
        auto rgb =
            rgb_from_hue_numerator(hue == 1.0 ? 0.0 : hue * (6 * chroma), minimum, maximum, chroma);
        *this = rgba_f(Vec4F(Vec3F(rgb), alpha_f()));
    }
}

void Color::set_saturation(float s) {
    auto [minimum, maximum] = std::minmax({data_[0], data_[1], data_[2]});
    double chroma = double(maximum) - minimum;
    double target = double(maximum) * std::clamp(s, 0.0f, 1.0f);
    if (chroma == 0.0) {
        float low = static_cast<float>(maximum - target);
        data_[1] = data_[2] = low;
    } else {
        for (unsigned channel = 0; channel != 3; ++channel)
            data_[channel] = static_cast<float>(
                std::clamp(maximum - (double(maximum) - data_[channel]) * target / chroma, 0.0,
                           double(maximum)));
    }
}

void Color::set_value(float v) {
    float maximum = value();
    v = std::clamp(v, 0.0f, 1.0f);
    for (unsigned channel = 0; channel != 3; ++channel)
        data_[channel] =
            maximum == 0 ? v : static_cast<float>((double(data_[channel]) / maximum) * v);
}

void Color::hue_shift(float h) {
    *this = rgba_f(Vec4F(Vec3F(shifted_rgb(Vec3D(to_rgb_f()), h)), alpha_f()));
}

void Color::fade(float value) {
    data_ *= (1.0f - value);
    data_.clamp(0.0f, 1.0f);
}

bool Color::operator==(const Color& c) const {
    return data_ == c.data_;
}

bool Color::operator!=(const Color& c) const {
    return data_ != c.data_;
}

void write_text(TextBuffer& buffer, Color const& c) {
    append_text(buffer, c.to_rgba_f());
}

float Color::srgb_to_linear(float in) {
    return static_cast<float>(color_detail::srgb_to_linear(in));
}

float Color::linear_to_srgb(float in) {
    return static_cast<float>(color_detail::linear_to_srgb(in));
}

String Color::to_hex() const {
    constexpr std::string_view DIGITS = "0123456789abcdef";
    auto rgba = to_rgba();
    auto count = rgba[3] == 255 ? std::size_t(3) : std::size_t(4);
    std::array<char, 8> output{};
    for (std::size_t i = 0; i != count; ++i) {
        output[2 * i] = DIGITS[rgba[i] >> 4];
        output[2 * i + 1] = DIGITS[rgba[i] & 0xf];
    }
    return String(std::string_view(output.data(), count * 2));
}

void Color::convert_to_linear() {
    set_red_f(srgb_to_linear(red_f()));
    set_green_f(srgb_to_linear(green_f()));
    set_blue_f(srgb_to_linear(blue_f()));
}

void Color::convert_to_srgb() {
    set_red_f(linear_to_srgb(red_f()));
    set_green_f(linear_to_srgb(green_f()));
    set_blue_f(linear_to_srgb(blue_f()));
}

Color Color::to_linear() const {
    Color c = *this;
    c.convert_to_linear();
    return c;
}

Color Color::to_srgb() const {
    Color c = *this;
    c.convert_to_srgb();
    return c;
}

Color Color::mix(Color const& c, float amount) const {
    double t = std::clamp(amount, 0.0f, 1.0f);
    Color result;
    for (unsigned channel = 0; channel != 4; ++channel)
        result.data_[channel] =
            static_cast<float>(std::lerp(double(data_[channel]), double(c.data_[channel]), t));
    return result;
}

Color Color::multiply(float amount) const {
    return Color::rgba_f(data_ * amount);
}

Color Color::operator+(Color const& c) const {
    return Color::rgba_f(data_ + c.to_rgba_f());
}

Color Color::operator*(Color const& c) const {
    return Color::rgba_f(data_.piecewise_multiply(c.to_rgba_f()));
}

Color& Color::operator+=(Color const& c) {
    return *this = *this + c;
}

Color& Color::operator*=(Color const& c) {
    return *this = *this * c;
}

Vec4B Color::hue_shift_rgba(Vec4B color, float hue) {
    if (hue == 0.0f)
        return color;
    auto rgb = shifted_rgb(Vec3D(color.vec3()), hue);
    return Vec4B(rounded_byte(rgb[0]), rounded_byte(rgb[1]), rounded_byte(rgb[2]), color[3]);
}

std::expected<Vec4B, StarException> Color::parse_rgba_hex(StringView s) {
    auto bytes = s.utf8();
    auto size = bytes.size();
    if (size != 3 && size != 4 && size != 6 && size != 8)
        return std::unexpected(ColorException(Star::format("Improper size {} for hex string '{}' "
                                                           "in Color::parse_rgba_hex",
                                                           size, s),
                                              false));

    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        if (c >= 'A' && c <= 'F')
            return c - 'A' + 10;
        return -1;
    };
    Vec4B result(0, 0, 0, 255);
    bool shortForm = size <= 4;
    auto count = shortForm ? size : size / 2;
    for (std::size_t i = 0; i != count; ++i) {
        int high = nibble(bytes[shortForm ? i : 2 * i]);
        int low = shortForm ? high : nibble(bytes[2 * i + 1]);
        if (high < 0 || low < 0)
            return std::unexpected(
                ColorException(Star::format("Invalid hex digit in color '{}'", s), false));
        result[i] = static_cast<std::uint8_t>((high << 4) | low);
    }
    return result;
}

}  // namespace Star
