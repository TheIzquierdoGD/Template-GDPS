#include <Geode/Geode.hpp> 
#include <Geode/modify/CCHttpClient.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/GameLevelManager.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/utils/web.hpp>
#include <algorithm>
#include <chrono>
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

using namespace geode::prelude;
using namespace cocos2d::extension;

namespace {
    constexpr bool kTokenSystemExperimental = true;
    constexpr std::string_view kBase = "https://template.ps.fhgdps.com";
    static_assert(kBase.starts_with("https://") && kBase.size() > 8 &&
        kBase.substr(8).find_first_of("/?#@ \\") == std::string_view::npos,
        "Use an HTTPS origin without a trailing slash");

    std::string const& tokenURL() {
        static const auto url = std::string(kBase) + "/gdps_token.php";
        return url;
    }
    constexpr auto kBootstrapKey = "a7f39c82e1b604d95f2a8c73b0e619d4c8f527a1e93b064df1c85a729e4d306b";
    using Clock = std::chrono::steady_clock;
    using namespace std::chrono_literals;

    std::string s_token;
    Clock::time_point s_expiry{};
    Clock::time_point s_refresh{};
    Clock::time_point s_retry{};
    bool s_fetching = false;
    bool s_timerStarted = false;
    unsigned int s_attempt = 0;
    int s_authError = 503;
    std::vector<CCHttpRequest*> s_pending;
    thread_local CCHttpRequest* s_replay = nullptr;

    bool isHexToken(std::string const& token) {
        return token.size() == 64 && std::all_of(token.begin(), token.end(), [](char c) {
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        });
    }

    bool hasToken() {
        return !s_token.empty() && Clock::now() < s_expiry;
    }

    bool isTokenHeader(std::string_view header) {
        auto colon = header.find(':');
        if (colon == std::string_view::npos) return false;
        auto name = header.substr(0, colon);
        constexpr std::string_view expected = "x-gdps-token";
        return name.size() == expected.size() && std::equal(name.begin(), name.end(), expected.begin(), [](char a, char b) {
            return std::tolower(static_cast<unsigned char>(a)) == b;
        });
    }

    std::string safePath(std::string_view url) {
        auto scheme = url.find("://");
        auto start = scheme == std::string_view::npos ? 0 : url.find('/', scheme + 3);
        if (start == std::string_view::npos) return "/";
        auto path = url.substr(start);
        return std::string(path.substr(0, path.find_first_of("?#")));
    }

    bool setFormToken(CCHttpRequest* req) {
        if (req->getRequestType() != CCHttpRequest::kHttpPost) return false;
        for (auto const& h : req->getHeaders()) {
            std::string header = h.c_str();
            std::transform(header.begin(), header.end(), header.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            auto colon = header.find(':');
            if (colon == std::string::npos) continue;
            if (string::trim(header.substr(0, colon)) != "content-type") continue;
            auto value = string::trim(header.substr(colon + 1));
            if (!value.starts_with("application/x-www-form-urlencoded")) return false;
        }
        auto size = req->getRequestDataSize();
        if (size < 0) return false;
        std::string body;
        if (size > 0) {
            auto* data = req->getRequestData();
            if (!data) return false;
            body.assign(data, static_cast<size_t>(size));
            if (body.find('\0') != std::string::npos || body.find('=') == std::string::npos) return false;
        }
        constexpr std::string_view field = "__gdps_token";
        std::string clean;
        bool first = true;
        size_t pos = 0;
        while (pos < body.size()) {
            auto end = body.find('&', pos);
            auto part = std::string_view(body).substr(pos, end == std::string::npos ? end : end - pos);
            if (part.substr(0, part.find('=')) != field) {
                if (!first) clean += '&';
                clean += part;
                first = false;
            }
            if (end == std::string::npos) break;
            pos = end + 1;
        }
        if (!hasToken()) {
            if (clean != body) req->setRequestData(clean.c_str(), static_cast<unsigned int>(clean.size()));
            return false;
        }
        if (!clean.empty() && clean.back() != '&') clean += '&';
        clean += field;
        clean += '=';
        clean += s_token;
        req->setRequestData(clean.c_str(), static_cast<unsigned int>(clean.size()));
        return true;
    }

    void setTokenHeader(CCHttpRequest* req) {
        auto old = req->getHeaders();
        auto headers = old;
        headers.clear();
        for (auto const& h : old) {
            if (!isTokenHeader(h.c_str())) headers.push_back(h);
        }
        if (hasToken()) {
            auto header = std::string("X-GDPS-Token: ") + s_token;
            headers.push_back(header.c_str());
        }
        bool form = setFormToken(req);
        if (form) {
            headers.clear();
            bool contentType = false;
            for (auto const& h : old) {
                std::string name = h.c_str();
                name.resize(name.find(':') == std::string::npos ? name.size() : name.find(':'));
                std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) {
                    return static_cast<char>(std::tolower(c));
                });
                auto trimmed = string::trim(name);
                if (trimmed == "content-type") contentType = true;
                if (!isTokenHeader(h.c_str()) && trimmed != "content-length") headers.push_back(h);
            }
            if (!contentType) headers.push_back("Content-Type: application/x-www-form-urlencoded");
            auto header = std::string("X-GDPS-Token: ") + s_token;
            headers.push_back(header.c_str());
        }
        req->setHeaders(headers);
        bool present = false;
        for (auto const& h : req->getHeaders()) {
            if (isTokenHeader(h.c_str())) present = true;
        }
        log::debug("GDPS Auth: ruta={} cabecera_token={} token_POST={} bytes_POST={} token_valido={}",
                  safePath(req->getUrl()), present, form, req->getRequestDataSize(), hasToken());
    }

    void failRequest(CCHttpRequest* req, int code) {
        req->retain();
        Loader::get()->queueInMainThread([req, code] {
            auto* response = new CCHttpResponse(req);
            response->setSucceed(false);
            response->setResponseCode(code);
            response->setErrorBuffer("GDPS Token System: authentication failed");
            auto* target = req->getTarget();
            SEL_HttpResponse selector = req->getSelector();
            if (target && selector) {
                (target->*selector)(CCHttpClient::getInstance(), response);
            }
            response->release();
            req->release();
        });
    }

    bool isProtected(std::string_view url);

    void flushPending() {
        auto pending = std::move(s_pending);
        s_pending.clear();
        if (!pending.empty()) {
            log::debug("GDPS Auth: enviando {} peticiones pendientes; token valido={}", pending.size(), hasToken());
        }
        for (auto* req : pending) {
            if (!hasToken()) {
                failRequest(req, s_authError);
                req->release();
                continue;
            }
            if (!req->getUrl() || !isProtected(req->getUrl())) {
                failRequest(req, 403);
                req->release();
                continue;
            }
            setTokenHeader(req);
            auto* previous = s_replay;
            s_replay = req;
            CCHttpClient::getInstance()->send(req);
            s_replay = previous;
            req->release();
        }
    }

    void requestToken() {
        if (!kTokenSystemExperimental) return;
        if (std::string_view(kBootstrapKey).size() != 64 || kBase.substr(8) == "example.org") {
            static bool warned = false;
            if (!warned) log::warn("GDPS Auth: configura la clave y el dominio antes de usar el mod");
            warned = true;
            s_authError = 503;
            return;
        }
        auto started = Clock::now();
        if (s_fetching || started < s_retry) return;
        s_fetching = true;
        auto attempt = ++s_attempt;
        log::info("GDPS Auth: POST gdps_token.php (intento {}, {})", attempt,
                  hasToken() ? "renovacion" : "token inicial");
        async::spawn(
            web::WebRequest()
                .userAgent("GDPS/2.1.2")
                .header("X-GDPS-Key", kBootstrapKey)
                .header("Content-Type", "application/json")
                .bodyString(fmt::format("{{\"key\":\"{}\"}}", kBootstrapKey))
                .followRedirects(false)
                .timeout(asp::Duration::fromSecs(15))
                .post(tokenURL()),
            [started, attempt](web::WebResponse response) {
                s_fetching = false;
                auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started).count();
                log::info("GDPS Auth: respuesta intento {} HTTP {} ({} ms, {} bytes)",
                          attempt, response.code(), elapsed, response.data().size());
                auto body = response.string();
                if (response.ok() && body) {
                    auto value = string::trim(body.unwrap());
                    if (isHexToken(value) && Clock::now() < started + 840s) {
                        s_token = std::move(value);
                        s_expiry = started + 840s;
                        s_refresh = started + 600s;
                        s_retry = {};
                        s_authError = 503;
                        log::info("GDPS Auth: TOKEN OK; renovacion en 600 s, margen local 60 s");
                        flushPending();
                        return;
                    }
                    log::warn("GDPS Auth: HTTP exitoso pero token invalido ({} caracteres)", value.size());
                } else if (response.code() == 403) {
                    log::warn("GDPS Auth: HTTP 403; clave rechazada o firewall del hosting");
                } else if (response.code() == 404) {
                    log::warn("GDPS Auth: HTTP 404; revisar ruta de gdps_token.php");
                } else if (response.code() == 405) {
                    log::warn("GDPS Auth: HTTP 405; el servidor no acepta POST");
                } else if (response.code() == 429) {
                    log::warn("GDPS Auth: HTTP 429; limite de emision alcanzado");
                } else if (response.code() == 503 || response.code() == 500) {
                    log::warn("GDPS Auth: error PHP/SQL; revisar error_log de cPanel");
                } else if (response.redirected()) {
                    log::warn("GDPS Auth: redireccion HTTP no permitida; revisar URL y SSL");
                } else {
                    log::warn("GDPS Auth: fallo de red o respuesta no esperada (codigo {})", response.code());
                }
                if (body) {
                    auto value = string::trim(body.unwrap());
                    for (auto code : {"ERR_METHOD", "ERR_KEY_MISSING", "ERR_KEY_INVALID", "ERR_DB_CONFIG", "ERR_DB_CONNECT", "ERR_RATE_LIMIT", "ERR_SQL"}) {
                        if (value == code) {
                            log::warn("GDPS Auth: diagnostico PHP {}", code);
                            break;
                        }
                    }
                }
                const int code = response.code();
                s_authError = (code >= 400 && code <= 599) ? code : 503;
                s_retry = Clock::now() + 30s;
                log::warn("GDPS Auth: reintento en 30 s; token anterior valido={}", hasToken());
                flushPending();
            }
        );
    }

    void refreshIfNeeded() {
        if (kTokenSystemExperimental && (!hasToken() || Clock::now() >= s_refresh)) requestToken();
    }

    class TokenTimer : public CCObject {
    public:
        void tick(float) {
            refreshIfNeeded();
        }
    };

    void startTimer() {
        if (!kTokenSystemExperimental || s_timerStarted) return;
        auto* scheduler = CCDirector::get()->getScheduler();
        if (!scheduler) return;
        auto* timer = new TokenTimer();
        scheduler->scheduleSelector(schedule_selector(TokenTimer::tick), timer, 5.f, false);
        timer->release();
        s_timerStarted = true;
        log::info("GDPS Auth: temporizador de renovacion activo (5 s)");
    }

    std::string_view afterHost(std::string_view url, std::string_view host) {
        auto schemeEnd = url.find("://");
        if (schemeEnd == std::string_view::npos) return {};
        auto scheme = url.substr(0, schemeEnd);
        if (scheme != "https" && scheme != "http") return {};
        url.remove_prefix(schemeEnd + 3);
        auto end = url.find_first_of("/?#");
        if (url.substr(0, end) != host || end == std::string_view::npos) return {};
        return url.substr(end);
    }

    std::string databaseTarget(std::string_view url) {
        auto path = afterHost(url, "www.boomlings.com");
        if (path.empty()) path = afterHost(url, "boomlings.com");
        constexpr std::string_view prefix = "/database";
        if (!path.starts_with("/database/")) return {};
        return std::string(kBase) + std::string(path.substr(prefix.size()));
    }

    bool isProtected(std::string_view url) {
        if (!url.starts_with(kBase) || url.size() <= kBase.size() || url[kBase.size()] != '/') return false;
        auto path = url.substr(kBase.size());
        path = path.substr(0, path.find_first_of("?#"));
        return path.ends_with(".php") && path != "/gdps_token.php";
    }
}

class $modify(GDPSTokenMenu, MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;
        if (kTokenSystemExperimental) {
            startTimer();
            refreshIfNeeded();
        }
        return true;
    }
};

class $modify(GDPSHttpClient, CCHttpClient) {
    void send(CCHttpRequest* req) {
        if (!req || !req->getUrl() || req == s_replay) return CCHttpClient::send(req);

        std::string url = req->getUrl();
        auto ngPath = afterHost(url, "www.newgrounds.com");
        if (ngPath.empty()) ngPath = afterHost(url, "newgrounds.com");
        constexpr std::string_view musicPrefix = "/audio/download/";
        if (ngPath.starts_with(musicPrefix)) {
            auto id = ngPath.substr(musicPrefix.size());
            id = id.substr(0, id.find_first_of("?#"));
            if (!id.empty() && std::all_of(id.begin(), id.end(), [](char c) { return c >= '0' && c <= '9'; })) {
                if (kBase.substr(8) == "example.org") {
                    log::warn("GDPS: configura el dominio del servidor");
                    return failRequest(req, 503);
                }
                auto target = std::string(kBase) + "/music/" + std::string(id) + ".mp3";
                req->setUrl(target.c_str());
            }
            return CCHttpClient::send(req);
        }

        if (auto target = databaseTarget(url); !target.empty()) {
            if (kBase.substr(8) == "example.org") return failRequest(req, 503);
            log::debug("GDPS: {} -> {}", safePath(url), safePath(target));
            req->setUrl(target.c_str());
            url = std::move(target);
        }

        if (!kTokenSystemExperimental || !isProtected(url)) return CCHttpClient::send(req);

        refreshIfNeeded();
        if (hasToken()) {
            log::debug("GDPS Auth: peticion PHP con token");
            setTokenHeader(req);
            return CCHttpClient::send(req);
        }

        if (s_fetching && s_pending.size() < 64) {
            req->retain();
            s_pending.push_back(req);
            log::debug("GDPS Auth: en cola {} ({} pendientes)", safePath(url), s_pending.size());
            return;
        }

        log::warn("GDPS Auth: peticion cancelada por falta de token (HTTP {})", s_authError);
        failRequest(req, s_authError);
    }
};

class $modify(GDPSAuthResponse, GameLevelManager) {
    void onProcessHttpRequestCompleted(CCHttpClient* client, CCHttpResponse* response) {
        if (kTokenSystemExperimental && response) {
            auto* req = response->getHttpRequest();
            if (req && req->getUrl() && isProtected(req->getUrl())) {
                auto* data = response->getResponseData();
                auto size = data ? data->size() : 0;
                std::string_view body;
                if (size) body = std::string_view(data->data(), size);
                while (!body.empty() && (body.front() == ' ' || body.front() == '\n' || body.front() == '\r' || body.front() == '\t')) body.remove_prefix(1);
                while (!body.empty() && (body.back() == ' ' || body.back() == '\n' || body.back() == '\r' || body.back() == '\t' || body.back() == '\0')) body.remove_suffix(1);
                auto kind = body.empty() ? "VACIO" : body == "-1" ? "-1" : body == "-2" ? "-2" : body.front() == '<' ? "HTML_O_XML" : "DATOS";
                log::debug("GDPS Auth: RESPUESTA {} HTTP {} bytes={} resultado={}",
                          safePath(req->getUrl()), response->getResponseCode(), size, kind);
            }
        }
        GameLevelManager::onProcessHttpRequestCompleted(client, response);
    }
};

$on_mod(Loaded) {
    log::info("GDPS: servidor de la sesion {}", kBase);
    log::info("Token System (Experimental): {}", kTokenSystemExperimental ? "True" : "False");
}
