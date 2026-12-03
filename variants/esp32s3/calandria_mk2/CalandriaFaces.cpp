#include "configuration.h"

#if HAS_SCREEN

#include "CalandriaBeacon.h"
#include "CalandriaFaces.h"

#include "GPSStatus.h"
#include "MeshService.h"
#include "MessageStore.h"
#include "NodeDB.h"
#include "PowerStatus.h"
#include "UptimeClock.h"
#include "WaypointStore.h"
#include "airtime.h"
#include "gps/GPS.h"
#include "gps/GeoCoord.h"
#include "gps/RTC.h"
#include "graphics/Screen.h"
#include "graphics/SharedUIDisplay.h"
#include "graphics/draw/MenuHandler.h"
#include "input/InputBroker.h"
#include "main.h"
#include "mesh/Channels.h"
#include "mesh/Router.h"
#include "modules/AdminModule.h"
#include "modules/CannedMessageModule.h"
#include "modules/PositionModule.h"
#include "modules/TraceRouteModule.h"
#include <OLEDDisplayFonts.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace calandria
{
namespace
{

// ======================================================================= state

enum Face : uint8_t { INICIO, MENSAJES, NODOS, RADAR, WAYPOINTS, GPS_FACE, EQUIPO, FACE_COUNT };
const char *const FACE_TITLES[FACE_COUNT] = {"Calandria", "Mensajes", "Nodos", "Radar", "Waypoints", "GPS", "Equipo"};

/// Screens inside the faces. FACES is the bottom of the stack.
enum Kind : uint8_t { FACES, CONVS, THREAD, REPLY, NODES, NODE, RADAR_PICK, WPT_PICK, GPS_OPTS, EQUIPO_OPTS, CONFIRM_OFF };

struct Level {
    Kind kind;
    int16_t sel;
    int16_t top;
    uint32_t arg;  // node number or conversation index, depending on the kind
    uint8_t chan;  // channel, for REPLY
};

constexpr int16_t W = 128;
constexpr int16_t BLUE_TOP = 16; // rows 0-15 are the yellow strip on the bicolor panel
constexpr int16_t ROW_H = 12;
constexpr uint8_t MAX_DEPTH = 6;

uint8_t face = INICIO;
Level levels[MAX_DEPTH] = {{FACES, 0, 0, 0, 0}};
uint8_t depth = 0;
size_t seenMessages = 0;  // messages already known, to jump to Mensajes when a new one arrives
NodeNum radarTarget = 0;  // 0 = the closest node
uint32_t waypointTarget = 0; // 0 = the newest waypoint

const char *const DIAS[7] = {"dom", "lun", "mar", "mié", "jue", "vie", "sáb"};
const char *const MESES[12] = {"ene", "feb", "mar", "abr", "may", "jun", "jul", "ago", "sep", "oct", "nov", "dic"};
const char *const RUMBOS[8] = {"N", "NE", "E", "SE", "S", "SO", "O", "NO"};
const char *const QUICK[] = {"OK", "Voy para allá", "Estoy bien", "Llego en 10", "¿Dónde estás?", "Necesito ayuda", "Escribir..."};
constexpr int QUICK_COUNT = sizeof(QUICK) / sizeof(QUICK[0]);
const char *const NODE_ACTIONS[] = {"Mensaje directo", "Trazar ruta", "Ver en radar", "Favorito"};
constexpr int NODE_ACTION_COUNT = 4;
const char *const EQUIPO_ROWS[] = {"Brillo", "Bluetooth", "Menú Meshtastic", "Reiniciar", "Apagar"};
constexpr int EQUIPO_COUNT = 5;

Level &cur()
{
    return levels[depth];
}

void push(Kind kind, int16_t sel = 0, uint32_t arg = 0, uint8_t chan = 0)
{
    if (depth + 1 >= MAX_DEPTH)
        return;
    levels[++depth] = {kind, sel, 0, arg, chan};
}

void pop()
{
    if (depth > 0)
        depth--;
}

// ======================================================================= helpers

/// "ahora", "5m", "3h", "2d"
void agoText(uint32_t secs, char *out, size_t n)
{
    if (secs < 60)
        snprintf(out, n, "ahora");
    else if (secs < 3600)
        snprintf(out, n, "%lum", (unsigned long)(secs / 60));
    else if (secs < 86400)
        snprintf(out, n, "%luh", (unsigned long)(secs / 3600));
    else
        snprintf(out, n, "%lud", (unsigned long)(secs / 86400));
}

uint32_t messageAge(const StoredMessage &m)
{
    const uint32_t now = m.isBootRelative ? Time::getUptimeSecs() : getValidTime(RTCQuality::RTCQualityDevice, true);
    return now > m.timestamp ? now - m.timestamp : 0;
}

/// Decimal comma, the way it is written here.
void commaDecimal(char *s)
{
    for (; *s; s++)
        if (*s == '.')
            *s = ',';
}

void distanceText(float meters, char *out, size_t n)
{
    if (meters < 1000)
        snprintf(out, n, "%d m", (int)lroundf(meters));
    else if (meters < 10000)
        snprintf(out, n, "%.1f km", meters / 1000.0f);
    else
        snprintf(out, n, "%d km", (int)lroundf(meters / 1000.0f));
    commaDecimal(out);
}

const char *rumbo(float deg)
{
    int i = (int)lroundf(deg / 45.0f) % 8;
    return RUMBOS[i < 0 ? i + 8 : i];
}

const char *nodeName(const meshtastic_NodeInfoLite *n)
{
    if (n && nodeInfoLiteHasUser(n)) {
        if (n->long_name[0])
            return n->long_name;
        if (n->short_name[0])
            return n->short_name;
    }
    return "?";
}

const char *nodeName(NodeNum num)
{
    return nodeName(nodeDB->getMeshNode(num));
}

/// Cut a string with "." so it fits in maxW pixels with the current font.
void fitText(OLEDDisplay *d, const char *src, char *out, size_t n, int16_t maxW)
{
    strncpy(out, src, n - 1);
    out[n - 1] = '\0';
    if (d->getStringWidth(out) <= maxW)
        return;
    size_t len = strlen(out);
    while (len > 0) {
        do { // step back over whole UTF-8 characters
            len--;
        } while (len > 0 && (out[len] & 0xC0) == 0x80);
        out[len] = '.';
        out[len + 1] = '\0';
        if (d->getStringWidth(out) <= maxW)
            return;
    }
}

/// Word-wrap `text` into up to `maxLines` lines of `maxW` pixels; the last line is cut with ".".
int wrapText(OLEDDisplay *d, const char *text, char lines[][64], int maxLines, int16_t maxW)
{
    int count = 0;
    const char *p = text;
    while (*p && count < maxLines) {
        while (*p == ' ')
            p++;
        if (!*p)
            break;
        if (count == maxLines - 1) {
            fitText(d, p, lines[count++], 64, maxW);
            break;
        }
        // take as many words as fit
        size_t best = 0, i = 0;
        char tmp[64];
        while (p[i] && i < sizeof(tmp) - 1) {
            if (p[i] == ' ' || p[i + 1] == '\0') {
                const size_t end = (p[i] == ' ') ? i : i + 1;
                memcpy(tmp, p, end);
                tmp[end] = '\0';
                if (d->getStringWidth(tmp) > maxW)
                    break;
                best = end;
            }
            i++;
        }
        if (best == 0) { // one long word: cut it by characters
            fitText(d, p, lines[count], 64, maxW);
            best = strlen(lines[count]) - 1;
            count++;
        } else {
            memcpy(lines[count], p, best);
            lines[count++][best] = '\0';
        }
        p += best;
    }
    return count;
}

void dottedLine(OLEDDisplay *d, int16_t x, int16_t y)
{
    for (int16_t i = 0; i < W; i += 2)
        d->setPixel(x + i, y);
}

/// Text inverted on a filled box, right-aligned at xr.
void tag(OLEDDisplay *d, int16_t xr, int16_t y, const char *s)
{
    d->setFont(ArialMT_Plain_10);
    const int16_t w = d->getStringWidth(s) + 6;
    d->fillRect(xr - w, y, w, 13);
    d->setColor(BLACK);
    d->setTextAlignment(TEXT_ALIGN_RIGHT);
    d->drawString(xr - 3, y, s);
    d->setColor(WHITE);
}

bool ownPosition(meshtastic_PositionLite &pos)
{
    const meshtastic_NodeInfoLite *me = nodeDB->getMeshNode(nodeDB->getNodeNum());
    return me && nodeDB->hasValidPosition(me) && nodeDB->copyNodePosition(me->num, pos);
}

/// Distance (m) and bearing (degrees, 0-360) from `me` to a point.
void measure(const meshtastic_PositionLite &me, int32_t lat, int32_t lon, float &meters, float &deg)
{
    meters = GeoCoord::latLongToMeter(DegD(me.latitude_i), DegD(me.longitude_i), DegD(lat), DegD(lon));
    deg = GeoCoord::bearing(DegD(me.latitude_i), DegD(me.longitude_i), DegD(lat), DegD(lon)) * 180.0f / (float)M_PI;
    if (deg < 0)
        deg += 360.0f;
}

bool nodeTarget(NodeNum num, const meshtastic_PositionLite &me, float &meters, float &deg)
{
    const meshtastic_NodeInfoLite *n = nodeDB->getMeshNode(num);
    meshtastic_PositionLite p;
    if (!n || !nodeDB->hasValidPosition(n) || !nodeDB->copyNodePosition(num, p))
        return false;
    measure(me, p.latitude_i, p.longitude_i, meters, deg);
    return true;
}

/// North-up compass with an arrow to `bearingDeg`, centered at (cx, cy). The N sits in a gap at the top of the ring.
void compass(OLEDDisplay *d, int16_t cx, int16_t cy, int16_t r, float bearingDeg)
{
    const int steps = 48;
    for (int i = 0; i < steps; i += 2) {
        const float a = i * 2.0f * (float)M_PI / steps;
        const int16_t px = cx + (int16_t)lroundf(cosf(a) * r), py = cy + (int16_t)lroundf(sinf(a) * r);
        if (py < cy - r + 6 && abs(px - cx) < 6)
            continue; // room for the N
        d->setPixel(px, py);
    }
    d->setFont(ArialMT_Plain_10);
    d->setTextAlignment(TEXT_ALIGN_CENTER);
    d->drawString(cx + 1, cy - r - 6, "N");

    const float a = bearingDeg * (float)M_PI / 180.0f;
    const float len = r - 4;
    const int16_t tx = cx + (int16_t)lroundf(sinf(a) * len), ty = cy - (int16_t)lroundf(cosf(a) * len);
    d->drawLine(cx, cy, tx, ty);
    for (float side : {150.0f, -150.0f}) {
        const float b = a + side * (float)M_PI / 180.0f;
        d->drawLine(tx, ty, tx + (int16_t)lroundf(sinf(b) * 6), ty - (int16_t)lroundf(cosf(b) * 6));
    }
    d->fillCircle(cx, cy, 1);
}

void drawCentered2(OLEDDisplay *d, int16_t x, int16_t y, const char *a, const char *b)
{
    d->setFont(ArialMT_Plain_10);
    d->setTextAlignment(TEXT_ALIGN_CENTER);
    d->drawString(x + W / 2, y + 24, a);
    if (b)
        d->drawString(x + W / 2, y + 38, b);
}

void banner(const char *text)
{
    screen->showSimpleBanner(text, 1500);
}

// ======================================================================= data models

/// A conversation: one channel, or the direct messages with one node.
struct Conv {
    bool dm;
    uint32_t peer; // node, for a DM
    uint8_t chan;  // channel, for a channel
    size_t lastIndex;
    uint16_t count;
};
std::vector<Conv> convs;

bool belongs(const StoredMessage &m, const Conv &c)
{
    if (c.dm) {
        if (m.type != MessageType::DM_TO_US)
            return false;
        const uint32_t peer = (m.sender == nodeDB->getNodeNum()) ? m.dest : m.sender;
        return peer == c.peer;
    }
    return m.type == MessageType::BROADCAST && m.channelIndex == c.chan;
}

void buildConvs()
{
    convs.clear();
    const auto &msgs = messageStore.getMessages();
    for (size_t i = 0; i < msgs.size(); i++) {
        const StoredMessage &m = msgs[i];
        if (!messageStore.isMessageVisible(m))
            continue;
        Conv key{m.type == MessageType::DM_TO_US, 0, m.channelIndex, i, 1};
        if (key.dm)
            key.peer = (m.sender == nodeDB->getNodeNum()) ? m.dest : m.sender;
        bool found = false;
        for (auto &c : convs)
            if (belongs(m, c)) {
                c.lastIndex = i;
                c.count++;
                found = true;
                break;
            }
        if (!found)
            convs.push_back(key);
    }
    std::sort(convs.begin(), convs.end(), [](const Conv &a, const Conv &b) { return a.lastIndex > b.lastIndex; });
}

void convTitle(const Conv &c, char *out, size_t n)
{
    if (c.dm)
        snprintf(out, n, "%s", nodeName(c.peer));
    else
        snprintf(out, n, "#%s", channels.getName(c.chan));
}

/// Messages of a conversation, oldest first.
std::vector<const StoredMessage *> threadMessages(const Conv &c)
{
    std::vector<const StoredMessage *> out;
    for (const auto &m : messageStore.getMessages())
        if (messageStore.isMessageVisible(m) && belongs(m, c))
            out.push_back(&m);
    return out;
}

const StoredMessage *lastReceived()
{
    const auto &msgs = messageStore.getMessages();
    const NodeNum me = nodeDB->getNodeNum();
    for (auto it = msgs.rbegin(); it != msgs.rend(); ++it)
        if (it->sender != me && messageStore.isMessageVisible(*it))
            return &*it;
    return nullptr;
}

void messageText(const StoredMessage &m, char *out, size_t n)
{
    const size_t len = std::min<size_t>(m.textLength, n - 1);
    memcpy(out, MessageStore::getText(m), len);
    out[len] = '\0';
    for (char *c = out; *c; c++)
        if (*c == '\n' || *c == 7)
            *c = ' ';
}

/// Nodes other than us, most recently heard first.
std::vector<NodeNum> nodeList;
void buildNodeList()
{
    nodeList.clear();
    for (size_t i = 0; i < nodeDB->getNumMeshNodes(); i++) {
        const meshtastic_NodeInfoLite *n = nodeDB->getMeshNodeByIndex(i);
        if (n && n->num != nodeDB->getNodeNum())
            nodeList.push_back(n->num);
    }
    std::sort(nodeList.begin(), nodeList.end(), [](NodeNum a, NodeNum b) {
        const meshtastic_NodeInfoLite *na = nodeDB->getMeshNode(a), *nb = nodeDB->getMeshNode(b);
        return (na ? na->last_heard : 0) > (nb ? nb->last_heard : 0);
    });
}

/// Nodes with a position, closest first (needs our own position).
void buildRadarList()
{
    nodeList.clear();
    meshtastic_PositionLite me;
    if (!ownPosition(me))
        return;
    std::vector<std::pair<float, NodeNum>> v;
    for (size_t i = 0; i < nodeDB->getNumMeshNodes(); i++) {
        const meshtastic_NodeInfoLite *n = nodeDB->getMeshNodeByIndex(i);
        float m, deg;
        if (n && n->num != nodeDB->getNodeNum() && nodeTarget(n->num, me, m, deg))
            v.push_back({m, n->num});
    }
    std::sort(v.begin(), v.end());
    for (auto &e : v)
        nodeList.push_back(e.second);
}

NodeNum closestNode(const meshtastic_PositionLite &me)
{
    NodeNum best = 0;
    float bestM = 0;
    for (size_t i = 0; i < nodeDB->getNumMeshNodes(); i++) {
        const meshtastic_NodeInfoLite *n = nodeDB->getMeshNodeByIndex(i);
        float m, deg;
        if (n && n->num != nodeDB->getNodeNum() && nodeTarget(n->num, me, m, deg) && (!best || m < bestM)) {
            best = n->num;
            bestM = m;
        }
    }
    return best;
}

/// Live waypoints with a position.
std::vector<const meshtastic_Waypoint *> waypointList()
{
    std::vector<const meshtastic_Waypoint *> out;
    for (const auto &e : waypointStore.getWaypoints())
        if (!WaypointStore::isExpired(e) && e.waypoint.has_latitude_i && e.waypoint.has_longitude_i)
            out.push_back(&e.waypoint);
    return out;
}

const meshtastic_Waypoint *currentWaypoint()
{
    const auto list = waypointList();
    if (list.empty())
        return nullptr;
    for (auto *w : list)
        if (w->id == waypointTarget)
            return w;
    return list.back(); // the newest
}

// ======================================================================= actions

void sendText(NodeNum dest, uint8_t chan, const char *text)
{
    meshtastic_MeshPacket *p = router->allocForSending();
    if (!p)
        return;
    p->to = dest;
    p->channel = chan;
    p->want_ack = true;
    p->decoded.portnum = meshtastic_PortNum_TEXT_MESSAGE_APP;
    p->decoded.dest = dest;
    if (dest != NODENUM_BROADCAST) {
        const meshtastic_NodeInfoLite *n = nodeDB->getMeshNode(dest);
        if (n && nodeInfoLiteHasUser(n) && n->public_key.size == 32) {
            p->pki_encrypted = true;
            p->channel = 0;
        }
    }
    const size_t len = std::min<size_t>(strlen(text), sizeof(p->decoded.payload.bytes));
    memcpy(p->decoded.payload.bytes, text, len);
    p->decoded.payload.size = len;

    // keep our own copy, as the stock compose screen does
    StoredMessage sm;
    const uint32_t now = getValidTime(RTCQuality::RTCQualityDevice, true);
    sm.timestamp = now ? now : Time::getUptimeSecs();
    sm.isBootRelative = (now == 0);
    sm.sender = nodeDB->getNodeNum();
    sm.channelIndex = chan;
    const size_t storeLen = strnlen(text, MAX_MESSAGE_SIZE - 1);
    sm.textOffset = MessageStore::storeText(text, storeLen);
    sm.textLength = storeLen;
    sm.dest = dest;
    sm.type = (dest == NODENUM_BROADCAST) ? MessageType::BROADCAST : MessageType::DM_TO_US;
    sm.ackStatus = AckStatus::NONE;

    service->sendToMesh(p, RX_SRC_LOCAL, true);
    messageStore.addLiveMessage(std::move(sm));
    seenMessages = messageStore.getMessages().size();
    banner("Enviado");
}

void saveUiConfig()
{
    nodeDB->saveProto("/prefs/uiconfig.proto", meshtastic_DeviceUIConfig_size, &meshtastic_DeviceUIConfig_msg, &uiconfig);
}

const char *brightnessName()
{
    return uiconfig.screen_brightness >= 200 ? "Alto" : uiconfig.screen_brightness >= 100 ? "Medio" : "Bajo";
}

// ======================================================================= strip and lists

/// Yellow strip of a face: title, unread envelope, battery and the face marks.
void drawFaceStrip(OLEDDisplay *d, int16_t x, int16_t y)
{
    d->setFont(ArialMT_Plain_10);
    int16_t right = x + W;

    if (powerStatus && powerStatus->getHasBattery()) {
        const uint8_t pct = powerStatus->getBatteryChargePercent();
        const int16_t bx = right - 11, by = y + 3;
        d->drawRect(bx, by, 10, 7);
        d->fillRect(bx + 10, by + 2, 1, 3);
        d->fillRect(bx + 2, by + 2, std::max(1, (int)lroundf(6.0f * pct / 100.0f)), 3);
        char p[8];
        snprintf(p, sizeof(p), "%u%%", pct);
        d->setTextAlignment(TEXT_ALIGN_RIGHT);
        d->drawString(bx - 2, y, p);
        right = bx - 3 - d->getStringWidth(p);
    } else if (powerStatus && powerStatus->getHasUSB()) {
        d->setTextAlignment(TEXT_ALIGN_RIGHT);
        d->drawString(right, y, "USB");
        right -= d->getStringWidth("USB") + 3;
    }

    if (graphics::hasUnreadMessage) {
        const int16_t ex = right - 10, ey = y + 3;
        d->drawRect(ex, ey, 9, 7);
        d->drawLine(ex, ey, ex + 4, ey + 3);
        d->drawLine(ex + 8, ey, ex + 4, ey + 3);
        right = ex - 3;
    }

    char title[24];
    fitText(d, FACE_TITLES[face], title, sizeof(title), right - x - 2);
    d->setTextAlignment(TEXT_ALIGN_LEFT);
    d->drawString(x, y, title);

    const int16_t gap = 5, total = (FACE_COUNT - 1) * gap + 6, x0 = x + W / 2 - total / 2;
    for (uint8_t k = 0; k < FACE_COUNT; k++) {
        const int16_t px = x0 + k * gap + (k > face ? 4 : 0);
        d->fillRect(px, y + 14, k == face ? 6 : 2, 2);
    }
}

/// Yellow strip inside a face: title on the left, position (n/N) on the right.
void drawInsideStrip(OLEDDisplay *d, int16_t x, int16_t y, const char *title, int pos, int count)
{
    d->setFont(ArialMT_Plain_10);
    char right[12] = "";
    if (count > 0)
        snprintf(right, sizeof(right), "%d/%d", pos + 1, count);
    d->setTextAlignment(TEXT_ALIGN_RIGHT);
    d->drawString(x + W, y, right);
    char t[32];
    fitText(d, title, t, sizeof(t), W - d->getStringWidth(right) - 6);
    d->setTextAlignment(TEXT_ALIGN_LEFT);
    d->drawString(x, y, t);
}

/// Fills the left and right text of row i.
typedef void (*RowFn)(int i, char *left, char *right);

void drawList(OLEDDisplay *d, int16_t x, int16_t y, Level &lv, int count, RowFn row, int16_t y0 = BLUE_TOP, int visible = 4)
{
    if (count == 0)
        return;
    lv.sel = std::max<int16_t>(0, std::min<int16_t>(lv.sel, count - 1));
    if (lv.sel < lv.top)
        lv.top = lv.sel;
    if (lv.sel >= lv.top + visible)
        lv.top = lv.sel - visible + 1;
    const bool bar = count > visible;
    const int16_t rightEdge = x + (bar ? W - 4 : W);
    d->setFont(ArialMT_Plain_10);
    for (int r = 0; r < visible; r++) {
        const int i = lv.top + r;
        if (i >= count)
            break;
        const int16_t ry = y + y0 + r * ROW_H;
        const bool sel = (i == lv.sel);
        char left[48] = "", rightText[24] = "";
        row(i, left, rightText);
        if (sel) {
            d->fillRect(x, ry, rightEdge - x, ROW_H);
            d->setColor(BLACK);
        }
        d->setTextAlignment(TEXT_ALIGN_RIGHT);
        d->drawString(rightEdge - 2, ry - 1, rightText);
        char fitted[48];
        fitText(d, left, fitted, sizeof(fitted), rightEdge - x - 6 - (rightText[0] ? d->getStringWidth(rightText) + 4 : 0));
        d->setTextAlignment(TEXT_ALIGN_LEFT);
        d->drawString(x + 2, ry - 1, fitted);
        d->setColor(WHITE);
    }
    if (bar) {
        const int16_t top = y + y0, h = visible * ROW_H;
        for (int16_t j = 0; j < h; j += 2)
            d->setPixel(x + W - 2, top + j);
        const int16_t th = std::max<int16_t>(4, h * visible / count);
        const int16_t ty = top + (h - th) * lv.top / std::max(1, count - visible);
        d->fillRect(x + W - 3, ty, 3, th);
    }
}

// ======================================================================= faces

void drawInicio(OLEDDisplay *d, int16_t x, int16_t y)
{
    const uint32_t now = getValidTime(RTCQuality::RTCQualityDevice, true); // local time
    d->setTextAlignment(TEXT_ALIGN_CENTER);
    if (!now) {
        d->setFont(ArialMT_Plain_24);
        d->drawString(x + W / 2, y + 17, "--:--");
        d->setFont(ArialMT_Plain_10);
        d->drawString(x + W / 2, y + 49, "sin hora todavía");
        return;
    }
    const time_t t = now;
    struct tm tm;
    gmtime_r(&t, &tm); // `now` is already shifted to local time
    char buf[24];
    snprintf(buf, sizeof(buf), "%02d:%02d", tm.tm_hour, tm.tm_min);
    d->setFont(ArialMT_Plain_24);
    d->drawString(x + W / 2, y + 17, buf);
    snprintf(buf, sizeof(buf), "%s %d %s", DIAS[tm.tm_wday], tm.tm_mday, MESES[tm.tm_mon]);
    d->setFont(ArialMT_Plain_10);
    d->drawString(x + W / 2, y + 49, buf);
}

void drawMensajes(OLEDDisplay *d, int16_t x, int16_t y)
{
    d->setFont(ArialMT_Plain_10);
    const StoredMessage *m = lastReceived();
    if (!m)
        return drawCentered2(d, x, y, "Sin mensajes", "Pulsá para escribir");

    char ago[12], who[40], text[MAX_MESSAGE_SIZE + 1], lines[2][64];
    agoText(messageAge(*m), ago, sizeof(ago));
    d->setTextAlignment(TEXT_ALIGN_RIGHT);
    d->drawString(x + W, y + BLUE_TOP - 1, ago);
    fitText(d, nodeName(m->sender), who, sizeof(who), W - d->getStringWidth(ago) - 6);
    d->setTextAlignment(TEXT_ALIGN_LEFT);
    d->drawString(x, y + BLUE_TOP - 1, who);

    messageText(*m, text, sizeof(text));
    const int n = wrapText(d, text, lines, 2, W - 1);
    for (int i = 0; i < n; i++)
        d->drawString(x, y + 27 + i * 11, lines[i]);

    dottedLine(d, x, y + 51);
    char where[32];
    if (m->type == MessageType::DM_TO_US)
        snprintf(where, sizeof(where), "Directo");
    else
        snprintf(where, sizeof(where), "#%s", channels.getName(m->channelIndex));
    d->drawString(x, y + 52, where);
    if (graphics::hasUnreadMessage)
        tag(d, x + W, y + 52, "NUEVO");
}

void drawNodos(OLEDDisplay *d, int16_t x, int16_t y)
{
    const size_t total = nodeDB->getNumMeshNodes() > 0 ? nodeDB->getNumMeshNodes() - 1 : 0; // without us
    size_t online = nodeDB->getNumOnlineMeshNodes(true);
    if (online > total)
        online = total;
    char buf[40];
    snprintf(buf, sizeof(buf), "%u", (unsigned)online);
    d->setFont(ArialMT_Plain_24);
    d->setTextAlignment(TEXT_ALIGN_LEFT);
    d->drawString(x, y + BLUE_TOP, buf);
    const int16_t tx = x + d->getStringWidth(buf) + 6;
    d->setFont(ArialMT_Plain_10);
    d->drawString(tx, y + 19, online == 1 ? "activo" : "activos");
    snprintf(buf, sizeof(buf), "de %u", (unsigned)total);
    d->drawString(tx, y + 30, buf);

    const meshtastic_NodeInfoLite *last = nullptr;
    for (size_t i = 0; i < nodeDB->getNumMeshNodes(); i++) {
        const meshtastic_NodeInfoLite *n = nodeDB->getMeshNodeByIndex(i);
        if (n && n->num != nodeDB->getNodeNum() && n->last_heard && (!last || n->last_heard > last->last_heard))
            last = n;
    }
    dottedLine(d, x, y + 48);
    if (!last)
        return;
    char ago[12], who[40];
    agoText(sinceLastSeen(last), ago, sizeof(ago));
    d->setTextAlignment(TEXT_ALIGN_RIGHT);
    d->drawString(x + W, y + 50, ago);
    fitText(d, nodeName(last), who, sizeof(who), W - d->getStringWidth(ago) - 6);
    d->setTextAlignment(TEXT_ALIGN_LEFT);
    d->drawString(x, y + 50, who);
}

/// Compass on the left; name, distance, heading and a note on the right.
void drawTarget(OLEDDisplay *d, int16_t x, int16_t y, const char *name, float meters, float bearingDeg, const char *note)
{
    compass(d, x + 23, y + 41, 20, bearingDeg);
    const int16_t cx = x + 50, cw = W - 50;
    char buf[40];
    d->setFont(ArialMT_Plain_10);
    d->setTextAlignment(TEXT_ALIGN_LEFT);
    fitText(d, name, buf, sizeof(buf), cw);
    d->drawString(cx, y + BLUE_TOP - 1, buf);
    distanceText(meters, buf, sizeof(buf));
    d->setFont(ArialMT_Plain_16);
    d->drawString(cx, y + 27, buf);
    d->setFont(ArialMT_Plain_10);
    snprintf(buf, sizeof(buf), "%d° %s", (int)lroundf(bearingDeg), rumbo(bearingDeg));
    d->drawString(cx, y + 43, buf);
    if (note) {
        fitText(d, note, buf, sizeof(buf), cw);
        d->drawString(cx, y + 53, buf);
    }
}

void drawRadar(OLEDDisplay *d, int16_t x, int16_t y)
{
    meshtastic_PositionLite me;
    if (!ownPosition(me))
        return drawCentered2(d, x, y, "Sin posición propia", "Falta GPS o el celu");

    NodeNum target = radarTarget;
    float m, deg;
    if (!target || !nodeTarget(target, me, m, deg)) {
        target = closestNode(me);
        if (!target || !nodeTarget(target, me, m, deg))
            return drawCentered2(d, x, y, "Ningún nodo", "con posición");
    }
    char note[24];
    if (target == radarTarget) {
        char ago[12];
        agoText(sinceLastSeen(nodeDB->getMeshNode(target)), ago, sizeof(ago));
        snprintf(note, sizeof(note), "hace %s", ago);
    } else {
        snprintf(note, sizeof(note), "el más cercano");
    }
    drawTarget(d, x, y, nodeName(target), m, deg, note);
}

void drawWaypoints(OLEDDisplay *d, int16_t x, int16_t y)
{
    const meshtastic_Waypoint *wp = currentWaypoint();
    if (!wp)
        return drawCentered2(d, x, y, "Sin waypoints", "Llegan desde la app");
    meshtastic_PositionLite me;
    if (!ownPosition(me))
        return drawCentered2(d, x, y, wp->name[0] ? wp->name : "Waypoint", "Sin posición propia");
    float m, deg;
    measure(me, wp->latitude_i, wp->longitude_i, m, deg);
    drawTarget(d, x, y, wp->name[0] ? wp->name : "Waypoint", m, deg, nullptr);
}

void drawGps(OLEDDisplay *d, int16_t x, int16_t y)
{
    if (!gps || config.position.gps_mode != meshtastic_Config_PositionConfig_GpsMode_ENABLED)
        return drawCentered2(d, x, y, "GPS apagado", "Pulsá para prenderlo");
    if (!gpsStatus || !gpsStatus->getIsConnected())
        return drawCentered2(d, x, y, "Buscando el GPS...", nullptr);

    char buf[32];
    snprintf(buf, sizeof(buf), "%u", (unsigned)gpsStatus->getNumSatellites());
    d->setFont(ArialMT_Plain_24);
    d->setTextAlignment(TEXT_ALIGN_LEFT);
    d->drawString(x, y + BLUE_TOP, buf);
    const int16_t tx = x + d->getStringWidth(buf) + 6;
    d->setFont(ArialMT_Plain_10);
    d->drawString(tx, y + 19, "satélites");
    d->drawString(tx, y + 30, gpsStatus->getHasLock() ? "con posición" : "sin posición");
    dottedLine(d, x, y + 48);
    if (gpsStatus->getHasLock()) {
        snprintf(buf, sizeof(buf), "Altura %ld m", (long)gpsStatus->getAltitude());
        d->drawString(x, y + 50, buf);
        snprintf(buf, sizeof(buf), "PDOP %.1f", gpsStatus->getDOP() / 100.0f);
        commaDecimal(buf);
        d->setTextAlignment(TEXT_ALIGN_RIGHT);
        d->drawString(x + W, y + 50, buf);
    }
}

void drawEquipo(OLEDDisplay *d, int16_t x, int16_t y)
{
    char rows[4][2][24];
    snprintf(rows[0][0], 24, "Batería");
    if (powerStatus && powerStatus->getHasBattery())
        snprintf(rows[0][1], 24, "%.2f V  %u%%", powerStatus->getBatteryVoltageMv() / 1000.0f,
                 powerStatus->getBatteryChargePercent());
    else
        snprintf(rows[0][1], 24, "sin batería");
    snprintf(rows[1][0], 24, "Uso del canal");
    snprintf(rows[1][1], 24, "%.1f%%", airTime ? airTime->channelUtilizationPercent() : 0.0f);
    snprintf(rows[2][0], 24, "Aire TX");
    snprintf(rows[2][1], 24, "%.1f%%", airTime ? airTime->utilizationTXPercent() : 0.0f);
    snprintf(rows[3][0], 24, "Calandria");
    snprintf(rows[3][1], 24, "%s", CALANDRIA_VERSION);
    d->setFont(ArialMT_Plain_10);
    for (int i = 0; i < 4; i++) {
        if (i < 3)
            commaDecimal(rows[i][1]);
        d->setTextAlignment(TEXT_ALIGN_LEFT);
        d->drawString(x, y + 15 + i * 12, rows[i][0]);
        d->setTextAlignment(TEXT_ALIGN_RIGHT);
        d->drawString(x + W, y + 15 + i * 12, rows[i][1]);
    }
}

void drawFace(OLEDDisplay *d, int16_t x, int16_t y)
{
    drawFaceStrip(d, x, y);
    switch (face) {
    case INICIO:
        return drawInicio(d, x, y);
    case MENSAJES:
        return drawMensajes(d, x, y);
    case NODOS:
        return drawNodos(d, x, y);
    case RADAR:
        return drawRadar(d, x, y);
    case WAYPOINTS:
        return drawWaypoints(d, x, y);
    case GPS_FACE:
        return drawGps(d, x, y);
    default:
        return drawEquipo(d, x, y);
    }
}

// ======================================================================= inside screens

void rowConv(int i, char *l, char *r)
{
    const Conv &c = convs[i];
    convTitle(c, l, 48);
    agoText(messageAge(messageStore.getMessages()[c.lastIndex]), r, 24);
}

void drawConvs(OLEDDisplay *d, int16_t x, int16_t y, Level &lv)
{
    buildConvs();
    drawInsideStrip(d, x, y, "Mensajes", lv.sel, convs.size() + 1);
    // the first row writes to the main channel
    static const auto row = [](int i, char *l, char *r) {
        if (i == 0) {
            snprintf(l, 48, "Escribir a #%s", channels.getName(0));
            return;
        }
        rowConv(i - 1, l, r);
    };
    drawList(d, x, y, lv, convs.size() + 1, row);
}

void drawThread(OLEDDisplay *d, int16_t x, int16_t y, Level &lv)
{
    buildConvs();
    if (lv.arg >= convs.size())
        return pop();
    const Conv &c = convs[lv.arg];
    const auto msgs = threadMessages(c);
    if (msgs.empty())
        return pop();
    lv.sel = std::max<int16_t>(0, std::min<int16_t>(lv.sel, msgs.size() - 1));
    char title[40];
    convTitle(c, title, sizeof(title));
    drawInsideStrip(d, x, y, title, lv.sel, msgs.size());

    const StoredMessage &m = *msgs[lv.sel];
    char ago[12], who[40], text[MAX_MESSAGE_SIZE + 1], lines[3][64];
    d->setFont(ArialMT_Plain_10);
    agoText(messageAge(m), ago, sizeof(ago));
    const bool mine = m.sender == nodeDB->getNodeNum();
    if (mine && m.ackStatus == AckStatus::ACKED)
        snprintf(ago + strlen(ago), sizeof(ago) - strlen(ago), " ok");
    d->setTextAlignment(TEXT_ALIGN_RIGHT);
    d->drawString(x + W, y + BLUE_TOP - 1, ago);
    fitText(d, mine ? "Yo" : nodeName(m.sender), who, sizeof(who), W - d->getStringWidth(ago) - 6);
    d->setTextAlignment(TEXT_ALIGN_LEFT);
    d->drawString(x, y + BLUE_TOP - 1, who);
    dottedLine(d, x, y + 28);
    messageText(m, text, sizeof(text));
    const int n = wrapText(d, text, lines, 3, W - 1);
    for (int i = 0; i < n; i++)
        d->drawString(x, y + 29 + i * 11, lines[i]);
}

void drawReply(OLEDDisplay *d, int16_t x, int16_t y, Level &lv)
{
    char title[40];
    if (lv.arg == NODENUM_BROADCAST)
        snprintf(title, sizeof(title), "A #%s", channels.getName(lv.chan));
    else
        snprintf(title, sizeof(title), "A %s", nodeName(lv.arg));
    drawInsideStrip(d, x, y, title, lv.sel, QUICK_COUNT);
    static const auto row = [](int i, char *l, char *) { snprintf(l, 48, "%s", QUICK[i]); };
    drawList(d, x, y, lv, QUICK_COUNT, row);
}

void rowNode(int i, char *l, char *r)
{
    const meshtastic_NodeInfoLite *n = nodeDB->getMeshNode(nodeList[i]);
    snprintf(l, 48, "%s", nodeName(n));
    char ago[12];
    agoText(n ? sinceLastSeen(n) : 0, ago, sizeof(ago));
    if (n && n->has_hops_away && n->hops_away > 0)
        snprintf(r, 24, "%us %s", n->hops_away, ago);
    else
        snprintf(r, 24, "d %s", ago);
}

void drawNodes(OLEDDisplay *d, int16_t x, int16_t y, Level &lv)
{
    drawInsideStrip(d, x, y, "Nodos", lv.sel, nodeList.size());
    if (nodeList.empty())
        return drawCentered2(d, x, y, "Todavía no", "escuchamos nodos");
    drawList(d, x, y, lv, nodeList.size(), rowNode);
}

NodeNum cardNode; // the node of the open card, for its rows
void rowNodeAction(int i, char *l, char *r)
{
    snprintf(l, 48, "%s", NODE_ACTIONS[i]);
    if (i == 3)
        snprintf(r, 24, "%s", nodeDB->isFavorite(cardNode) ? "Sí" : "No");
}

void drawNode(OLEDDisplay *d, int16_t x, int16_t y, Level &lv)
{
    cardNode = lv.arg;
    const meshtastic_NodeInfoLite *n = nodeDB->getMeshNode(cardNode);
    if (!n)
        return pop();
    char buf[48], ago[12];
    agoText(sinceLastSeen(n), ago, sizeof(ago));
    snprintf(buf, sizeof(buf), "%s", nodeName(n));
    drawInsideStrip(d, x, y, buf, -1, 0);
    d->setFont(ArialMT_Plain_10);

    // line 1: where it is and when we heard it
    meshtastic_PositionLite me;
    float m, deg;
    if (ownPosition(me) && nodeTarget(cardNode, me, m, deg)) {
        char dist[16];
        distanceText(m, dist, sizeof(dist));
        snprintf(buf, sizeof(buf), "%s al %s", dist, rumbo(deg));
    } else {
        snprintf(buf, sizeof(buf), "sin posición");
    }
    d->setTextAlignment(TEXT_ALIGN_LEFT);
    d->drawString(x, y + BLUE_TOP - 1, buf);
    snprintf(buf, sizeof(buf), "hace %s", ago);
    d->setTextAlignment(TEXT_ALIGN_RIGHT);
    d->drawString(x + W, y + BLUE_TOP - 1, buf);

    // line 2: how it reaches us
    if (n->has_hops_away && n->hops_away > 0)
        snprintf(buf, sizeof(buf), "%u saltos", n->hops_away);
    else
        snprintf(buf, sizeof(buf), "directo · SNR %.1f dB", n->snr);
    commaDecimal(buf);
    d->setTextAlignment(TEXT_ALIGN_LEFT);
    d->drawString(x, y + 26, buf);

    dottedLine(d, x, y + 39);
    drawList(d, x, y, lv, NODE_ACTION_COUNT, rowNodeAction, 40, 2);
}

void rowRadarPick(int i, char *l, char *r)
{
    if (i == 0) {
        snprintf(l, 48, "El más cercano");
        return;
    }
    snprintf(l, 48, "%s", nodeName(nodeList[i - 1]));
    meshtastic_PositionLite me;
    float m, deg;
    if (ownPosition(me) && nodeTarget(nodeList[i - 1], me, m, deg))
        distanceText(m, r, 24);
}

void drawRadarPick(OLEDDisplay *d, int16_t x, int16_t y, Level &lv)
{
    drawInsideStrip(d, x, y, "Radar a...", lv.sel, nodeList.size() + 1);
    drawList(d, x, y, lv, nodeList.size() + 1, rowRadarPick);
}

void rowWaypoint(int i, char *l, char *r)
{
    if (i == 0) {
        snprintf(l, 48, "El más nuevo");
        return;
    }
    const auto list = waypointList();
    if (i - 1 >= (int)list.size())
        return;
    const meshtastic_Waypoint *w = list[list.size() - i]; // newest first
    snprintf(l, 48, "%s", w->name[0] ? w->name : "Waypoint");
    meshtastic_PositionLite me;
    float m, deg;
    if (ownPosition(me)) {
        measure(me, w->latitude_i, w->longitude_i, m, deg);
        distanceText(m, r, 24);
    }
}

void drawWaypointPick(OLEDDisplay *d, int16_t x, int16_t y, Level &lv)
{
    const int count = waypointList().size() + 1;
    drawInsideStrip(d, x, y, "Waypoints", lv.sel, count);
    drawList(d, x, y, lv, count, rowWaypoint);
}

void rowGps(int i, char *l, char *r)
{
    if (i == 0) {
        snprintf(l, 48, "GPS");
        snprintf(r, 24, "%s",
                 config.position.gps_mode == meshtastic_Config_PositionConfig_GpsMode_ENABLED ? "Prendido" : "Apagado");
    } else {
        snprintf(l, 48, "Mandar mi posición");
    }
}

void drawGpsOpts(OLEDDisplay *d, int16_t x, int16_t y, Level &lv)
{
    drawInsideStrip(d, x, y, "GPS", lv.sel, 2);
    drawList(d, x, y, lv, 2, rowGps);
}

void rowEquipo(int i, char *l, char *r)
{
    snprintf(l, 48, "%s", EQUIPO_ROWS[i]);
    if (i == 0)
        snprintf(r, 24, "%s", brightnessName());
    else if (i == 1)
        snprintf(r, 24, "%s", config.bluetooth.enabled ? "Sí" : "No");
}

void drawEquipoOpts(OLEDDisplay *d, int16_t x, int16_t y, Level &lv)
{
    drawInsideStrip(d, x, y, "Equipo", lv.sel, EQUIPO_COUNT);
    drawList(d, x, y, lv, EQUIPO_COUNT, rowEquipo);
}

void drawConfirmOff(OLEDDisplay *d, int16_t x, int16_t y, Level &lv)
{
    drawInsideStrip(d, x, y, "Apagar", -1, 0);
    d->setFont(ArialMT_Plain_10);
    d->setTextAlignment(TEXT_ALIGN_LEFT);
    d->drawString(x, y + BLUE_TOP, "¿Apagar el equipo?");
    dottedLine(d, x, y + 39);
    static const auto row = [](int i, char *l, char *) { snprintf(l, 48, "%s", i == 0 ? "No, volver" : "Sí, apagar"); };
    drawList(d, x, y, lv, 2, row, 40, 2);
}

// ======================================================================= presses

void pressFace()
{
    switch (face) {
    case INICIO:
        push(REPLY, 0, NODENUM_BROADCAST, 0);
        break;
    case MENSAJES:
        graphics::hasUnreadMessage = false;
        buildConvs();
        push(CONVS, convs.empty() ? 0 : 1);
        break;
    case NODOS:
        buildNodeList();
        push(NODES);
        break;
    case RADAR:
        buildRadarList();
        push(RADAR_PICK);
        break;
    case WAYPOINTS:
        push(WPT_PICK);
        break;
    case GPS_FACE:
        push(GPS_OPTS);
        break;
    default:
        push(EQUIPO_OPTS);
        break;
    }
}

void pressInside(Level &lv)
{
    switch (lv.kind) {
    case CONVS:
        if (lv.sel == 0)
            push(REPLY, 0, NODENUM_BROADCAST, 0);
        else if (lv.sel - 1 < (int)convs.size())
            push(THREAD, threadMessages(convs[lv.sel - 1]).size() - 1, lv.sel - 1);
        break;
    case THREAD: {
        if (lv.arg >= convs.size())
            break;
        const Conv &c = convs[lv.arg];
        push(REPLY, 0, c.dm ? c.peer : NODENUM_BROADCAST, c.dm ? 0 : c.chan);
        break;
    }
    case REPLY:
        if (lv.sel == QUICK_COUNT - 1) {
            // free text goes through the stock on-screen keyboard
            const NodeNum dest = lv.arg;
            const uint8_t chan = lv.chan;
            pop();
            if (cannedMessageModule)
                cannedMessageModule->LaunchFreetextWithDestination(dest, chan);
        } else {
            sendText(lv.arg, lv.chan, QUICK[lv.sel]);
            pop();
        }
        break;
    case NODES:
        if (lv.sel < (int)nodeList.size())
            push(NODE, 0, nodeList[lv.sel]);
        break;
    case NODE:
        switch (lv.sel) {
        case 0: {
            const meshtastic_NodeInfoLite *n = nodeDB->getMeshNode(lv.arg);
            push(REPLY, 0, lv.arg, n ? n->channel : 0);
            break;
        }
        case 1:
            if (traceRouteModule)
                traceRouteModule->launch(lv.arg);
            break;
        case 2:
            radarTarget = lv.arg;
            depth = 0;
            face = RADAR;
            break;
        default:
            nodeDB->set_favorite(!nodeDB->isFavorite(lv.arg), lv.arg);
            break;
        }
        break;
    case RADAR_PICK:
        radarTarget = (lv.sel == 0 || lv.sel - 1 >= (int)nodeList.size()) ? 0 : nodeList[lv.sel - 1];
        pop();
        break;
    case WPT_PICK: {
        const auto list = waypointList();
        waypointTarget = (lv.sel == 0 || lv.sel - 1 >= (int)list.size()) ? 0 : list[list.size() - lv.sel]->id;
        pop();
        break;
    }
    case GPS_OPTS:
        if (lv.sel == 0) {
            if (!gps)
                break;
            const bool on = config.position.gps_mode != meshtastic_Config_PositionConfig_GpsMode_ENABLED;
            config.position.gps_mode =
                on ? meshtastic_Config_PositionConfig_GpsMode_ENABLED : meshtastic_Config_PositionConfig_GpsMode_DISABLED;
            if (on)
                gps->enable();
            else
                gps->disable();
            service->reloadConfig(SEGMENT_CONFIG);
        } else if (positionModule) {
            positionModule->sendOurPosition();
            banner("Posición enviada");
        }
        break;
    case EQUIPO_OPTS:
        switch (lv.sel) {
        case 0:
            uiconfig.screen_brightness =
                uiconfig.screen_brightness >= 200 ? 40 : uiconfig.screen_brightness >= 100 ? 255 : 128; // Alto>Bajo>Medio>Alto
            screen->getDisplayDevice()->setBrightness(uiconfig.screen_brightness);
            saveUiConfig();
            break;
        case 1:
            config.bluetooth.enabled = !config.bluetooth.enabled;
            nodeDB->saveToDisk(SEGMENT_CONFIG);
            banner("Reiniciando...");
            rebootAtMsec = Time::timerEndsAtMillis(DEFAULT_REBOOT_SECONDS * 1000);
            break;
        case 2:
            graphics::menuHandler::systemBaseMenu();
            break;
        case 3:
            banner("Reiniciando...");
            rebootAtMsec = Time::timerEndsAtMillis(DEFAULT_REBOOT_SECONDS * 1000);
            break;
        default:
            push(CONFIRM_OFF);
            break;
        }
        break;
    case CONFIRM_OFF:
        if (lv.sel == 1) {
            InputEvent e = {.inputEvent = (input_broker_event)INPUT_BROKER_SHUTDOWN, .kbchar = 0, .touchX = 0, .touchY = 0};
            inputBroker->injectInputEvent(&e);
        } else {
            pop();
        }
        break;
    default:
        break;
    }
}

} // namespace

// ======================================================================= entry points

void drawFaces(OLEDDisplay *display, OLEDDisplayUiState *state, int16_t x, int16_t y)
{
    (void)state;
    // a message that just arrived brings its face forward, when we are not inside a face
    const size_t count = messageStore.getMessages().size();
    if (count > seenMessages && depth == 0) {
        const StoredMessage *m = lastReceived();
        if (m && &messageStore.getMessages().back() == m)
            face = MENSAJES;
    }
    seenMessages = count;

    display->clear();
    display->setColor(WHITE);
    Level &lv = cur();
    switch (lv.kind) {
    case FACES:
        return drawFace(display, x, y);
    case CONVS:
        return drawConvs(display, x, y, lv);
    case THREAD:
        return drawThread(display, x, y, lv);
    case REPLY:
        return drawReply(display, x, y, lv);
    case NODES:
        return drawNodes(display, x, y, lv);
    case NODE:
        return drawNode(display, x, y, lv);
    case RADAR_PICK:
        return drawRadarPick(display, x, y, lv);
    case WPT_PICK:
        return drawWaypointPick(display, x, y, lv);
    case GPS_OPTS:
        return drawGpsOpts(display, x, y, lv);
    case EQUIPO_OPTS:
        return drawEquipoOpts(display, x, y, lv);
    case CONFIRM_OFF:
        return drawConfirmOff(display, x, y, lv);
    }
}

bool handleFacesInput(const InputEvent *event)
{
    Level &lv = cur();
    const bool next = event->inputEvent == INPUT_BROKER_RIGHT || event->inputEvent == INPUT_BROKER_DOWN;
    const bool prev = event->inputEvent == INPUT_BROKER_LEFT || event->inputEvent == INPUT_BROKER_UP;

    if (next || prev) {
        if (lv.kind == FACES) {
            if (face == MENSAJES)
                graphics::hasUnreadMessage = false; // seen, and now leaving the face
            face = (face + (next ? 1 : FACE_COUNT - 1)) % FACE_COUNT;
        } else {
            lv.sel += next ? 1 : -1; // each screen clamps it when drawing
            if (lv.sel < 0)
                lv.sel = 0;
        }
        return true;
    }
    switch (event->inputEvent) {
    case INPUT_BROKER_SELECT:
        if (lv.kind == FACES)
            pressFace();
        else
            pressInside(lv);
        return true;
    case INPUT_BROKER_SELECT_LONG:
    case INPUT_BROKER_BACK:
        if (depth > 0)
            pop();
        else
            face = INICIO;
        return true;
    default:
        return false;
    }
}

// ======================================================================= boot and trace route

namespace
{
// The Calandria mark, in the units of its SVG (see tools/oled_logo.py)
const int16_t MARK_POINTS[][2] = {{168, 62}, {138, 47}, {124, 53}, {98, 74},  {72, 106}, {28, 156}, {36, 168},
                                  {84, 124}, {120, 120}, {146, 98}, {152, 70}, {108, 96},  {128, 92}};
constexpr int MARK_OUTLINE = 11; // the first 11 points close the outline
const int16_t MARK_EDGES[][4] = {{168, 62, 136, 66}, {138, 47, 136, 66}, {124, 53, 136, 66}, {152, 70, 136, 66},
                                 {98, 74, 136, 66},  {98, 74, 108, 96},  {136, 66, 128, 92}, {152, 70, 128, 92},
                                 {146, 98, 128, 92}, {120, 120, 128, 92}, {108, 96, 128, 92}, {108, 96, 72, 106},
                                 {108, 96, 84, 124}, {108, 96, 120, 120}, {72, 106, 84, 124}, {84, 124, 28, 156},
                                 {108, 96, 136, 66}};
constexpr int MARK_EDGE_COUNT = sizeof(MARK_EDGES) / sizeof(MARK_EDGES[0]);
constexpr int16_t EYE_X = 136, EYE_Y = 66;
uint32_t lastAnimationMs = 0;

struct Seg {
    float x0, y0, x1, y1;
};

/// All the strokes of the mark, outline first, scaled to `h` px tall with its top-left at (ox, oy).
int markSegments(Seg *out, float ox, float oy, float h)
{
    const float s = h / 144.0f;
    auto tx = [&](int16_t v) { return ox + (v - 12) * s; };
    auto ty = [&](int16_t v) { return oy + (v - 34) * s; };
    int n = 0;
    for (int i = 0; i < MARK_OUTLINE; i++) {
        const auto &a = MARK_POINTS[i], &b = MARK_POINTS[(i + 1) % MARK_OUTLINE];
        out[n++] = {tx(a[0]), ty(a[1]), tx(b[0]), ty(b[1])};
    }
    for (int i = 0; i < MARK_EDGE_COUNT; i++)
        out[n++] = {tx(MARK_EDGES[i][0]), ty(MARK_EDGES[i][1]), tx(MARK_EDGES[i][2]), ty(MARK_EDGES[i][3])};
    return n;
}

/// The mark's nodes, plus `fraction` (0-1) of its strokes.
void drawMark(OLEDDisplay *d, float ox, float oy, float h, float fraction)
{
    Seg segs[MARK_OUTLINE + MARK_EDGE_COUNT];
    const int n = markSegments(segs, ox, oy, h);
    float total = 0;
    for (int i = 0; i < n; i++)
        total += hypotf(segs[i].x1 - segs[i].x0, segs[i].y1 - segs[i].y0);
    float left = total * fraction;
    for (int i = 0; i < n && left > 0; i++) {
        const Seg &g = segs[i];
        const float len = hypotf(g.x1 - g.x0, g.y1 - g.y0);
        const float f = len > 0 ? std::min(1.0f, left / len) : 1.0f;
        d->drawLine(lroundf(g.x0), lroundf(g.y0), lroundf(g.x0 + (g.x1 - g.x0) * f), lroundf(g.y0 + (g.y1 - g.y0) * f));
        left -= len;
    }
    const float s = h / 144.0f;
    for (const auto &p : MARK_POINTS)
        d->fillRect(lroundf(ox + (p[0] - 12) * s) - 1, lroundf(oy + (p[1] - 34) * s) - 1, 3, 3);
    const int16_t ex = lroundf(ox + (EYE_X - 12) * s), ey = lroundf(oy + (EYE_Y - 34) * s);
    d->setColor(BLACK);
    d->fillCircle(ex, ey, 3);
    d->setColor(WHITE);
    d->drawCircle(ex, ey, 3);
    d->setPixel(ex, ey);
}
} // namespace

namespace
{
// Contour background of the intro, the same three "hills" as the CalandriApp and Base intros (static/intro.js):
// {x, y as a fraction of the screen, phase, rings}
const float HILLS[3][4] = {{0.26f, 0.25f, 0.4f, 14}, {0.82f, 0.68f, 1.7f, 12}, {0.17f, 0.90f, 2.9f, 8}};
constexpr float RING_STEP = 13.0f;    // px between contour lines
constexpr uint32_t SCAN_MS = 1500;    // the scan line sweeps the blue area in this time
constexpr int16_t HALO_CX = 64, HALO_CY = 39, HALO_RX = 36, HALO_RY = 26; // kept clear around the logo

float easeOut(float t)
{
    return t >= 1 ? 1 : 1 - (1 - t) * (1 - t) * (1 - t);
}

/// Dotted contour rings, only in the blue area, only above `maxY`, never inside the logo's halo.
void drawContours(OLEDDisplay *d, int16_t x, int16_t y, int16_t maxY)
{
    for (const auto &h : HILLS) {
        const float px = h[0] * W, py = h[1] * 64, ph = h[2];
        for (int k = 1; k <= (int)h[3]; k++) {
            const float r = RING_STEP * k;
            const int n = (int)(2 * (float)M_PI * r * 1.2f / 2); // a dot every ~2 px
            for (int i = 0; i < n; i++) {
                const float a = i * 2 * (float)M_PI / n;
                const float rr = r * (1 + 0.10f * sinf(3 * a + ph + k * 0.3f) + 0.05f * sinf(5 * a + ph * 2));
                const int16_t qx = lroundf(px + rr * cosf(a)), qy = lroundf(py + rr * sinf(a) * 1.15f);
                if (qx < 0 || qx >= W || qy < BLUE_TOP || qy > maxY)
                    continue;
                const float ex = (qx - HALO_CX) / (float)HALO_RX, ey = (qy - HALO_CY) / (float)HALO_RY;
                if (ex * ex + ey * ey < 1)
                    continue;
                d->setPixel(x + qx, y + qy);
            }
        }
    }
}
} // namespace

void drawBoot(OLEDDisplay *display, OLEDDisplayUiState *state, int16_t x, int16_t y)
{
    (void)state;
    static uint32_t startMs = 0;
    if (!startMs)
        startMs = millis();
    const uint32_t t = millis() - startMs;
    const bool scanning = t < SCAN_MS;
    if (scanning)
        lastAnimationMs = millis(); // keep the frame rate up while the scan runs

    display->clear();
    display->setColor(WHITE);
    display->setFont(ArialMT_Plain_10);
    display->setTextAlignment(TEXT_ALIGN_CENTER);
    display->drawString(x + W / 2, y, "Powered by Meshtastic®");

    // the relief, revealed from top to bottom by the scan line, then the logo on top
    const int16_t scanY = BLUE_TOP + (int16_t)lroundf((64 - BLUE_TOP) * easeOut(t / (float)SCAN_MS));
    drawContours(display, x, y, scanning ? scanY : 63);
    static const uint8_t xbm[] = USERPREFS_OEM_IMAGE_DATA;
    // same place as the stock OEM screen on a 128x64 panel: the drawing starts at the first blue row
    display->drawXbm(x + (W - USERPREFS_OEM_IMAGE_WIDTH) / 2, y + (64 - USERPREFS_OEM_IMAGE_HEIGHT) / 2 + 2,
                     USERPREFS_OEM_IMAGE_WIDTH, USERPREFS_OEM_IMAGE_HEIGHT, xbm);
    if (scanning) {
        display->setColor(BLACK);
        display->fillRect(x, y + scanY + 1, W, 64 - scanY);
        display->setColor(WHITE);
        display->drawHorizontalLine(x, y + scanY, W);
    }
}

void drawTracing(OLEDDisplay *display, int16_t x, int16_t y, uint32_t node, uint32_t elapsedMs)
{
    lastAnimationMs = millis();
    display->clear();
    display->setColor(WHITE);
    display->setFont(ArialMT_Plain_10);
    char buf[40];
    snprintf(buf, sizeof(buf), "%lu s", (unsigned long)(elapsedMs / 1000));
    display->setTextAlignment(TEXT_ALIGN_RIGHT);
    display->drawString(x + W, y, buf);
    display->setTextAlignment(TEXT_ALIGN_LEFT);
    display->drawString(x, y, "Trazando ruta");

    // the figure draws itself in 6 s, stays whole for 1 s, and starts again
    const uint32_t phase = elapsedMs % 7000;
    drawMark(display, x + 2, y + 18, 44, phase >= 6000 ? 1.0f : phase / 6000.0f);

    const int16_t cx = x + 60, cw = W - 60;
    display->drawString(cx, y + 20, "hacia");
    fitText(display, nodeName(node), buf, sizeof(buf), cw);
    display->drawString(cx, y + 32, buf);
    const int dots = (elapsedMs / 500) % 4;
    snprintf(buf, sizeof(buf), "esperando%.*s", dots, "...");
    display->drawString(cx, y + 48, buf);
}

bool wantsFastFrames()
{
    return lastAnimationMs && millis() - lastAnimationMs < 1000;
}

} // namespace calandria

#endif
