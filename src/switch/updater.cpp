#include "newpipe/updater.hpp"

#include "newpipe/i18n.hpp"
#include "newpipe/log.hpp"
#include <curl/curl.h>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <memory>
#include <utility>

namespace newpipe {
namespace {
std::string app_path;
std::atomic<bool> busy{false};

const char* localized(const char* en, const char* ko) {
    return brls::Application::getLocale() == brls::LOCALE_Ko ? ko : en;
}

void message(const std::string& text) {
    auto* dialog = new brls::Dialog(text);
    dialog->addButton(tr("hints/ok"), [] {});
    dialog->open();
}

// UI owns the cancellation token. All asynchronous UI callbacks check it
// before touching a view, including during the dialog's dismissal animation.
class Progress : public brls::Dialog {
public:
    std::shared_ptr<int> lifetime = std::make_shared<int>(0);
    brls::Label* label = new brls::Label();

    explicit Progress(brls::Box* box) : brls::Dialog(box) {
        box->setPadding(44, 16, 44, 16);
        box->setAlignItems(brls::AlignItems::CENTER);
        box->addView(label);
        addButton(localized("Cancel", "취소"), [] {});
    }
    void willDisappear(bool reset) override {
        if (reset) lifetime.reset();
        brls::Dialog::willDisappear(reset);
    }
};

struct Transfer {
    std::weak_ptr<int> alive;
    brls::Label* label;
    std::string body;
    std::ofstream file;
    size_t limit = 0, count = 0, percent = 0;

    explicit Transfer(Progress* dialog) : alive(dialog->lifetime), label(dialog->label) {}

    static int cancel(void* data, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
        return static_cast<Transfer*>(data)->alive.expired() ? 1 : 0;
    }

    static size_t write(char* data, size_t size, size_t n, void* opaque) {
        auto& t = *static_cast<Transfer*>(opaque);
        size_t bytes = size * n;
        if (t.alive.expired() || bytes > t.limit - t.count) return 0;
        t.count += bytes;
        if (!t.file.is_open()) {
            t.body.append(data, bytes);
        } else {
            if (!t.file.write(data, bytes)) return 0;
            const size_t pct = t.count * 100 / t.limit;
            if (pct != t.percent) {
                t.percent = pct;
                brls::sync([alive = t.alive, label = t.label, pct] {
                    if (alive.expired()) return;
                    label->setText(pct == 100 ? localized("Verifying…", "검증 중…")
                        : localized("Downloading ", "다운로드 중 ") + std::to_string(pct) + "%");
                });
            }
        }
        return bytes;
    }

    bool get(const std::string& url, size_t max_bytes) {
        if (alive.expired()) return false;
        body.clear();
        limit = max_bytes;
        count = 0;
        auto* curl = curl_easy_init();
        if (!curl) return false;
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "Switch-NewPipe/" APP_VERSION);
        // Mozilla root certificates bundled with the NRO. No insecure fallback.
        curl_easy_setopt(curl, CURLOPT_CAINFO, "romfs:/updater-ca.crt");
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
#if LIBCURL_VERSION_NUM >= 0x075500
        curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
        curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, CURLPROTO_HTTPS);
#endif
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 4L);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, file.is_open() ? 300L : 20L);
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &Transfer::write);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, this);
        curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, &Transfer::cancel);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, this);
        auto result = curl_easy_perform(curl);
        long status = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
        curl_easy_cleanup(curl);
        if (result == CURLE_OK && status == 200) return true;
        logf("updater: curl=%d http=%ld", int(result), status);
        return false;
    }

    bool download(const update::Release& release) {
        const auto base = "https://github.com/mirusu400/switch-newpipe/releases/download/" + release.tag + "/";
        if (!get(base + "SHA256SUMS.txt", 4096)) return false;
        const auto sums = body;
        const auto staged = app_path + ".download";
        file.open(staged, std::ios::binary | std::ios::trunc);
        if (!file) return false;
        const bool ok = get(base + "switch_newpipe.nro", release.size);
        file.close();
        return ok && file && !alive.expired() && update::verify(staged, release, sums);
    }
};

void run(bool beta, std::optional<update::Release> selected = {}) {
    if (busy.exchange(true)) {
        brls::Application::notify(localized("Please retry shortly.", "잠시 후 다시 시도하세요."));
        return;
    }
    auto* dialog = new Progress(new brls::Box());
    dialog->label->setText(selected ? localized("Downloading…", "다운로드 중…")
                                    : localized("Checking for updates…", "업데이트 확인 중…"));
    dialog->open();
    std::weak_ptr<int> alive = dialog->lifetime;
    auto transfer = std::make_shared<Transfer>(dialog);
    brls::async([dialog, alive, transfer, beta, selected] {
        std::optional<update::Release> available;
        bool verified = false;
        if (selected) {
            verified = transfer->download(*selected);
        } else if (transfer->get("https://api.github.com/repos/mirusu400/switch-newpipe/releases?per_page=30", 2097152)) {
            available = update::select_release(transfer->body, beta);
        }
        brls::sync([dialog, alive, selected, available, verified] {
            // Only perform the short rename transaction on the main thread,
            // after verifying on disk and confirming the user hasn't cancelled.
            const bool installed = verified && !alive.expired() && update::replace(app_path);
            if (selected && !installed) std::remove((app_path + ".download").c_str());
            busy = false;
            if (alive.expired()) return;
            dialog->close([selected, available, installed] {
                if (installed) {
                    message(localized("Updated. Exit and reopen the app. Backup saved as switch_newpipe.nro.bak.",
                        "업데이트 완료. 앱을 종료하고 다시 실행하세요. 백업은 switch_newpipe.nro.bak입니다."));
                } else if (selected) {
                    message(localized("Update failed. Check the network and SD card. If the app is missing, restore its .bak file.",
                        "업데이트 실패. 네트워크와 SD 카드를 확인하세요. 앱 파일이 없으면 .bak 백업을 복원하세요."));
                } else if (!available) {
                    message(localized("Could not check GitHub releases.", "GitHub 릴리즈를 확인할 수 없습니다."));
                } else if (!update::newer(available->tag, APP_VERSION)) {
                    message(localized("Already up to date.", "최신 버전입니다."));
                } else if (!update::safe_path(app_path)) {
                    message(available->tag + localized(" available. Launch switch_newpipe.nro from sdmc:/switch/ to install.",
                        " 사용 가능. 설치하려면 sdmc:/switch/에서 switch_newpipe.nro를 실행하세요."));
                } else {
                    const auto mb = (available->size + 1048575) / 1048576;
                    auto* confirm = new brls::Dialog(std::string("v" APP_VERSION " → ") + available->tag +
                        " (" + std::to_string(mb) + " MiB)\n" +
                        localized("Install this update from GitHub?", "GitHub에서 이 업데이트를 설치할까요?"));
                    confirm->addButton(localized("Cancel", "취소"), [] {});
                    confirm->addButton(localized("Install", "설치"), [available] { run(false, available); });
                    confirm->open();
                }
            });
        });
    });
}
} // namespace

void set_update_path(const char* path) {
    app_path = path ? path : "";
}

void check_for_updates() {
    auto* dialog = new brls::Dialog(localized("Check for updates  •  v" APP_VERSION,
        "업데이트 확인  •  v" APP_VERSION));
    dialog->addButton(localized("Stable", "정식판"), [] { run(false); });
    dialog->addButton(localized("Include betas", "베타 포함"), [] { run(true); });
    dialog->open();
}
} // namespace newpipe
