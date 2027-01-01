module;
import std;
#include <curl/curl.h>
import star.format;
import star.map;
import star.string;
import star.worker_pool;

module star.http_client;

namespace Star {
namespace {

using CurlUrl = std::unique_ptr<CURLU, decltype([](CURLU* handle) { curl_url_cleanup(handle); })>;
using CurlText = std::unique_ptr<char[], decltype([](char* text) { curl_free(text); })>;

// URL inspection can precede the first worker. Initialize libcurl, including
// Winsock, before either use.
struct CurlRuntime {
    CURLcode status = curl_global_init(CURL_GLOBAL_DEFAULT);
    ~CurlRuntime() {
        if (status == CURLE_OK)
            curl_global_cleanup();
    }
};

std::expected<void, StarException> initialize_curl() {
    static CurlRuntime const runtime;
    if (runtime.status != CURLE_OK)
        return std::unexpected(StarException::format("Could not initialize libcurl (error {})",
                                                     static_cast<int>(runtime.status)));
    return {};
}

constexpr char ascii_lower(char byte) noexcept {
    return byte >= 'A' && byte <= 'Z' ? static_cast<char>(byte + ('a' - 'A')) : byte;
}

constexpr bool ascii_alphanumeric(char byte) noexcept {
    return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
           (byte >= '0' && byte <= '9');
}

// Curl also accepts guessed schemes, nonstandard slash counts and scoped IPv6
// (whose zone is a separate CURLU part, not part of the host trust key).
// Require an unambiguous authority even for direct native submissions.
std::expected<void, StarException> check_url_spelling(std::string_view url) {
    if (std::ranges::any_of(url, [](unsigned char byte) { return byte <= ' ' || byte == 0x7f; }))
        return std::unexpected(
            StarException("HTTP URL contains whitespace or a control character"));
    auto separator = url.find("://");
    auto scheme = url.substr(0, separator);
    if (separator == url.npos ||
        (!std::ranges::equal(scheme, std::string_view("http"), {}, ascii_lower) &&
         !std::ranges::equal(scheme, std::string_view("https"), {}, ascii_lower)))
        return std::unexpected(
            StarException("HTTP URL requires an explicit http:// or https:// scheme"));
    auto rest = url.substr(separator + 3);
    auto authority = rest.substr(0, rest.find_first_of("/?#"));
    if (authority.empty() || authority.find_first_of("@\\%") != authority.npos)
        return std::unexpected(StarException(
            "HTTP URL requires a host without user information, escapes or a zone ID"));
    return {};
}

std::expected<CurlUrl, StarException> read_native_url(String const& url) {
    if (auto valid = check_url_spelling(url.utf8()); !valid)
        return std::unexpected(std::move(valid.error()));
    if (auto initialized = initialize_curl(); !initialized)
        return std::unexpected(std::move(initialized.error()));
    CurlUrl handle(curl_url());
    if (!handle)
        return std::unexpected(StarException("Could not allocate the HTTP URL parser"));
    if (auto code =
            curl_url_set(handle.get(), CURLUPART_URL, url.utf8().c_str(), CURLU_DISALLOW_USER);
        code != CURLUE_OK)
        return std::unexpected(
            StarException::format("Invalid HTTP URL: {}", curl_url_strerror(code)));
    return handle;
}

std::expected<CurlText, StarException> get_url_part(CurlUrl const& url, CURLUPart part,
                                                    unsigned flags) {
    CurlText value;
    if (auto code = curl_url_get(url.get(), part, std::out_ptr(value), flags); code != CURLUE_OK)
        return std::unexpected(
            StarException::format("Invalid HTTP URL: {}", curl_url_strerror(code)));
    return value;
}

std::expected<String, StarException> canonical_host(CurlUrl const& url) {
    auto host = get_url_part(url, CURLUPART_HOST, CURLU_PUNYCODE);
    if (!host)
        return std::unexpected(std::move(host.error()));
    std::string name(host->get());
    // The key is also shown in styled game text. Only DNS/IDNA labels and
    // curl-validated bracketed IP literals may reach that display.
    for (char& byte : name) {
        if (!ascii_alphanumeric(byte) && !std::string_view(".-_[]:").contains(byte))
            return std::unexpected(StarException("Unsafe character in HTTP host name"));
        byte = ascii_lower(byte);
    }
    return String(std::move(name));
}

using CurlHeaders =
    std::unique_ptr<curl_slist, decltype([](curl_slist* list) { curl_slist_free_all(list); })>;

std::expected<CurlHeaders, StarException> make_curl_headers(StringMap<String> const& headers) {
    // A later spelling of the same HTTP field replaces its value, not its name.
    auto less = [](std::string_view a, std::string_view b) {
        return std::ranges::lexicographical_compare(a, b, {}, ascii_lower, ascii_lower);
    };
    std::map<std::string_view, std::string_view, decltype(less)> fields;
    for (auto const& [name, value] : headers)
        fields.insert_or_assign(name.utf8(), value.utf8());

    // Suppress curl's implicit Expect: 100-continue on large bodies. Prepend
    // each field so building the singly linked list takes linear time.
    CurlHeaders list(curl_slist_append(nullptr, "Expect:"));
    if (!list)
        return std::unexpected(StarException("Could not allocate HTTP headers"));
    std::string line;
    for (auto const& [name, value] : std::views::reverse(fields)) {
        line.assign(name);
        if (value.empty())
            line += ';';  // curl's spelling for sending an explicitly empty field.
        else
            line.append(": ").append(value);
        CurlHeaders node{curl_slist_append(nullptr, line.c_str())};
        if (!node)
            return std::unexpected(StarException("Could not allocate HTTP headers"));
        node->next = list.release();
        list = std::move(node);
    }
    return list;
}

std::size_t receive_body(char* bytes, std::size_t, std::size_t count, void* data) {
    auto& body = *static_cast<std::string*>(data);
    // libcurl guarantees the element size is one.
    if (count > body.max_size() - body.size())
        return CURL_WRITEFUNC_ERROR;
    body.append(bytes, count);
    return count;
}

int transfer_progress(void* data, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    return static_cast<std::atomic<bool> const*>(data)->load(std::memory_order_relaxed) ? 1 : 0;
}

std::expected<HttpResponse, StarException> perform_request(HttpRequest const& request,
                                                           std::atomic<bool>& stopped) {
    if (stopped.load(std::memory_order_relaxed))
        return std::unexpected(StarException("HTTP client stopped"));
    auto headers = make_curl_headers(request.headers);
    if (!headers)
        return std::unexpected(std::move(headers.error()));
    std::string body;
    char error[CURL_ERROR_SIZE]{};
    std::unique_ptr<CURL, decltype([](CURL* handle) { curl_easy_cleanup(handle); })> handle(
        curl_easy_init());
    if (!handle)
        return std::unexpected(StarException("Could not allocate HTTP client handle"));
    CURLcode code = CURLE_OK;
    auto set = [&](CURLoption option, auto value) {
        if (code == CURLE_OK)
            code = curl_easy_setopt(handle.get(), option, value);
    };
    set(CURLOPT_ERRORBUFFER, error);
    set(CURLOPT_URL, request.url.utf8().c_str());
    set(CURLOPT_FOLLOWLOCATION, 0L);
    set(CURLOPT_NOSIGNAL, 1L);
    set(CURLOPT_TIMEOUT, static_cast<long>(request.timeout));
    set(CURLOPT_TCP_KEEPALIVE, 1L);
    static auto const userAgent =
        std::format("curl/{}", curl_version_info(CURLVERSION_NOW)->version);
    set(CURLOPT_USERAGENT, userAgent.c_str());
    set(CURLOPT_ACCEPT_ENCODING, "");
    set(CURLOPT_HTTPHEADER, headers->get());
    set(CURLOPT_WRITEFUNCTION, &receive_body);
    set(CURLOPT_WRITEDATA, static_cast<void*>(&body));
    set(CURLOPT_XFERINFOFUNCTION, &transfer_progress);
    set(CURLOPT_XFERINFODATA, static_cast<void*>(&stopped));
    set(CURLOPT_NOPROGRESS, 0L);
    switch (request.method) {
        case HttpMethod::Get:
            break;
        case HttpMethod::Delete:
            set(CURLOPT_CUSTOMREQUEST, "DELETE");
            break;
        case HttpMethod::Post:
        case HttpMethod::Put:
        case HttpMethod::Patch:
            set(CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(request.body.utf8().size()));
            set(CURLOPT_POSTFIELDS, request.body.utf8().c_str());
            if (request.method != HttpMethod::Post)
                set(CURLOPT_CUSTOMREQUEST, request.method == HttpMethod::Put ? "PUT" : "PATCH");
            break;
        default:
            return std::unexpected(StarException("Unsupported HTTP method"));
    }
    if (code == CURLE_OK)
        code = curl_easy_perform(handle.get());
    long status = 0;
    if (code == CURLE_OK)
        code = curl_easy_getinfo(handle.get(), CURLINFO_RESPONSE_CODE, &status);
    if (code != CURLE_OK)
        return std::unexpected(
            StarException::format("HTTP error: {}", *error ? error : curl_easy_strerror(code)));
    return HttpResponse{static_cast<int>(status), String(std::move(body))};
}

}  // namespace

std::expected<HttpMethod, StarException> parse_http_method(String const& method) {
    if (method == "GET")
        return HttpMethod::Get;
    if (method == "POST")
        return HttpMethod::Post;
    if (method == "PUT")
        return HttpMethod::Put;
    if (method == "DELETE")
        return HttpMethod::Delete;
    if (method == "PATCH")
        return HttpMethod::Patch;
    return std::unexpected(StarException::format("Unsupported HTTP method: {}", method.utf8()));
}

std::expected<HttpUrl, StarException> parse_http_url(String const& url) {
    auto handle = read_native_url(url);
    if (!handle)
        return std::unexpected(std::move(handle.error()));
    auto host = canonical_host(*handle);
    if (!host)
        return std::unexpected(std::move(host.error()));
    // Use the same canonical host spelling in the approved URL and in the key.
    if (auto code = curl_url_set(handle->get(), CURLUPART_HOST, host->utf8().c_str(), 0);
        code != CURLUE_OK)
        return std::unexpected(
            StarException::format("Invalid HTTP host: {}", curl_url_strerror(code)));
    auto target = get_url_part(*handle, CURLUPART_URL, CURLU_GET_EMPTY);
    if (!target)
        return std::unexpected(std::move(target.error()));
    return HttpUrl{String(std::string_view(target->get())), std::move(*host)};
}

std::expected<String, StarException> normalize_http_host(String const& host) {
    std::string_view name = host.utf8();
    if (name.find_first_of("/?#") != name.npos ||
        (name.contains(':') && !(name.starts_with('[') && name.ends_with(']'))))
        return std::unexpected(StarException("HTTP trust requires a bare host without a port"));
    auto handle = read_native_url("http://" + host);
    if (!handle)
        return std::unexpected(std::move(handle.error()));
    return canonical_host(*handle);
}

std::expected<void, StarException> validate_http_timeout(int timeout) {
    if (timeout < 0 || timeout > std::numeric_limits<int>::max() / 1000)
        return std::unexpected(
            StarException("HTTP error: Request timeout is outside the supported range"));
    return {};
}

std::expected<void, StarException> validate_http_headers(StringMap<String> const& headers) {
    for (auto const& [name, value] : headers) {
        if (name.empty() || !std::ranges::all_of(name.utf8(), [](char byte) {
                return ascii_alphanumeric(byte) ||
                       std::string_view("!#$%&'*+-.^_`|~").contains(byte);
            }))
            return std::unexpected(StarException("Invalid HTTP header name"));
        if (std::ranges::equal(name.utf8(), std::string_view("host"), {}, ascii_lower))
            return std::unexpected(StarException("Cannot override the HTTP Host header"));
        // HTTP field values permit horizontal tabs, but never line breaks or
        // embedded NULs that could change the field seen by libcurl.
        if (std::ranges::any_of(value.utf8(), [](unsigned char byte) {
                return (byte < ' ' && byte != '\t') || byte == 0x7f;
            }))
            return std::unexpected(StarException("Invalid control character in HTTP header value"));
    }
    return {};
}

HttpClient::~HttpClient() {
    stopped_.store(true, std::memory_order_relaxed);
    // WorkerPool's destructor joins before stopped_ is destroyed.
}

std::expected<void, StarException> HttpClient::stop() {
    // Only submitters and other stoppers need this lock, never a progress callback.
    std::lock_guard lock(mutex_);
    stopped_.store(true, std::memory_order_relaxed);
    if (pool_) {
        if (auto joined = pool_->stop(); !joined)
            return joined;
        pool_.reset();
    }
    return {};
}

std::expected<WorkerPoolPromise<HttpResponse>, StarException>
HttpClient::request(HttpRequest request) {
    if (auto valid = validate_http_timeout(request.timeout); !valid)
        return std::unexpected(std::move(valid.error()));
    if (auto valid = check_url_spelling(request.url.utf8()); !valid)
        return std::unexpected(std::move(valid.error()));
    if (auto valid = validate_http_headers(request.headers); !valid)
        return std::unexpected(std::move(valid.error()));
    std::lock_guard lock(mutex_);
    if (stopped_.load(std::memory_order_relaxed))
        return std::unexpected(StarException("HTTP client stopped"));
    if (!pool_) {
        if (auto initialized = initialize_curl(); !initialized)
            return std::unexpected(std::move(initialized.error()));
        pool_.emplace("HttpClient");
        if (auto started = pool_->start(4); !started) {
            pool_.reset();
            return std::unexpected(std::move(started.error()));
        }
    }
    return pool_->add_producer<HttpResponse>([request = std::move(request), &stopped = stopped_]() {
        return perform_request(request, stopped);
    });
}

}  // namespace Star
