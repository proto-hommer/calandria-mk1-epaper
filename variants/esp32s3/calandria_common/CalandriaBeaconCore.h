#pragma once

#include "configuration.h"

/*

Identity beacon for CalandriApp, shared by every Calandria device: lets the app recognise them on the mesh.

The official HardwareModel enum has no entry for these boards (the MK1 reports PRIVATE_HW, the MK2 the stock
SEEED_XIAO_S3), so we announce the model on a private port. The official apps ignore unknown ports; any app
connected to a node that hears this packet receives it through the normal FromRadio stream.

Each device includes this file from its own CalandriaBeacon.h, after defining:
  CALANDRIA_MODEL_NAME   "Calandria MK1 epaper"
  CALANDRIA_VERSION_STR  "0.9.3"           the device's own release version
  CALANDRIA_TAG_PREFIX   "calandria-"      its release tags, without the version (default "calandria-")

Port:    CALANDRIA_PORT (323 = PRIVATE_APP + 67), primary channel, broadcast, no ack.
Payload: UTF-8 text, fields separated by ';'
         CALANDRIA/1;model=<CALANDRIA_MODEL>;fw=<firmware version>;env=<pio env>;ver=<CALANDRIA_VERSION>
         (contract with CalandriApp: new fields go at the end, never reorder)
When:    5 min after boot, then every 6 h, skipped while the channel is busy. A request on this port
         with want_response is answered directly: always when it comes from our own phone (to the local
         node), otherwise at most once a minute and never to relayed broadcasts.

Update notice: on connecting, CalandriApp (which can see GitHub releases) sends the LOCAL node, from our
own phone and without want_response:
         CALANDRIA/1;latest=<release tag>;commit=<full sha>
Kept in RAM (the app resends it on every connection). A "<CALANDRIA_TAG_PREFIX>x.y.z" tag is compared by
version number with CALANDRIA_VERSION (newer published: the MK1's Estado shows "hay x.y.z"; same: "al día";
ours newer, a build not published yet: "de prueba"); any other tag (the MK1's old "v2.8.3-ws154.N") by
commit against our build hash (last part of APP_VERSION). Ignored from the mesh.

*/

#include "MeshService.h"
#include "SinglePortModule.h"
#include "airtime.h"
#include "concurrency/OSThread.h"
#include "mesh/Throttle.h"

#include <cctype>
#include <cstdlib>
#include <cstdio>
#include <cstring>

#ifdef MESHTASTIC_INCLUDE_INKHUD
#include "graphics/niche/InkHUD/Applets/System/Notification/NotificationApplet.h"
#include "graphics/niche/InkHUD/InkHUD.h"
#endif

#if !defined(CALANDRIA_MODEL_NAME) || !defined(CALANDRIA_VERSION_STR)
#error "Define CALANDRIA_MODEL_NAME and CALANDRIA_VERSION_STR before including CalandriaBeaconCore.h"
#endif
#ifndef CALANDRIA_TAG_PREFIX
#define CALANDRIA_TAG_PREFIX "calandria-"
#endif

constexpr meshtastic_PortNum CALANDRIA_PORT = (meshtastic_PortNum)(meshtastic_PortNum_PRIVATE_APP + 67);
constexpr const char *CALANDRIA_MODEL = CALANDRIA_MODEL_NAME;
// The device's own semantic version (alpha: 0.x). APP_VERSION stays Meshtastic's (2.8.3.<hash>): apps use it
// to know which features the firmware has.
constexpr const char *CALANDRIA_VERSION = CALANDRIA_VERSION_STR;

// Latest release, as told by CalandriApp. Empty until the phone sends it.
struct CalandriaLatest {
    static inline char tag[33] = "";    // "calandria-0.6.1"
    static inline char commit[41] = ""; // hex sha

    // Our build hash: "2.8.3.edc1ef7" -> "edc1ef7"
    static const char *ownHash()
    {
        const char *v = optstr(APP_VERSION);
        const char *dot = strrchr(v, '.');
        return dot ? dot + 1 : v;
    }

    // How our firmware stands against the latest release:
    //  - "<CALANDRIA_TAG_PREFIX>x.y.z" tags: by version number against CALANDRIA_VERSION, so a newer build that is
    //    not published yet (or a test build) is never "out of date";
    //  - old tags ("v2.8.3-ws154.N"): by commit, the only thing they can be compared by.
    enum Standing : uint8_t { UNKNOWN, OUTDATED, CURRENT, AHEAD };

    static Standing standing()
    {
        if (!tag[0] || !commit[0])
            return UNKNOWN;
        int latest[3], ours[3];
        if (parseVersion(semverOf(tag), latest) && parseVersion(CALANDRIA_VERSION, ours)) {
            for (int i = 0; i < 3; i++)
                if (latest[i] != ours[i])
                    return latest[i] > ours[i] ? OUTDATED : AHEAD;
            return CURRENT;
        }
        const char *own = ownHash();
        const size_t n = strlen(own);
        if (n < 7 || n > 40)
            return UNKNOWN;
        for (size_t i = 0; i < n; i++)
            if (tolower((unsigned char)own[i]) != tolower((unsigned char)commit[i]))
                return OUTDATED; // commit[] is NUL-padded: a shorter commit also mismatches here
        return CURRENT;
    }

    static bool updateAvailable() { return standing() == OUTDATED; }

    // "calandria-0.7.0" -> "0.7.0" (MK2: "calandria-mk2-0.1.0" -> "0.1.0"); nullptr for any other tag
    static const char *semverOf(const char *t)
    {
        static const char prefix[] = CALANDRIA_TAG_PREFIX;
        return strncmp(t, prefix, sizeof(prefix) - 1) == 0 ? t + sizeof(prefix) - 1 : nullptr;
    }

    // "1.2.3" exactly: three numbers, nothing after
    static bool parseVersion(const char *s, int v[3])
    {
        if (!s)
            return false;
        for (int i = 0; i < 3; i++) {
            if (!isdigit((unsigned char)*s))
                return false;
            char *end;
            const long n = strtol(s, &end, 10);
            if (n < 0 || n > 9999)
                return false;
            v[i] = (int)n;
            s = end;
            if (i < 2 && *s++ != '.')
                return false;
        }
        return *s == '\0';
    }

    // "calandria-0.6.1" -> "0.6.1"; old scheme "v2.8.3-ws154.5" -> "ws154.5"
    static const char *versionLabel()
    {
        static const char prefix[] = CALANDRIA_TAG_PREFIX;
        if (strncmp(tag, prefix, sizeof(prefix) - 1) == 0)
            return tag + sizeof(prefix) - 1;
        const char *dash = strrchr(tag, '-');
        return dash ? dash + 1 : tag;
    }
};

class CalandriaBeacon : public SinglePortModule, private concurrency::OSThread
{
  public:
    CalandriaBeacon() : SinglePortModule("CalandriaBeacon", CALANDRIA_PORT), concurrency::OSThread("CalandriaBeacon")
    {
        setIntervalFromNow(FIRST_BEACON_MS);
    }

  protected:
    // Only the "latest release" note from our own phone (from == 0). Anything else on this port, e.g.
    // other nodes' beacons, can come from anyone on the mesh: ignored.
    ProcessMessage handleReceived(const meshtastic_MeshPacket &mp) override
    {
        if (mp.from == 0 && mp.which_payload_variant == meshtastic_MeshPacket_decoded_tag)
            readLatest((const char *)mp.decoded.payload.bytes, mp.decoded.payload.size);
        return ProcessMessage::CONTINUE;
    }

    int32_t runOnce() override
    {
        if (airTime && !airTime->isTxAllowedChannelUtil(true)) {
            LOG_DEBUG("CalandriaBeacon: channel busy, retry later");
            return RETRY_MS;
        }
        meshtastic_MeshPacket *p = allocIdentity();
        if (p) {
            p->to = NODENUM_BROADCAST;
            p->channel = 0; // primary
            p->want_ack = false;
            p->priority = meshtastic_MeshPacket_Priority_BACKGROUND;
            LOG_INFO("CalandriaBeacon: announce %.*s", p->decoded.payload.size, p->decoded.payload.bytes);
            service->sendToMesh(p, RX_SRC_LOCAL, false);
        }
        return PERIOD_MS;
    }

    // Direct answer to an app asking "what are you?" on our port.
    // From our own phone (request to the LOCAL node, from == 0): always answer, it never goes on air.
    // The app asks on every connection, and a throttled request would get a NO_RESPONSE NAK instead.
    // From the mesh: never to relayed broadcasts, at most once a minute.
    meshtastic_MeshPacket *allocReply() override
    {
        if (currentRequest && currentRequest->from == 0)
            return allocIdentity();
        if (isMultiHopBroadcastRequest())
            return nullptr;
        if (lastReplyMs && Throttle::isWithinTimespanMs(lastReplyMs, REPLY_MIN_INTERVAL_MS))
            return nullptr;
        lastReplyMs = millis();
        return allocIdentity();
    }

  private:
    static constexpr uint32_t FIRST_BEACON_MS = 5 * 60 * 1000UL;
    static constexpr uint32_t PERIOD_MS = 6 * 60 * 60 * 1000UL;
    static constexpr uint32_t RETRY_MS = 10 * 60 * 1000UL;
    static constexpr uint32_t REPLY_MIN_INTERVAL_MS = 60 * 1000UL;

    uint32_t lastReplyMs = 0;
    bool updateNotified = false; // pop-up once per boot

    // "CALANDRIA/1;latest=<tag>;commit=<sha>": both fields required, checked before anything is kept
    void readLatest(const char *data, size_t len)
    {
        static const char head[] = "CALANDRIA/1;";
        if (len < sizeof(head) - 1 || len >= 200 || strncmp(data, head, sizeof(head) - 1) != 0)
            return;
        char tag[sizeof(CalandriaLatest::tag)] = "", commit[sizeof(CalandriaLatest::commit)] = "";
        bool okTag = false, okCommit = false;
        size_t i = sizeof(head) - 1;
        while (i < len) {
            size_t end = i;
            while (end < len && data[end] != ';')
                end++;
            const char *f = data + i;
            const size_t flen = end - i;
            if (flen > 7 && strncmp(f, "latest=", 7) == 0)
                okTag = copyField(f + 7, flen - 7, tag, sizeof(tag), false);
            else if (flen > 7 && strncmp(f, "commit=", 7) == 0)
                okCommit = copyField(f + 7, flen - 7, commit, sizeof(commit), true) && strlen(commit) >= 7;
            i = end + 1;
        }
        if (!okTag || !okCommit)
            return;
        strcpy(CalandriaLatest::tag, tag);
        strcpy(CalandriaLatest::commit, commit);
        const CalandriaLatest::Standing st = CalandriaLatest::standing();
        const bool update = st == CalandriaLatest::OUTDATED;
        static const char *const names[] = {"unknown", "update available", "up to date", "newer than the release"};
        LOG_INFO("CalandriaBeacon: latest %s (%s), ours %s (%s): %s", tag, commit, CALANDRIA_VERSION, CalandriaLatest::ownHash(),
                 names[st]);
#ifdef MESHTASTIC_INCLUDE_INKHUD
        if (update && !updateNotified) {
            updateNotified = true;
            auto *note = (NicheGraphics::InkHUD::NotificationApplet *)NicheGraphics::InkHUD::InkHUD::getInstance()
                             ->getSystemApplet("Notification");
            if (note) {
                char text[48];
                snprintf(text, sizeof(text), "Firmware nuevo: %s", CalandriaLatest::versionLabel());
                note->showText(text);
            }
        }
#endif
    }

    // Tag: letters, digits, '.', '-', '_'. Commit: hex only. False if empty, too long or anything else.
    static bool copyField(const char *src, size_t n, char *dst, size_t size, bool hex)
    {
        if (n == 0 || n >= size)
            return false;
        for (size_t k = 0; k < n; k++) {
            const unsigned char c = (unsigned char)src[k];
            const bool ok = hex ? isxdigit(c) : (isalnum(c) || c == '.' || c == '-' || c == '_');
            if (!ok)
                return false;
            dst[k] = (char)tolower(c);
        }
        dst[n] = '\0';
        return true;
    }

    meshtastic_MeshPacket *allocIdentity()
    {
        meshtastic_MeshPacket *p = allocDataPacket();
        if (!p)
            return nullptr;
        int n = snprintf((char *)p->decoded.payload.bytes, sizeof(p->decoded.payload.bytes),
                         "CALANDRIA/1;model=%s;fw=%s;env=%s;ver=%s", CALANDRIA_MODEL, optstr(APP_VERSION), optstr(APP_ENV),
                         CALANDRIA_VERSION);
        p->decoded.payload.size = (n > 0 && (size_t)n < sizeof(p->decoded.payload.bytes)) ? n : 0;
        return p;
    }
};
