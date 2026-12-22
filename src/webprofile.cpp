#include "webprofile.h"

#include <QDir>
#include <QFileInfo>
#include <QNetworkReply>
#include <QSaveFile>

namespace {

// uBlock Origin's id; Firefox loads an add-on dropped into the profile's
// extensions folder under that name.
const char *const ublockId = "uBlock0@raymondhill.net";
const char *const ublockUrl = "https://addons.mozilla.org/firefox/downloads/latest/ublock-origin/latest.xpi";

} // namespace

WebProfile::WebProfile(const QString &directory, QObject *parent, bool tv)
    : QObject(parent),
      m_directory(directory.isEmpty() ? QDir::homePath() + "/.local/share/couch/firefox" : directory),
      m_tv(tv) {
    if (QFileInfo::exists(extensionFile(m_directory)))
        m_ublock = "ready";
}

QString WebProfile::extensionFile(const QString &directory) {
    return directory + "/extensions/" + ublockId + ".xpi";
}

bool WebProfile::hasWidevine(const QString &directory) {
    const QDir plugin(directory + "/gmp-widevinecdm");
    for (const auto &version : plugin.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        if (QFileInfo::exists(plugin.filePath(version + "/libwidevinecdm.so")))
            return true;
    return false;
}

QByteArray WebProfile::preferences(bool widevineMissing, bool tv) {
    QByteArray prefs = R"(// Written by Couch on every launch; edits here are replaced.
// A TV has no one to answer first-run pages, restore prompts, or banners.
user_pref("browser.aboutwelcome.enabled", false);
user_pref("browser.shell.checkDefaultBrowser", false);
user_pref("browser.startup.homepage_override.mstone", "ignore");
user_pref("browser.sessionstore.resume_from_crash", false);
user_pref("browser.tabs.warnOnClose", false);
user_pref("datareporting.policy.dataSubmissionPolicyBypassNotification", true);
user_pref("toolkit.telemetry.reportingpolicy.firstRun", false);
user_pref("trailhead.firstrun.didSeeAboutWelcome", true);
user_pref("full-screen-api.warning.timeout", 0);
user_pref("permissions.default.desktop-notification", 2);
// Netflix, Prime Video, and Disney+ need Widevine.
user_pref("media.eme.enabled", true);
user_pref("media.gmp-widevinecdm.enabled", true);
user_pref("media.gmp-widevinecdm.visible", true);
// Decode video on the GPU; on a small Intel box that is the difference
// between smooth and stuttering.
user_pref("media.ffmpeg.vaapi.enabled", true);
user_pref("media.hardware-video-decoding.enabled", true);
// Load the uBlock Origin dropped into this profile without asking.
user_pref("extensions.autoDisableScopes", 0);
user_pref("extensions.enabledScopes", 15);
)";
    // Firefox fetches Widevine on its own, but checks only once a day: one
    // failed try (offline at the first start) would leave Netflix and the
    // like broken until tomorrow. While it is missing, check at every start.
    if (widevineMissing)
        prefs += "user_pref(\"media.gmp-manager.lastCheck\", 0);\n";
    // YouTube sends any other browser to its ordinary site. The controller
    // reaches the page as keys (main.cpp), so the page must not read it too.
    if (tv)
        prefs += "user_pref(\"general.useragent.override\", \"Mozilla/5.0 (PS4; Leanback Shell) Gecko/20100101 Firefox/65.0"
                 " LeanbackShell/01.00.01.75 Sony PS4/ (PS4, , no, CH)\");\n"
                 "user_pref(\"dom.gamepad.enabled\", false);\n";
    return prefs;
}

void WebProfile::setUblock(const QString &state) {
    if (state == m_ublock)
        return;
    m_ublock = state;
    emit changed();
}

void WebProfile::prepare() {
    QDir().mkpath(m_directory + "/extensions");
    QSaveFile prefs(m_directory + "/user.js");
    if (prefs.open(QIODevice::WriteOnly)) {
        prefs.write(preferences(!hasWidevine(m_directory), m_tv));
        prefs.commit();
    }

    if (QFileInfo::exists(extensionFile(m_directory))) {
        setUblock("ready");
        return;
    }
    if (m_ublock == "downloading")
        return;
    setUblock("downloading");
    QNetworkRequest request{QUrl(ublockUrl)};
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(30000);
    QNetworkReply *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const QByteArray data = reply->readAll();
        // An .xpi is a zip; anything else is an error page.
        if (reply->error() != QNetworkReply::NoError || !data.startsWith("PK")) {
            setUblock("failed");
            return;
        }
        QSaveFile file(extensionFile(m_directory));
        if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
            setUblock("failed");
            return;
        }
        setUblock("ready");
    });
}
