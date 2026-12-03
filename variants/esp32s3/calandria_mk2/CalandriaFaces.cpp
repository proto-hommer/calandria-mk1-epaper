#include "configuration.h"

#if HAS_SCREEN

#include "CalandriaBeacon.h"
#include "CalandriaFaces.h"

#include "GPSStatus.h"
#include "gps/GPS.h"
#include "MessageStore.h"
#include "NodeDB.h"
#include "PowerStatus.h"
#include "UptimeClock.h"
#include "WaypointStore.h"
#include "airtime.h"
#include "gps/GeoCoord.h"
#include "gps/RTC.h"
#include "graphics/Screen.h"
#include "graphics/SharedUIDisplay.h"
#include "graphics/draw/MenuHandler.h"
#include "input/InputBroker.h"
#include "main.h"
#include "mesh/Channels.h"
#include <OLEDDisplayFonts.h>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace calandria
{
namespace
{

enum Face : uint8_t { INICIO, MENSAJES, NODOS, RADAR, WAYPOINTS, GPS_FACE, EQUIPO, FACE_COUNT };
const char *const FACE_TITLES[FACE_COUNT] = {"Calandria", "Mensajes", "Nodos", "Radar", "Waypoints", "GPS", "Equipo"};

constexpr int16_t W = 128;
constexpr int16_t BLUE_TOP = 16; // rows 0-15 are the yellow strip on the bicolor panel

uint8_t face = INICIO;
size_t seenMessages = 0; // messages already known, to jump to Mensajes when a new one arrives

const char *const DIAS[7] = {"dom", "lun", "mar", "mié", "jue", "vie", "sáb"};
const char *const MESES[12] = {"ene", "feb", "mar", "abr", "may", "jun", "jul", "ago", "sep", "oct", "nov", "dic"};
const char *const RUMBOS[8] = {"N", "NE", "E", "SE", "S", "SO", "O", "NO"};

// ---------- small helpers ----------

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

/// Cut a string with "." so it fits in maxW pixels with the current font.
void fitText(OLEDDisplay *d, const char *src, char *out, size_t n, int16_t maxW)
{
    strncpy(out, src, n - 1);
    out[n - 1] = '\0';
    if (d->getStringWidth(out) <= maxW)
        return;
    size_t len = strlen(out);
    while (len > 0) {
        // step back over whole UTF-8 characters
        do {
            len--;
        } while (len > 0 && (out[len] & 0xC0) == 0x80);
        out[len] = '.';
        out[len + 1] = '\0';
        if (d->getStringWidth(out) <= maxW)
            return;
    }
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

/// North-up compass with an arrow to `bearingDeg`, centered at (cx, cy).
void compass(OLEDDisplay *d, int16_t cx, int16_t cy, int16_t r, float bearingDeg)
{
    const int steps = 48;
    for (int i = 0; i < steps; i += 2) {
        const float a = i * 2.0f * (float)M_PI / steps;
        d->setPixel(cx + (int16_t)lroundf(cosf(a) * r), cy + (int16_t)lroundf(sinf(a) * r));
    }
    d->drawLine(cx, cy - r - 2, cx, cy - r + 2);
    d->setFont(ArialMT_Plain_10);
    d->setTextAlignment(TEXT_ALIGN_LEFT);
    d->drawString(cx + 3, cy - r - 4, "N");

    const float a = bearingDeg * (float)M_PI / 180.0f;
    const float len = r - 3;
    const int16_t tx = cx + (int16_t)lroundf(sinf(a) * len), ty = cy - (int16_t)lroundf(cosf(a) * len);
    d->drawLine(cx, cy, tx, ty);
    for (float side : {150.0f, -150.0f}) {
        const float b = a + side * (float)M_PI / 180.0f;
        d->drawLine(tx, ty, tx + (int16_t)lroundf(sinf(b) * 6), ty - (int16_t)lroundf(cosf(b) * 6));
    }
    d->fillCircle(cx, cy, 1);
}

// ---------- the yellow strip ----------

void drawStrip(OLEDDisplay *d, int16_t x, int16_t y)
{
    d->setFont(ArialMT_Plain_10);
    int16_t right = x + W;

    // battery: outline, tip and fill, then the percentage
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

    // envelope when there is something unread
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

    // which face we are on: one long mark among short ones
    const int16_t gap = 5, total = (FACE_COUNT - 1) * gap + 6, x0 = x + W / 2 - total / 2;
    for (uint8_t k = 0; k < FACE_COUNT; k++) {
        const int16_t px = x0 + k * gap + (k > face ? 4 : 0);
        d->fillRect(px, y + 14, k == face ? 6 : 2, 2);
    }
}

// ---------- faces ----------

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

const StoredMessage *lastReceived()
{
    const auto &msgs = messageStore.getMessages();
    const NodeNum me = nodeDB->getNodeNum();
    for (auto it = msgs.rbegin(); it != msgs.rend(); ++it)
        if (it->sender != me && messageStore.isMessageVisible(*it))
            return &*it;
    return nullptr;
}

void drawMensajes(OLEDDisplay *d, int16_t x, int16_t y)
{
    d->setFont(ArialMT_Plain_10);
    const StoredMessage *m = lastReceived();
    if (!m) {
        d->setTextAlignment(TEXT_ALIGN_CENTER);
        d->drawString(x + W / 2, y + 30, "Sin mensajes");
        return;
    }

    char ago[12], who[40];
    const uint32_t now = m->isBootRelative ? Time::getUptimeSecs() : getValidTime(RTCQuality::RTCQualityDevice);
    agoText(now > m->timestamp ? now - m->timestamp : 0, ago, sizeof(ago));
    d->setTextAlignment(TEXT_ALIGN_RIGHT);
    d->drawString(x + W, y + BLUE_TOP, ago);
    fitText(d, nodeName(nodeDB->getMeshNode(m->sender)), who, sizeof(who), W - d->getStringWidth(ago) - 6);
    d->setTextAlignment(TEXT_ALIGN_LEFT);
    d->drawString(x, y + BLUE_TOP, who);

    // the text, wrapped on two lines, the second cut with "."
    char text[MAX_MESSAGE_SIZE + 1];
    const size_t len = std::min<size_t>(m->textLength, MAX_MESSAGE_SIZE);
    memcpy(text, MessageStore::getText(*m), len);
    text[len] = '\0';
    for (char *c = text; *c; c++)
        if (*c == '\n')
            *c = ' ';
    size_t cut = 0, lastSpace = 0;
    char line[MAX_MESSAGE_SIZE + 1];
    for (size_t i = 0; i <= len; i++) {
        if (text[i] == ' ' || text[i] == '\0') {
            memcpy(line, text, i);
            line[i] = '\0';
            if (d->getStringWidth(line) > W - 1)
                break;
            lastSpace = i;
        }
    }
    cut = lastSpace ? lastSpace : std::min<size_t>(len, 20);
    memcpy(line, text, cut);
    line[cut] = '\0';
    d->drawString(x, y + 28, line);
    const char *rest = text + cut;
    while (*rest == ' ')
        rest++;
    if (*rest) {
        fitText(d, rest, line, sizeof(line), W - 1);
        d->drawString(x, y + 39, line);
    }

    dottedLine(d, x, y + 52);
    char where[32];
    if (m->type == MessageType::DM_TO_US)
        snprintf(where, sizeof(where), "Directo");
    else
        snprintf(where, sizeof(where), "#%s", channels.getName(m->channelIndex));
    d->drawString(x, y + 53, where);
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

    // the node heard last
    const meshtastic_NodeInfoLite *last = nullptr;
    for (size_t i = 0; i < nodeDB->getNumMeshNodes(); i++) {
        const meshtastic_NodeInfoLite *n = nodeDB->getMeshNodeByIndex(i);
        if (n && n->num != nodeDB->getNodeNum() && n->last_heard && (!last || n->last_heard > last->last_heard))
            last = n;
    }
    dottedLine(d, x, y + 47);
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

/// Compass on the left, name, distance and heading on the right.
void drawTarget(OLEDDisplay *d, int16_t x, int16_t y, const char *name, float meters, float bearingDeg, const char *note)
{
    compass(d, x + 23, y + 40, 20, bearingDeg);
    const int16_t cx = x + 50, cw = W - 50;
    char buf[40];
    d->setFont(ArialMT_Plain_10);
    d->setTextAlignment(TEXT_ALIGN_LEFT);
    fitText(d, name, buf, sizeof(buf), cw);
    d->drawString(cx, y + BLUE_TOP, buf);
    distanceText(meters, buf, sizeof(buf));
    d->setFont(ArialMT_Plain_16);
    d->drawString(cx, y + 28, buf);
    d->setFont(ArialMT_Plain_10);
    snprintf(buf, sizeof(buf), "%d° %s", (int)lroundf(bearingDeg), rumbo(bearingDeg));
    d->drawString(cx, y + 45, buf);
    if (note) {
        fitText(d, note, buf, sizeof(buf), cw);
        d->drawString(cx, y + 54, buf);
    }
}

void drawCentered2(OLEDDisplay *d, int16_t x, int16_t y, const char *a, const char *b)
{
    d->setFont(ArialMT_Plain_10);
    d->setTextAlignment(TEXT_ALIGN_CENTER);
    d->drawString(x + W / 2, y + 24, a);
    if (b)
        d->drawString(x + W / 2, y + 38, b);
}

void drawRadar(OLEDDisplay *d, int16_t x, int16_t y)
{
    meshtastic_PositionLite me;
    if (!ownPosition(me))
        return drawCentered2(d, x, y, "Sin posición propia", "Falta GPS o el celu");

    const meshtastic_NodeInfoLite *best = nullptr;
    float bestM = 0;
    meshtastic_PositionLite bestPos;
    for (size_t i = 0; i < nodeDB->getNumMeshNodes(); i++) {
        const meshtastic_NodeInfoLite *n = nodeDB->getMeshNodeByIndex(i);
        meshtastic_PositionLite p;
        if (!n || n->num == nodeDB->getNodeNum() || !nodeDB->hasValidPosition(n) || !nodeDB->copyNodePosition(n->num, p))
            continue;
        const float m = GeoCoord::latLongToMeter(DegD(me.latitude_i), DegD(me.longitude_i), DegD(p.latitude_i),
                                                 DegD(p.longitude_i));
        if (!best || m < bestM) {
            best = n;
            bestM = m;
            bestPos = p;
        }
    }
    if (!best)
        return drawCentered2(d, x, y, "Ningún nodo", "con posición");

    float brg = GeoCoord::bearing(DegD(me.latitude_i), DegD(me.longitude_i), DegD(bestPos.latitude_i),
                                  DegD(bestPos.longitude_i)) *
                180.0f / (float)M_PI;
    if (brg < 0)
        brg += 360.0f;
    char ago[12], note[24];
    agoText(sinceLastSeen(best), ago, sizeof(ago));
    snprintf(note, sizeof(note), "más cerca · %s", ago);
    drawTarget(d, x, y, nodeName(best), bestM, brg, note);
}

void drawWaypoints(OLEDDisplay *d, int16_t x, int16_t y)
{
    const meshtastic_Waypoint *wp = nullptr;
    for (const auto &e : waypointStore.getWaypoints())
        if (!WaypointStore::isExpired(e) && e.waypoint.has_latitude_i && e.waypoint.has_longitude_i)
            wp = &e.waypoint; // the newest one wins
    if (!wp)
        return drawCentered2(d, x, y, "Sin waypoints", "Llegan desde la app");

    meshtastic_PositionLite me;
    if (!ownPosition(me))
        return drawCentered2(d, x, y, wp->name[0] ? wp->name : "Waypoint", "Sin posición propia");

    const float m =
        GeoCoord::latLongToMeter(DegD(me.latitude_i), DegD(me.longitude_i), DegD(wp->latitude_i), DegD(wp->longitude_i));
    float brg =
        GeoCoord::bearing(DegD(me.latitude_i), DegD(me.longitude_i), DegD(wp->latitude_i), DegD(wp->longitude_i)) * 180.0f /
        (float)M_PI;
    if (brg < 0)
        brg += 360.0f;
    drawTarget(d, x, y, wp->name[0] ? wp->name : "Waypoint", m, brg, nullptr);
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
    dottedLine(d, x, y + 47);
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

} // namespace

void drawFaces(OLEDDisplay *display, OLEDDisplayUiState *state, int16_t x, int16_t y)
{
    (void)state;
    // a message that just arrived brings its face forward
    const size_t count = messageStore.getMessages().size();
    if (count > seenMessages) {
        const StoredMessage *m = lastReceived();
        if (m && &messageStore.getMessages().back() == m)
            face = MENSAJES;
    }
    seenMessages = count;

    display->clear();
    display->setColor(WHITE);
    drawStrip(display, x, y);
    switch (face) {
    case INICIO:
        drawInicio(display, x, y);
        break;
    case MENSAJES:
        drawMensajes(display, x, y);
        break;
    case NODOS:
        drawNodos(display, x, y);
        break;
    case RADAR:
        drawRadar(display, x, y);
        break;
    case WAYPOINTS:
        drawWaypoints(display, x, y);
        break;
    case GPS_FACE:
        drawGps(display, x, y);
        break;
    default:
        drawEquipo(display, x, y);
        break;
    }
}

bool handleFacesInput(const InputEvent *event)
{
    if (face == MENSAJES && event->inputEvent != INPUT_BROKER_SELECT)
        graphics::hasUnreadMessage = false; // seen, and now leaving the face
    switch (event->inputEvent) {
    case INPUT_BROKER_RIGHT:
    case INPUT_BROKER_DOWN:
        face = (face + 1) % FACE_COUNT;
        return true;
    case INPUT_BROKER_LEFT:
    case INPUT_BROKER_UP:
        face = (face + FACE_COUNT - 1) % FACE_COUNT;
        return true;
    case INPUT_BROKER_SELECT_LONG:
    case INPUT_BROKER_BACK:
        face = INICIO;
        return true;
    case INPUT_BROKER_SELECT:
        // Stage 1: the faces are new, the options inside are still the stock menus for now.
        switch (face) {
        case INICIO:
            graphics::menuHandler::homeBaseMenu();
            break;
        case MENSAJES:
            graphics::hasUnreadMessage = false;
            graphics::menuHandler::textMessageBaseMenu();
            break;
        case GPS_FACE:
            graphics::menuHandler::positionBaseMenu();
            break;
        case EQUIPO:
            graphics::menuHandler::systemBaseMenu();
            break;
        default:
            screen->showSimpleBanner("Opciones: próxima etapa", 1500);
            break;
        }
        return true;
    default:
        return false;
    }
}

} // namespace calandria

#endif
