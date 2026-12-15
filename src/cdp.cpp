#include "common.h"
#include "inject_js.h"
#include <cstdio>
#include <cstdlib>
#include <cctype>

static int g_nextId = 1;
static int g_attachReqId = 0;
static std::string g_pendingTargetId;
static std::string g_attachedTargetId;
static std::string g_sessionId;
static int g_lastLoggedUnread = -1;
static bool g_badgeSourceLogged = false;

static std::string JsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (unsigned char c : s) {
        if (c == '"') {
            out += "\\\"";
        } else if (c == '\\') {
            out += "\\\\";
        } else if (c < 0x20) {
            char buf[8];
            snprintf(buf, sizeof(buf), "\\u%04x", c);
            out += buf;
        } else {
            out += static_cast<char>(c);
        }
    }
    return out;
}

static void AppendUtf8(std::string& out, unsigned int cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

static size_t SkipJsonString(const std::string& s, size_t quotePos) {
    size_t i = quotePos + 1;
    while (i < s.size()) {
        if (s[i] == '\\') {
            i += 2;
        } else if (s[i] == '"') {
            return i + 1;
        } else {
            ++i;
        }
    }
    return s.size();
}

// Finds `"key":` outside of JSON string values, returning index right after `:`.
static size_t FindJsonKeyValuePos(const std::string& s, const char* key) {
    size_t keyLen = strlen(key);
    size_t i = 0;
    while (i < s.size()) {
        if (s[i] == '"') {
            size_t start = i + 1;
            size_t end = SkipJsonString(s, i);
            size_t strEnd = (end > 0 && s[end - 1] == '"') ? (end - 1) : end;
            if (strEnd - start == keyLen && s.compare(start, keyLen, key) == 0) {
                size_t j = end;
                while (j < s.size() && isspace(static_cast<unsigned char>(s[j]))) ++j;
                if (j < s.size() && s[j] == ':') {
                    return j + 1;
                }
            }
            i = end;
        } else {
            ++i;
        }
    }
    return std::string::npos;
}

static std::string JsonGetString(const std::string& s, const char* key) {
    size_t pos = FindJsonKeyValuePos(s, key);
    if (pos == std::string::npos) return {};

    while (pos < s.size() && isspace(static_cast<unsigned char>(s[pos]))) ++pos;
    if (pos >= s.size() || s[pos] != '"') return {};
    ++pos;

    std::string out;
    while (pos < s.size()) {
        char c = s[pos++];
        if (c == '"') {
            return out;
        }
        if (c == '\\' && pos < s.size()) {
            char esc = s[pos++];
            switch (esc) {
                case '"':  out += '"'; break;
                case '\\': out += '\\'; break;
                case '/':  out += '/'; break;
                case 'b':  out += '\b'; break;
                case 'f':  out += '\f'; break;
                case 'n':  out += '\n'; break;
                case 'r':  out += '\r'; break;
                case 't':  out += '\t'; break;
                case 'u': {
                    if (pos + 4 <= s.size()) {
                        char hex[5] = { s[pos], s[pos + 1], s[pos + 2], s[pos + 3], 0 };
                        unsigned int cp = static_cast<unsigned int>(strtoul(hex, nullptr, 16));
                        pos += 4;
                        if (cp >= 0xD800 && cp <= 0xDBFF && pos + 6 <= s.size() &&
                            s[pos] == '\\' && s[pos + 1] == 'u') {
                            char hex2[5] = { s[pos + 2], s[pos + 3], s[pos + 4], s[pos + 5], 0 };
                            unsigned int lo = static_cast<unsigned int>(strtoul(hex2, nullptr, 16));
                            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                                cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                                pos += 6;
                            }
                        }
                        AppendUtf8(out, cp);
                    }
                    break;
                }
                default:
                    out += esc;
                    break;
            }
        } else {
            out += c;
        }
    }
    return {};
}

static int JsonGetInt(const std::string& s, const char* key, int defaultVal = -1) {
    size_t pos = FindJsonKeyValuePos(s, key);
    if (pos == std::string::npos) return defaultVal;

    while (pos < s.size() && isspace(static_cast<unsigned char>(s[pos]))) ++pos;
    if (pos >= s.size()) return defaultVal;

    if (s[pos] != '-' && !isdigit(static_cast<unsigned char>(s[pos]))) return defaultVal;
    return static_cast<int>(strtol(s.c_str() + pos, nullptr, 10));
}

bool CdpSendRaw(const std::string& json) {
    if (g_app.pipeWrite == INVALID_HANDLE_VALUE) return false;
    std::string packet = json;
    packet.push_back('\0');
    DWORD written = 0;
    BOOL ok = WriteFile(g_app.pipeWrite, packet.data(), static_cast<DWORD>(packet.size()), &written, nullptr);
    return ok && written == packet.size();
}

static int SendMethod(const char* method, const std::string& paramsJson, const std::string& sessionId = {}) {
    int id = g_nextId++;
    std::string msg = "{\"id\":";
    msg += std::to_string(id);
    msg += ",\"method\":\"";
    msg += method;
    msg += "\"";
    if (!paramsJson.empty()) {
        msg += ",\"params\":";
        msg += paramsJson;
    }
    if (!sessionId.empty()) {
        msg += ",\"sessionId\":\"";
        msg += JsonEscape(sessionId);
        msg += "\"";
    }
    msg += "}";
    CdpSendRaw(msg);
    return id;
}

void CdpReset() {
    g_nextId = 1;
    g_attachReqId = 0;
    g_pendingTargetId.clear();
    g_attachedTargetId.clear();
    g_sessionId.clear();
    g_lastLoggedUnread = -1;
    g_badgeSourceLogged = false;
}

bool CdpHasSession() {
    return !g_sessionId.empty();
}

void CdpStartDiscovery() {
    CdpReset();
    SendMethod("Target.setDiscoverTargets", "{\"discover\":true}");
}

void CdpSendReload() {
    if (!g_sessionId.empty()) {
        SendMethod("Page.reload", "{}", g_sessionId);
    }
}

void CdpSendClose() {
    if (g_app.pipeWrite != INVALID_HANDLE_VALUE) {
        SendMethod("Browser.close", "{}");
    }
}

static void InjectIntoSession(const std::string& sid) {
    SendMethod("Runtime.enable", "{}", sid);
    SendMethod("Runtime.addBinding", "{\"name\":\"watsupReport\"}", sid);
    SendMethod("Page.enable", "{}", sid);

    std::string escapedJs = JsonEscape(kInjectedJs);
    SendMethod("Page.addScriptToEvaluateOnNewDocument",
               std::string("{\"source\":\"") + escapedJs + "\"}", sid);
    SendMethod("Runtime.evaluate",
               std::string("{\"expression\":\"") + escapedJs + "\"}", sid);
}

void CdpHandleMessage(const std::string& msg) {
    std::string method = JsonGetString(msg, "method");
    if (method.empty()) {
        // Response
        int id = JsonGetInt(msg, "id", -1);
        if (id != -1 && id == g_attachReqId) {
            g_attachReqId = 0;
            std::string sid = JsonGetString(msg, "sessionId");
            if (!sid.empty()) {
                g_sessionId = sid;
                g_attachedTargetId = g_pendingTargetId;
                g_lastLoggedUnread = -1;
                g_badgeSourceLogged = false;
                Log("CDP attached (target=%s, session=%s)", g_attachedTargetId.c_str(), g_sessionId.c_str());
                InjectIntoSession(g_sessionId);
            } else {
                g_pendingTargetId.clear();
                Log("CDP attach failed: %s", msg.c_str());
            }
        }
        return;
    }

    if (method == "Target.targetCreated" || method == "Target.targetInfoChanged") {
        if (g_sessionId.empty() && g_attachReqId == 0) {
            std::string type = JsonGetString(msg, "type");
            std::string targetId = JsonGetString(msg, "targetId");
            std::string url = JsonGetString(msg, "url");
            if (type == "page" && !targetId.empty() &&
                url.rfind("devtools://", 0) != 0 &&
                url.rfind("chrome://", 0) != 0 &&
                url.rfind("chrome-extension://", 0) != 0) {
                g_pendingTargetId = targetId;
                std::string params = "{\"targetId\":\"" + JsonEscape(targetId) + "\",\"flatten\":true}";
                g_attachReqId = SendMethod("Target.attachToTarget", params);
            }
        }
    } else if (method == "Runtime.bindingCalled") {
        std::string name = JsonGetString(msg, "name");
        if (name == "watsupReport") {
            std::string payload = JsonGetString(msg, "payload");
            int count = 0;
            if (!payload.empty()) {
                long v = strtol(payload.c_str(), nullptr, 10);
                if (v > 0) count = static_cast<int>(v);
            }
            bool isBadgeSrc = (payload.find(":badge") != std::string::npos);
            if (count != g_lastLoggedUnread || (isBadgeSrc && !g_badgeSourceLogged)) {
                g_lastLoggedUnread = count;
                if (isBadgeSrc) g_badgeSourceLogged = true;
                Log("unread=%d (%s)", count, payload.c_str());
            }
            UpdateTrayIcon(count);
        }
    } else if (method == "Target.detachedFromTarget") {
        std::string sid = JsonGetString(msg, "sessionId");
        if (!sid.empty() && sid == g_sessionId) {
            Log("CDP detached (session=%s)", g_sessionId.c_str());
            g_sessionId.clear();
            g_attachedTargetId.clear();
        }
    } else if (method == "Target.targetDestroyed") {
        std::string tid = JsonGetString(msg, "targetId");
        if (!tid.empty() && tid == g_attachedTargetId) {
            Log("CDP target destroyed (target=%s)", g_attachedTargetId.c_str());
            g_sessionId.clear();
            g_attachedTargetId.clear();
        }
    }
}
