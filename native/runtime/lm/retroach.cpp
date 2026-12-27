// RetroAchievements (retroachievements.org): the achievements earned here (lm/achievements.cpp) sent to the player's
// account, to the set they follow: Luigi's Mansion for the GameCube (game 4325). Since 2026-12-06 RetroAchievements lets
// recompilations, decompilations and other ports use the original console game's existing set in Casual (softcore) mode
// with no approval: the set as it is, never a hardcore unlock, and a User-Agent of their own ("Polterscreen/<version>
// ...", UserAgent below). (2026-12-24, the user: "where is the retro achievements log in?" ... "we've done it for metroid
// prime remastered"; PrimeRecomp's runtime/retroach.c is the model.)
//
// What's sent is what achievements.ini holds: each one earned here that has its place in the set (lm_achievement_set_id)
// and isn't on the account yet - when the game's session starts (the server lists the account's unlocks) and then as each
// is earned. One earned offline, or before logging in, goes once the server can be reached, with the time since it was
// earned.
//
// The login: the player's name and password (the ACHIEVEMENTS tab) are sent once, for the token the server returns; only
// that token is kept, with the name, in retroachievements.txt beside settings.ini (apart from settings.ini, which players
// share). Logging out deletes it. The log never names the account.
//
// Two processes: the launcher's thread logs in and out (its tab); the game's (game = 1) opens the session while it runs,
// sends, and tells the server every 2 minutes what the player is at (as Discord's status: screen.cpp lm_presence). Each
// reads the login again when the other has changed it.
//
// The requests and replies are rcheevos' (externals/rcheevos, built in lm/rcheevos_unity.c), sent with the system's curl
// as the updates and bug reports are (lm/launcher.cpp): the token and the password in a curl config file in cache/ that's
// deleted as soon as curl is done, never on its command line.
//
// Not on Android or the Switch (no curl there). Not in scripted test runs (PWR_TEST_PAD), unless PWR_LM_RA_HOST names a
// server to talk to instead (a stand-in on this computer: "http://127.0.0.1:<port>").
#include "lm/retroach.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#elif !defined(__ANDROID__) && !defined(__SWITCH__)
#include <cerrno>
#include <fcntl.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif
#ifndef _WIN32
#include <sys/stat.h>   // chmod: the login file only you can read (Android has no spawn.h, but has this)
#endif

#include "rc_api_runtime.h"
#include "rc_api_user.h"
#include "../../../externals/rcheevos/src/util/rc_version.h"

#ifndef LM_NATIVE_VERSION
#define LM_NATIVE_VERSION "0.0.0"
#endif
#ifndef LM_UPDATE_REPO
#define LM_UPDATE_REPO "gminustwo/polterscreen"
#endif

extern "C" int lm_achievement_count(void);
extern "C" int lm_achievement_info(int i, const char** title, const char** description, int* points, int* tracked, long long* when);
extern "C" uint32_t lm_achievement_set_id(int i);
extern "C" void lm_presence(char* details, int details_size, char* state, int state_size);

namespace {

namespace fs = std::filesystem;
constexpr uint32_t GameId = 4325;   // Luigi's Mansion (GameCube)

#if defined(__ANDROID__) || defined(__SWITCH__)
constexpr bool Supported = false;
#else
constexpr bool Supported = true;
#endif

std::string dir;   // user/lm/ (settings.ini's folder), with its slash
bool game_process;

const rc_api_host_t* Host() {   // (PWR_LM_RA_HOST: a test server; else retroachievements.org)
    static rc_api_host_t h;
    const char* e = std::getenv("PWR_LM_RA_HOST");
    if (!e || !*e) return nullptr;
    h.host = e;
    return &h;
}

// ---- shared with the tab (lock) ----
std::mutex lock;
std::condition_variable wake;
LmRaStatus st;
std::string token;                     // the login's token ("": none)
std::string ask_user, ask_pass;        // a login asked for
bool ask_login, ask_logout, poke, started;
unsigned login_asked, login_done;      // lm_ra_login's count; the last one done (lm_ra_login_outcome)
int login_ok;                          // ... and how it went: 1 logged in, -1 not
std::string login_msg;                 // ... why not

void SetState(int state, const char* msg) {
    std::scoped_lock hold{lock};
    st.state = state;
    std::snprintf(st.msg, sizeof st.msg, "%s", msg ? msg : "");
}

// ---- the login kept: retroachievements.txt ----
std::string CredPath() { return dir + "retroachievements.txt"; }
fs::file_time_type cred_stamp;   // (the file's time as last read or written: the other process's changes are read again)
bool cred_there;

fs::file_time_type Stamp(bool& there) {
    std::error_code e;
    const auto t = fs::last_write_time(fs::path(CredPath()), e);
    there = !e;
    return e ? fs::file_time_type{} : t;
}

void CredLoad() {   // (lock held)
    st.user[0] = 0;
    token.clear();
    cred_stamp = Stamp(cred_there);
    FILE* f = std::fopen(CredPath().c_str(), "rb");
    if (!f) return;
    char line[300];
    while (std::fgets(line, sizeof line, f)) {
        line[std::strcspn(line, "\r\n")] = 0;
        if (!std::strncmp(line, "user ", 5)) std::snprintf(st.user, sizeof st.user, "%s", line + 5);
        else if (!std::strncmp(line, "token ", 6)) token = line + 6;
    }
    std::fclose(f);
    if (!st.user[0]) token.clear();
}

bool CredSave(const std::string& user, const std::string& tok) {
    const std::string path = CredPath(), tmp = path + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;
    std::fprintf(f, "# Polterscreen: your RetroAchievements login - its token, not your password. Log out in the ACHIEVEMENTS "
                    "tab, or delete this file.\nuser %s\ntoken %s\n", user.c_str(), tok.c_str());
    const bool ok = !std::ferror(f);
    if (std::fclose(f) || !ok) { std::remove(tmp.c_str()); return false; }
#ifndef _WIN32
    chmod(tmp.c_str(), 0600);
#endif
    std::remove(path.c_str());   // (Windows: rename doesn't replace)
    const bool moved = std::rename(tmp.c_str(), path.c_str()) == 0;
    std::scoped_lock hold{lock};
    cred_stamp = Stamp(cred_there);
    return moved;
}

void CredDelete() {
    std::remove(CredPath().c_str());
    std::scoped_lock hold{lock};
    cred_stamp = Stamp(cred_there);
}

// ---- requests (curl) ----
const char* UserAgent() {
    static std::string ua;
    if (ua.empty()) {
#if defined(_WIN32)
        const char* os = "Windows";
#elif defined(__APPLE__)
        const char* os = "macOS";
#else
        const char* os = "Linux";
#endif
#if defined(__aarch64__) || defined(_M_ARM64)
        const char* arch = "arm64";
#else
        const char* arch = "x86-64";
#endif
        ua = std::string("Polterscreen/") + LM_NATIVE_VERSION + " (" + os + "; " + arch + "; +https://github.com/" +
             LM_UPDATE_REPO + ") rcheevos/" + RCHEEVOS_VERSION_STRING;
    }
    return ua.c_str();
}

std::string FindCurl() {
#ifdef _WIN32
    wchar_t sys[MAX_PATH];
    const UINT n = GetSystemDirectoryW(sys, MAX_PATH);   // (curl.exe comes with Windows 10 and 11)
    const fs::path p = fs::path(std::wstring(sys, n)) / L"curl.exe";
    std::error_code e;
    return fs::is_regular_file(p, e) ? p.string() : std::string{};
#elif defined(__ANDROID__) || defined(__SWITCH__)
    return {};
#else
    for (const char* p : {"/usr/bin/curl", "/bin/curl", "/usr/local/bin/curl"})
        if (access(p, X_OK) == 0) return p;
    if (const char* path = std::getenv("PATH")) {
        std::string all = path;
        for (size_t at = 0; at <= all.size();) {
            const size_t end = std::min(all.find(':', at), all.size());
            const std::string c = all.substr(at, end - at) + "/curl";
            if (end > at && access(c.c_str(), X_OK) == 0) return c;
            at = end + 1;
        }
    }
    return {};
#endif
}

// curl with its config file, waited for; its exit code (-1: not started)
int RunCurl(const std::string& curl, const std::string& cfg) {
#ifdef _WIN32
    const auto wide = [](const std::string& s) {
        const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
        std::wstring w(n > 0 ? n - 1 : 0, L'\0');
        if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
        return w;
    };
    std::wstring line = L"\"" + wide(curl) + L"\" -K \"" + wide(cfg) + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return -1;
    WaitForSingleObject(pi.hProcess, 60000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(code);
#elif defined(__ANDROID__) || defined(__SWITCH__)
    (void)curl; (void)cfg;
    return -1;
#else
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    char* argv[] = {const_cast<char*>(curl.c_str()), const_cast<char*>("-K"), const_cast<char*>(cfg.c_str()), nullptr};
    pid_t pid;
    const int rc = posix_spawn(&pid, curl.c_str(), &fa, nullptr, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    if (rc != 0) return -1;
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}

void CfgPut(FILE* f, const char* opt, const std::string& val) {   // (curl config: quoted, \\ and \" escaped)
    std::fprintf(f, "%s = \"", opt);
    for (const char c : val) {
        if (c == '\\' || c == '"') std::fputc('\\', f);
        std::fputc(c, f);
    }
    std::fputs("\"\n", f);
}

std::string ReadAll(const std::string& path) {
    std::string out;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return out;
    char buf[8192];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0 && out.size() < (64u << 20)) out.append(buf, n);
    std::fclose(f);
    return out;
}

struct Reply {
    int status = 0;   // HTTP status (0: no reply)
    std::string body;
};

// One request as rcheevos built it: POST when it has post data. keep: the reply's body also into cache/<keep>
Reply Send(const rc_api_request_t& rq, const char* keep = nullptr) {
    Reply r;
    static int seq;
    const std::string curl = FindCurl();
    if (curl.empty()) return r;
    const std::string cache = dir + "cache/";
    std::error_code e;
    fs::create_directories(fs::path(cache), e);
    const int n = ++seq;
    const std::string cfg = cache + "ra" + std::to_string(n) + ".curl", out = cache + "ra" + std::to_string(n) + ".reply",
                      hdr = cache + "ra" + std::to_string(n) + ".headers", log = cache + "retroachievements.log";
    FILE* f = std::fopen(cfg.c_str(), "wb");
    if (!f) return r;
    std::fputs("silent\nshow-error\nmax-time = 30\nconnect-timeout = 10\n", f);
    CfgPut(f, "user-agent", UserAgent());
    CfgPut(f, "url", rq.url);
    if (rq.post_data) {
        CfgPut(f, "data-raw", rq.post_data);
        if (rq.content_type) CfgPut(f, "header", std::string("Content-Type: ") + rq.content_type);
    }
    CfgPut(f, "output", out);
    CfgPut(f, "dump-header", hdr);
    CfgPut(f, "stderr", log);   // (curl's own complaints)
    std::fclose(f);
    std::remove(out.c_str());
    std::remove(hdr.c_str());
    const int rc = RunCurl(curl, cfg);
    std::remove(cfg.c_str());   // (the token, the password: gone at once)
    const std::string h = ReadAll(hdr);
    for (size_t at = 0; at < h.size();) {   // (the last status line: after a "100 Continue")
        if (!h.compare(at, 5, "HTTP/")) {
            const size_t sp = h.find(' ', at);
            if (sp != std::string::npos) r.status = std::atoi(h.c_str() + sp + 1);
        }
        const size_t nl = h.find('\n', at);
        at = nl == std::string::npos ? h.size() : nl + 1;
    }
    r.body = ReadAll(out);
    if (keep && !r.body.empty() && r.status == 200) {
        const std::string kp = cache + keep;
        std::remove(kp.c_str());
        std::rename(out.c_str(), kp.c_str());
    }
    std::remove(out.c_str());
    std::remove(hdr.c_str());
    if (!r.status) std::fprintf(stderr, "[retroachievements] no reply from the server (curl %d)\n", rc);
    return r;
}

rc_api_server_response_t ServerReply(const Reply& r) {
    rc_api_server_response_t s;
    s.body = r.body.c_str();
    s.body_length = r.body.size();
    s.http_status_code = r.status > 0 ? r.status : RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR;
    return s;
}

// Worth trying again later (as rcheevos' own client decides): no reply, the server busy or down, an empty answer
bool Retryable(const Reply& r) {
    if (r.status <= 0 || r.body.empty()) return true;
    switch (r.status) {
        case 408: case 429: case 500: case 502: case 503: case 504:
        case 521: case 522: case 523: case 524: case 525: return true;
        default: return false;
    }
}

// A server message for the log and the tab, the account's name in it written "your account"
std::string CleanMsg(const char* msg, const std::string& user) {
    std::string out = msg && *msg ? msg : "no reason given";
    if (user.empty()) return out;
    for (size_t at; (at = out.find(user)) != std::string::npos;) out.replace(at, user.size(), "your account");
    return out;
}

void Wipe(const rc_api_request_t& rq) {   // (the request's text held the password)
    if (rq.post_data) std::memset(const_cast<char*>(rq.post_data), 0, std::strlen(rq.post_data));
}

// ---- the thread's own ----
std::string t_user, t_token;           // the login it uses (a copy)
std::vector<uint32_t> t_set;           // the set's achievements (promoted ones)
bool t_set_read;
std::vector<uint32_t> t_unlocked;      // the account's unlocks in the set (Casual or Hardcore)
std::vector<uint32_t> t_refused;       // refused by the server this session (not sent again until the next)

bool In(const std::vector<uint32_t>& l, uint32_t id) { return std::find(l.begin(), l.end(), id) != l.end(); }
void AddUnlock(uint32_t id) { if (!In(t_unlocked, id)) t_unlocked.push_back(id); }

enum { Ok, Later, Refused };   // what a request came to

int Login(const std::string& user, const char* pass, const char* tok) {
    rc_api_login_request_t q{};
    q.username = user.c_str();
    q.api_token = tok;
    q.password = pass;
    rc_api_request_t rq;
    if (rc_api_init_login_request_hosted(&rq, &q, Host()) != RC_OK) return Refused;
    const Reply r = Send(rq);
    Wipe(rq);
    rc_api_destroy_request(&rq);
    rc_api_login_response_t resp;
    const rc_api_server_response_t sr = ServerReply(r);
    const int res = rc_api_process_login_server_response(&resp, &sr);
    int out;
    if (res == RC_OK && resp.response.succeeded && resp.api_token && resp.username) {
        t_user = resp.username;   // (as the server writes it)
        t_token = resp.api_token;
        {
            std::scoped_lock hold{lock};
            std::snprintf(st.user, sizeof st.user, "%s", t_user.c_str());
            token = t_token;
            st.points = resp.score_casual;
        }
        if (pass && !CredSave(t_user, t_token)) std::fprintf(stderr, "[retroachievements] retroachievements.txt couldn't be written\n");
        std::fprintf(stderr, "[retroachievements] logged in%s\n", pass ? "" : " (the login kept from before)");
        SetState(LM_RA_ONLINE, "Logged in.");
        out = Ok;
    } else if (Retryable(r)) {
        out = Later;
    } else {
        const std::string m = CleanMsg(resp.response.error_message, user);
        std::fprintf(stderr, "[retroachievements] the login was turned down (HTTP %d): %s\n", r.status, m.c_str());
        SetState(pass ? LM_RA_LOGGED_OUT : LM_RA_REFUSED, ("RetroAchievements turned the login down: " + m).c_str());
        out = Refused;
    }
    rc_api_destroy_login_response(&resp);
    return out;
}

int FetchSet() {
    rc_api_fetch_game_data_request_t q{};
    q.username = t_user.c_str();
    q.api_token = t_token.c_str();
    q.game_id = GameId;
    rc_api_request_t rq;
    if (rc_api_init_fetch_game_data_request_hosted(&rq, &q, Host()) != RC_OK) return Refused;
    const Reply r = Send(rq, "retroachievements-set.json");   // (kept: what the set holds)
    rc_api_destroy_request(&rq);
    rc_api_fetch_game_data_response_t resp;
    const rc_api_server_response_t sr = ServerReply(r);
    const int res = rc_api_process_fetch_game_data_server_response(&resp, &sr);
    int out = Ok;
    if (res == RC_OK && resp.response.succeeded) {
        t_set.clear();
        uint32_t points = 0;
        for (uint32_t i = 0; i < resp.num_achievements; i++) {
            const rc_api_achievement_definition_t& a = resp.achievements[i];
            if (a.category != RC_ACHIEVEMENT_CATEGORY_PROMOTED) continue;
            t_set.push_back(a.id);
            points += a.points;
        }
        int placed = 0, ours = 0;
        for (int i = 0; i < lm_achievement_count(); i++) {
            const uint32_t id = lm_achievement_set_id(i);
            ours += id != 0;
            placed += id && In(t_set, id);
        }
        std::fprintf(stderr, "[retroachievements] the set: game %u, \"%s\", %d achievements, %u points; %d of our %d placed in it\n",
                     resp.id, resp.title ? resp.title : "?", static_cast<int>(t_set.size()), points, placed, ours);
        t_set_read = true;
    } else if (Retryable(r)) {
        out = Later;
    } else {
        const std::string m = CleanMsg(resp.response.error_message, t_user);
        std::fprintf(stderr, "[retroachievements] the set couldn't be read (HTTP %d): %s\n", r.status, m.c_str());
        out = Refused;
    }
    rc_api_destroy_fetch_game_data_response(&resp);
    return out;
}

int StartSession() {
    rc_api_start_session_request_t q{};
    q.username = t_user.c_str();
    q.api_token = t_token.c_str();
    q.game_id = GameId;
    rc_api_request_t rq;
    if (rc_api_init_start_session_request_hosted(&rq, &q, Host()) != RC_OK) return Refused;
    const Reply r = Send(rq);
    rc_api_destroy_request(&rq);
    rc_api_start_session_response_t resp;
    const rc_api_server_response_t sr = ServerReply(r);
    const int res = rc_api_process_start_session_server_response(&resp, &sr);
    int out = Ok;
    if (res == RC_OK && resp.response.succeeded) {
        t_unlocked.clear();
        t_refused.clear();
        for (uint32_t i = 0; i < resp.num_unlocks; i++) AddUnlock(resp.unlocks[i].achievement_id);
        for (uint32_t i = 0; i < resp.num_hardcore_unlocks; i++) AddUnlock(resp.hardcore_unlocks[i].achievement_id);
        {
            std::scoped_lock hold{lock};
            st.counted = 1;
        }
        std::fprintf(stderr, "[retroachievements] session started: the account has %d of the set's achievements\n",
                     static_cast<int>(t_unlocked.size()));
    } else if (Retryable(r)) {
        out = Later;
    } else {
        const std::string m = CleanMsg(resp.response.error_message, t_user);
        std::fprintf(stderr, "[retroachievements] the session wasn't started (HTTP %d): %s\n", r.status, m.c_str());
        out = Refused;
    }
    rc_api_destroy_start_session_response(&resp);
    return out;
}

int Award(uint32_t id, const char* title, long long earned_at) {
    const long long ago = static_cast<long long>(std::time(nullptr)) - earned_at;
    for (int tries = 0; tries < 2; tries++) {
        // (earned a while ago - offline, or before logging in: the time since goes with it; refused with it, once more
        // without)
        const uint32_t secs = tries == 0 && ago > 10 ? static_cast<uint32_t>(std::min<long long>(ago, 0x7fffffff)) : 0;
        rc_api_award_achievement_request_t q{};
        q.username = t_user.c_str();
        q.api_token = t_token.c_str();
        q.achievement_id = id;
        q.hardcore = 0;   // (Casual only: RetroAchievements' rule for ports)
        q.seconds_since_unlock = secs;
        rc_api_request_t rq;
        if (rc_api_init_award_achievement_request_hosted(&rq, &q, Host()) != RC_OK) return Refused;
        const Reply r = Send(rq);
        rc_api_destroy_request(&rq);
        rc_api_award_achievement_response_t resp;
        const rc_api_server_response_t sr = ServerReply(r);
        const int res = rc_api_process_award_achievement_server_response(&resp, &sr);
        int out;
        if (res == RC_OK && resp.response.succeeded) {
            AddUnlock(id);
            {
                std::scoped_lock hold{lock};
                if (resp.new_player_score_casual) st.points = resp.new_player_score_casual;
            }
            std::fprintf(stderr, "[retroachievements] sent \"%s\" (set achievement %u%s)\n", title, id, secs ? ", earned earlier" : "");
            out = Ok;
        } else if (Retryable(r)) {
            out = Later;
        } else {
            const std::string m = CleanMsg(resp.response.error_message, t_user);
            std::fprintf(stderr, "[retroachievements] \"%s\" (set achievement %u%s) refused (HTTP %d): %s\n", title, id,
                         secs ? ", earned earlier" : "", r.status, m.c_str());
            out = Refused;
        }
        rc_api_destroy_award_achievement_response(&resp);
        if (out != Refused || !secs) return out;
    }
    return Refused;
}

int Ping() {
    char details[128] = "", state[128] = "";
    lm_presence(details, sizeof details, state, sizeof state);
    std::string rp = details;
    if (state[0]) rp += std::string(", ") + state;
    rc_api_ping_request_t q{};
    q.username = t_user.c_str();
    q.api_token = t_token.c_str();
    q.game_id = GameId;
    q.rich_presence = rp.c_str();
    rc_api_request_t rq;
    if (rc_api_init_ping_request_hosted(&rq, &q, Host()) != RC_OK) return Refused;
    const Reply r = Send(rq);
    rc_api_destroy_request(&rq);
    rc_api_ping_response_t resp;
    const rc_api_server_response_t sr = ServerReply(r);
    const int res = rc_api_process_ping_server_response(&resp, &sr);
    const int out = res == RC_OK && resp.response.succeeded ? Ok : Retryable(r) ? Later : Refused;
    rc_api_destroy_ping_response(&resp);
    return out;
}

// What achievements.ini holds against the account: counted for the tab; send: each one missing sent now
int SyncEarned(bool send) {
    int on = 0, waiting = 0, unplaced = 0, out = Ok;
    for (int i = 0; i < lm_achievement_count(); i++) {
        const char *title = "", *description = "";
        int points = 0, tracked = 0;
        long long when = 0;
        if (!lm_achievement_info(i, &title, &description, &points, &tracked, &when) || !when) continue;
        const uint32_t id = lm_achievement_set_id(i);
        if (!id || (t_set_read && !In(t_set, id))) { unplaced++; continue; }
        if (In(t_unlocked, id)) { on++; continue; }
        if (send && out == Ok && !In(t_refused, id)) {
            const int r = Award(id, title, when);
            if (r == Ok) { on++; continue; }
            if (r == Later) out = Later;
            else t_refused.push_back(id);
        }
        waiting++;
    }
    std::scoped_lock hold{lock};
    st.on_account = on; st.waiting = waiting; st.unplaced = unplaced;
    return out;
}

void Forget() {   // the login gone (logged out here or in the other process)
    {
        std::scoped_lock hold{lock};
        token.clear(); st.user[0] = 0; st.points = 0; st.session = st.counted = 0;
        st.on_account = st.waiting = st.unplaced = 0;
    }
    t_user.clear(); t_token.clear(); t_unlocked.clear();
}

void Thread() {
    using Clock = std::chrono::steady_clock;
    bool verified = false, session = false;
    Clock::time_point next_try{}, next_ping{};
    int delay_s = 30;
    std::fprintf(stderr, "[retroachievements] user agent: %s%s\n", UserAgent(), Host() ? " (PWR_LM_RA_HOST: a test server)" : "");
    for (;;) {
        bool do_login, do_logout, poked;
        unsigned login_n;
        std::string user, pass;
        {
            std::unique_lock hold{lock};
            if (!ask_login && !ask_logout && !poke) wake.wait_for(hold, std::chrono::seconds(1));
            do_login = ask_login; do_logout = ask_logout; poked = poke;
            login_n = login_asked;
            user = ask_user;
            pass.swap(ask_pass);
            ask_login = ask_logout = poke = false;
            // (the other process logged in or out: its login read again)
            bool there;
            if (!do_login && !do_logout && Stamp(there) != cred_stamp) {
                const bool had = !token.empty();
                CredLoad();
                t_user.clear(); t_token.clear();
                verified = session = false;
                st.session = st.counted = 0;
                if (token.empty() && had) { st.state = LM_RA_LOGGED_OUT; st.msg[0] = 0; }
                if (!token.empty()) { st.state = LM_RA_WORKING; std::snprintf(st.msg, sizeof st.msg, "Logging in..."); }
            }
        }
        const auto now = Clock::now();

        if (do_logout) {
            CredDelete();
            Forget();
            verified = session = false;
            std::fprintf(stderr, "[retroachievements] logged out\n");
            SetState(LM_RA_LOGGED_OUT, "");
        }
        if (do_login) {
            SetState(LM_RA_WORKING, "Logging in...");
            session = false;
            t_unlocked.clear();
            {
                std::scoped_lock hold{lock};
                st.session = st.counted = 0;
            }
            const int r = Login(user, pass.c_str(), nullptr);
            std::fill(pass.begin(), pass.end(), '\0');
            if (r == Ok) { verified = true; next_try = {}; delay_s = 30; }
            else if (r == Later) SetState(LM_RA_LOGGED_OUT, "RetroAchievements couldn't be reached: check the connection and log in again.");
            std::scoped_lock hold{lock};
            login_done = login_n; login_ok = r == Ok ? 1 : -1;
            login_msg = st.msg;
        }
        std::fill(pass.begin(), pass.end(), '\0');
        {
            std::scoped_lock hold{lock};
            if (token.empty()) continue;
            if (t_token.empty()) { t_user = st.user; t_token = token; }
        }
        if (now < next_try && !(poked && session)) continue;

        int r = Ok;
        if (!verified) {   // (the login kept from before: still good?)
            r = Login(t_user, nullptr, t_token.c_str());
            if (r == Ok) verified = true;
            else if (r == Refused) { CredDelete(); Forget(); continue; }
        }
        if (r == Ok && !t_set_read) {   // (once logged in: which of ours the set has)
            r = FetchSet();
            if (r == Refused) { t_set_read = true; r = Ok; }   // (nothing has its place then: nothing's sent)
        }
        if (r == Ok && game_process && !session) {
            r = StartSession();
            if (r == Ok) {
                session = true;
                next_ping = {};
                std::scoped_lock hold{lock};
                st.session = 1;
            } else if (r == Refused) {
                next_try = now + std::chrono::minutes(5);
                continue;
            }
        }
        if (r == Ok && session) r = SyncEarned(true);
        else if (r == Ok) SyncEarned(false);
        if (r == Ok && session && now >= next_ping) {
            if (Ping() == Later) r = Later;
            next_ping = now + std::chrono::minutes(2);
        }
        if (r == Later) {
            char m[200];
            std::snprintf(m, sizeof m, "RetroAchievements can't be reached right now: trying again in %d s. What's earned "
                          "meanwhile is sent then.", delay_s);
            SetState(LM_RA_OFFLINE, m);
            std::fprintf(stderr, "[retroachievements] the server can't be reached: trying again in %d s\n", delay_s);
            next_try = now + std::chrono::seconds(delay_s);
            delay_s = std::min(delay_s * 2, 300);
        } else {
            int state;
            {
                std::scoped_lock hold{lock};
                state = st.state;
            }
            if (state != LM_RA_ONLINE) SetState(LM_RA_ONLINE, "Logged in.");
            delay_s = 30;
            next_try = now + std::chrono::seconds(5);   // (between achievements earned: a look every 5 s)
        }
    }
}

}  // namespace

extern "C" void lm_ra_start(const char* settings_path, int game) {
    {
        std::scoped_lock hold{lock};
        if (started) return;
        started = true;
    }
    std::string p = settings_path && *settings_path ? settings_path : "user/lm/settings.ini";
    const size_t slash = p.find_last_of("/\\");
    dir = slash == std::string::npos ? std::string() : p.substr(0, slash + 1);
    game_process = game != 0;
    if (!Supported) { SetState(LM_RA_UNAVAILABLE, "Not on this system yet."); return; }
    if (std::getenv("PWR_TEST_PAD") && !Host()) { SetState(LM_RA_UNAVAILABLE, "Off in test runs."); return; }
    if (FindCurl().empty()) {
        SetState(LM_RA_UNAVAILABLE, "Needs curl, which this system doesn't have.");
        std::fprintf(stderr, "[retroachievements] no curl on this system: not available\n");
        return;
    }
    {
        std::scoped_lock hold{lock};
        CredLoad();
        st.state = token.empty() ? LM_RA_LOGGED_OUT : LM_RA_WORKING;
        std::snprintf(st.msg, sizeof st.msg, "%s", token.empty() ? "" : "Logging in...");
    }
    std::thread(Thread).detach();
}

extern "C" unsigned lm_ra_login(const char* user, const char* password) {
    std::scoped_lock hold{lock};
    if (st.state == LM_RA_UNAVAILABLE || !started) return 0;
    ask_user = user ? user : "";
    ask_pass = password ? password : "";
    ask_login = true;
    st.state = LM_RA_WORKING;
    std::snprintf(st.msg, sizeof st.msg, "Logging in...");
    const unsigned n = ++login_asked;
    wake.notify_one();
    return n;
}

extern "C" int lm_ra_login_outcome(unsigned n, char* msg, int cap) {
    std::scoped_lock hold{lock};
    const int r = n && login_done >= n ? login_ok : 0;   // (a later login asked for before it began: that one's outcome)
    if (r && msg && cap > 0) std::snprintf(msg, static_cast<size_t>(cap), "%s", r < 0 ? login_msg.c_str() : "");
    return r;
}

extern "C" void lm_ra_logout(void) {
    std::scoped_lock hold{lock};
    ask_logout = true;
    wake.notify_one();
}

extern "C" void lm_ra_status(LmRaStatus* out) {
    std::scoped_lock hold{lock};
    *out = st;
    out->logged_in = !token.empty();
}

extern "C" void lm_ra_earned(void) {
    std::scoped_lock hold{lock};
    poke = true;
    wake.notify_one();
}
