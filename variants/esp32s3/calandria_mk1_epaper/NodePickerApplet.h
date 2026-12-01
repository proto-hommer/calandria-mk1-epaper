#pragma once

#include "configuration.h"

#ifdef MESHTASTIC_INCLUDE_INKHUD

/*

NODOS: the card itself is the list of nodes ("Últimos oídos"); a node's card is the thing inside it.

  LIST   : every node, last heard first: short name, how long ago, hops, distance and direction (when
           both positions are known). Lost nodes are struck through ("perdido · 2 h"), same rule as
           CalandriApp: a client after 1 h unheard, a ROUTER / ROUTER_LATE after 13 h (they send their
           own info every 12 h). The last row opens the Radar (the 10 nearest).
  CARD   : four boxes (Oído, Enlace, Distancia, Batería) and the actions: Mandarle un mensaje (keyboard /
           canned, MenuApplet::composeTo), Trazar ruta, Rastrearlo (the compass of TrackApplet),
           Pedir datos (NodeInfoAsk.h: our NodeInfo with want_response, so it answers with its own),
           Marcar / Quitar favorito (NodeDB::set_favorite, no admin packet) and Olvidar nodo (removed
           from the NodeDB without a reboot, after a second click).
           A node without NodeInfo (no name, role or key: a DM to it fails "sin su clave") shows its ID
           with "sin ficha", and Pedir datos comes first.
  RESULT : Trazar ruta. A traceroute (sent by StatusApplet, one at a time, 30 s apart): on top "Directo" or
           "N repetidores" and the weakest hop; then Ida (us -> node) and Vuelta (node -> us), each node
           followed by the SNR it heard the previous one with, and 3/2/1 bars for bueno / justo / flojo
           (>= -5 dB, >= -12 dB, below: the cuts of CalandriApp and Calandria Base). "?" = not known.
           "Trazando… N s" while waiting, "No contestó" after 90 s. Click traces again.
BOOT goes back one level (RESULT -> CARD -> LIST); from the list, InkHudNavigator goes back to Inicio.

The list is rebuilt from the NodeDB every NODE_PICKER_REFRESH_MS while on screen, keeping the cursor on
the same node, and only redrawn when what it shows changed.

*/

#include "CalandriaUI.h"

#include "AppletNames.h"
#include "MenuAppletInclude.h"
#include "NavReturn.h"
#include "NodeInfoAsk.h"
#include "RadarApplet.h"
#include "StatusApplet.h"
#include "TrackApplet.h"

#include "NodeDB.h"
#include "concurrency/OSThread.h"

#ifndef NODE_PICKER_REFRESH_MS
#define NODE_PICKER_REFRESH_MS (2 * 60 * 1000UL)
#endif
#define NODE_PICKER_TRACE_POLL_MS (5 * 1000UL) // e-paper: "Trazando… N s" moves in steps of 5

#include <algorithm>
#include <climits>
#include <cstdio>
#include <string>
#include <vector>

namespace NicheGraphics::InkHUD
{

class NodePickerApplet : public CalandriaUI<Applet>, public concurrency::OSThread
{
  public:
    NodePickerApplet() : concurrency::OSThread("NodePickerApplet") { OSThread::disable(); }

    // Entered from Inicio: the list, on the most recently heard node
    void enter()
    {
        rebuild();
        cursor = 0;
        top = 0;
        setLevel(LIST);
    }

    void onActivate() override
    {
        setLevel(level);
        OSThread::enabled = true;
        OSThread::setIntervalFromNow(NODE_PICKER_REFRESH_MS);
    }

    void onDeactivate() override { OSThread::disable(); }

    void onRender(bool full) override
    {
        (void)full;
        if (nodeDB->getNumMeshNodes() != builtFrom) { // nodes forgotten ("Limpiar fantasmas")
            rebuild();
            if (level != LIST && !nodeDB->getMeshNode(selected))
                setLevel(LIST);
        }
        if (level == CARD)
            renderCard();
        else if (level == RESULT)
            renderResult();
        else
            renderList();
    }

    void onButtonShortPress() override
    {
        if (level == LIST) {
            if (cursor == nodes.size()) { // the Radar row
                openRadar();
                return;
            }
            if (cursor > nodes.size())
                return;
            selected = nodes[cursor];
            action = 0;
            notice.clear();
            setLevel(CARD);
            requestUpdate(EInk::UpdateTypes::FULL);
        } else if (level == CARD) {
            runAction();
        } else {
            measure(); // again
        }
    }

    // CARD / RESULT only (subscribed there)
    void onButtonLongPress() override { onExitShort(); }
    void onExitShort() override
    {
        notice.clear();
        setLevel(level == RESULT ? CARD : LIST);
        requestUpdate(EInk::UpdateTypes::FULL);
    }

    void onNavUp() override { move(-1); }
    void onNavDown() override { move(1); }

  protected:
    int32_t runOnce() override
    {
        if (!isForeground())
            return NODE_PICKER_REFRESH_MS;
        if (level == RESULT) { // waiting for the traceroute
            StatusApplet *st = status();
            const uint8_t state = st ? (uint8_t)st->traceStateFor(selected) : (uint8_t)0;
            if (state != shownTraceState || state == StatusApplet::TRACE_PENDING) // the seconds count
                requestUpdate(EInk::UpdateTypes::FAST);
            return state == StatusApplet::TRACE_PENDING ? NODE_PICKER_TRACE_POLL_MS : NODE_PICKER_REFRESH_MS;
        }
        if (level == CARD) {
            requestUpdate(EInk::UpdateTypes::FAST); // "hace N" changes
        } else {
            const NodeNum keep = cursor < nodes.size() ? nodes[cursor] : 0;
            const std::string before = signature();
            rebuild();
            for (uint16_t i = 0; i < nodes.size(); i++)
                if (nodes[i] == keep)
                    cursor = i; // keep the selection on the same node
            if (signature() != before)
                requestUpdate(EInk::UpdateTypes::FAST);
        }
        return NODE_PICKER_REFRESH_MS;
    }

  private:
    enum Level : uint8_t { LIST, CARD, RESULT };
    enum Action : uint8_t { MESSAGE, MEASURE, TRACK, ASK, FAVORITE, FORGET };
    static constexpr uint8_t ACTIONS = 6;

    // The card's actions, in order: a node without NodeInfo needs it first
    void actionList(Action out[ACTIONS])
    {
        static const Action withInfo[ACTIONS] = {MESSAGE, MEASURE, TRACK, ASK, FAVORITE, FORGET};
        static const Action withoutInfo[ACTIONS] = {ASK, MESSAGE, MEASURE, TRACK, FAVORITE, FORGET};
        const Action *src = hasInfo(selected) ? withInfo : withoutInfo;
        for (uint8_t i = 0; i < ACTIONS; i++)
            out[i] = src[i];
    }

    static bool hasInfo(NodeNum num)
    {
        const meshtastic_NodeInfoLite *n = nodeDB->getMeshNode(num);
        return n && nodeInfoLiteHasUser(n);
    }

    // "dac0": the last four hex digits, what Meshtastic uses as a default short name
    static std::string shortId(NodeNum num)
    {
        char b[8];
        snprintf(b, sizeof(b), "%04x", (unsigned)(num & 0xffff));
        return b;
    }
    static constexpr const char *CONFIRM_FORGET = "Clic de nuevo: olvidar";

    Level level = LIST;
    std::vector<NodeNum> nodes;
    uint16_t cursor = 0, top = 0; // cursor == nodes.size(): the Radar row
    NodeNum selected = 0;
    uint8_t action = 0;
    std::string notice;
    size_t builtFrom = 0;
    uint8_t shownTraceState = 0;

    void setLevel(Level l)
    {
        level = l;
        setInputsSubscribed(BUTTON_SHORT, true);
        setInputsSubscribed(NAV_UP | NAV_DOWN, l != RESULT);
        setInputsSubscribed(BUTTON_LONG | EXIT_SHORT, l != LIST);
        if (l == RESULT)
            OSThread::setIntervalFromNow(NODE_PICKER_TRACE_POLL_MS);
    }

    void move(int dir)
    {
        if (level == CARD) {
            const int next = (int)action + dir;
            if (next < 0 || next >= ACTIONS)
                return;
            action = (uint8_t)next;
            notice.clear();
        } else {
            const int next = (int)cursor + dir;
            if (next < 0 || next > (int)nodes.size()) // nodes + the Radar row
                return;
            cursor = (uint16_t)next;
        }
        requestUpdate(EInk::UpdateTypes::FAST);
    }

    // ---------- Data ----------
    void rebuild()
    {
        nodes.clear();
        const NodeNum me = nodeDB->getNodeNum();
        builtFrom = nodeDB->getNumMeshNodes();
        for (uint32_t i = 0; i < builtFrom; i++) {
            const meshtastic_NodeInfoLite *n = nodeDB->getMeshNodeByIndex(i);
            if (n && n->num != me)
                nodes.push_back(n->num);
        }
        // Most recently heard first; never heard (last_heard 0) at the end
        std::stable_sort(nodes.begin(), nodes.end(), [](NodeNum a, NodeNum b) {
            const meshtastic_NodeInfoLite *na = nodeDB->getMeshNode(a), *nb = nodeDB->getMeshNode(b);
            return (na ? na->last_heard : 0) > (nb ? nb->last_heard : 0);
        });
        if (cursor > nodes.size())
            cursor = nodes.size();
    }

    static uint32_t heardAgo(const meshtastic_NodeInfoLite *n) { return n && n->last_heard ? sinceLastSeen(n) : UINT32_MAX; }

    // CalandriApp's rule: 1 h for a client, 13 h for a router (they announce themselves every 12 h)
    static bool isLost(const meshtastic_NodeInfoLite *n)
    {
        const uint32_t s = heardAgo(n);
        if (s == UINT32_MAX)
            return true;
        const bool router =
            n->role == meshtastic_Config_DeviceConfig_Role_ROUTER || n->role == meshtastic_Config_DeviceConfig_Role_ROUTER_LATE;
        return s > (router ? 13UL : 1UL) * 3600UL;
    }

    std::string hopsShort(const meshtastic_NodeInfoLite *n)
    {
        if (!n || !n->has_hops_away)
            return "";
        return n->hops_away == 0 ? std::string("d") : fmt("%us", (unsigned)n->hops_away);
    }

    std::string hopsLong(const meshtastic_NodeInfoLite *n)
    {
        if (!n || !n->has_hops_away)
            return "?";
        return n->hops_away == 0 ? std::string("directo") : fmt("%u salto%s", (unsigned)n->hops_away, n->hops_away == 1 ? "" : "s");
    }

    std::string whereTo(NodeNum num)
    {
        float meters, bearing;
        if (!RadarApplet::locate(num, &meters, &bearing))
            return "";
        return localizeDistance((uint32_t)meters) + " " + cardinal(bearingDegrees(bearing));
    }

    std::string signature()
    {
        std::string s;
        for (NodeNum n : nodes) {
            const meshtastic_NodeInfoLite *node = nodeDB->getMeshNode(n);
            const uint32_t a = heardAgo(node);
            s += std::to_string(n) + (a == UINT32_MAX ? std::string("-") : ago(a)) + hopsShort(node) + whereTo(n) + ";";
        }
        return s;
    }

    StatusApplet *status() { return findApplet<StatusApplet>(AppletNames::STATUS, nullptr); }

    template <class T> T *findApplet(const char *name, uint8_t *index)
    {
        for (size_t i = 0; i < inkhud->userApplets.size(); i++) {
            Applet *a = inkhud->userApplets[i];
            if (a && a->name && strcmp(a->name, name) == 0) {
                if (index)
                    *index = (uint8_t)i;
                return static_cast<T *>(a);
            }
        }
        return nullptr;
    }

    // Show another applet; BOOT there comes back here, as we were
    template <class T> T *openChild(const char *name)
    {
        uint8_t index = 0;
        T *a = findApplet<T>(name, &index);
        if (!a)
            return nullptr;
        if (!a->isActive()) {
            settings->userApplets.active[index] = true;
            a->activate();
        }
        NavReturn::set(a, this);
        inkhud->showApplet(index);
        return a;
    }

    void openRadar()
    {
        RadarApplet *radar = findApplet<RadarApplet>(AppletNames::RADAR, nullptr);
        if (radar)
            radar->setTarget(0); // the nearest
        openChild<RadarApplet>(AppletNames::RADAR);
    }

    // ---------- Actions ----------
    void runAction()
    {
        const meshtastic_NodeInfoLite *n = nodeDB->getMeshNode(selected);
        if (!n) {
            setLevel(LIST);
            requestUpdate(EInk::UpdateTypes::FULL);
            return;
        }
        Action list[ACTIONS];
        actionList(list);
        switch (list[action < ACTIONS ? action : 0]) {
        case ASK:
            notice = CalandriaAsk::resultText(CalandriaAsk::request(selected));
            break;
        case MESSAGE: { // canned or keyboard, straight to this node
            const ChannelIndex channel = nodeDB->getMeshNodeChannel(selected);
            inkhud->openMenu();
            MenuApplet *menu = (MenuApplet *)inkhud->getSystemApplet("Menu");
            if (menu)
                menu->composeTo(selected, channel);
            return;
        }
        case MEASURE:
            measure();
            return;
        case TRACK: {
            float m, b;
            if (!RadarApplet::haveOwnPosition())
                notice = "Sin posición propia";
            else if (!RadarApplet::locate(selected, &m, &b))
                notice = "Ese nodo no tiene posición";
            else if (TrackApplet *t = findApplet<TrackApplet>(AppletNames::TRACK, nullptr)) {
                t->track(selected);
                openChild<TrackApplet>(AppletNames::TRACK);
                return;
            }
            break;
        }
        case FAVORITE: {
            const bool fav = nodeInfoLiteIsFavorite(n);
            if (nodeDB->set_favorite(!fav, selected))
                notice = fav ? "Quitado de favoritos" : "Marcado como favorito";
            else
                notice = "No se pudo: límite de favoritos";
            break;
        }
        case FORGET:
            if (notice != CONFIRM_FORGET) {
                notice = CONFIRM_FORGET;
                break;
            }
            nodeDB->removeNodeByNum(selected);
            notice.clear();
            rebuild();
            setLevel(LIST);
            requestUpdate(EInk::UpdateTypes::FULL);
            return;
        }
        requestUpdate(EInk::UpdateTypes::FAST);
    }

    void measure()
    {
        StatusApplet *st = status();
        if (!st) {
            notice = "Sin applet Estado";
        } else if (const uint32_t wait = st->traceWaitSeconds()) {
            notice = fmt("Esperá %lu s para trazar otra", (unsigned long)wait); // one at a time, 30 s apart
        } else if (st->traceTo(selected)) {
            notice.clear();
            setLevel(RESULT);
            requestUpdate(EInk::UpdateTypes::FULL);
            return;
        } else {
            notice = "No se pudo enviar";
        }
        requestUpdate(EInk::UpdateTypes::FAST);
    }

    // ---------- Drawing ----------
    void renderList()
    {
        drawBar("NODOS", fmt("%u", (unsigned)nodes.size()), true);
        setFont(fontSmall);
        const int16_t y0 = barHeight() + 1;
        const uint16_t rowH = fontSmall.lineHeight() + 5;
        const uint16_t rows = std::max<uint16_t>(1, (height() - y0) / rowH);
        const uint16_t total = nodes.size() + 1; // + Radar
        if (cursor < top)
            top = cursor;
        if (cursor >= top + rows)
            top = cursor - rows + 1;

        for (uint16_t r = 0; r < rows && top + r < total; r++) {
            const uint16_t i = top + r;
            const int16_t y = y0 + r * rowH;
            const uint16_t fg = beginRow(y, rowH, i == cursor);
            const int16_t mid = y + rowH / 2;
            if (i == nodes.size()) {
                printAt(6, mid, parse("Radar: los 10 más cerca"), LEFT, MIDDLE);
                drawChevron(width() - 9, mid, fg);
                setTextColor(BLACK);
                continue;
            }
            const meshtastic_NodeInfoLite *n = nodeDB->getMeshNode(nodes[i]);
            const bool lost = isLost(n);
            const uint32_t a = heardAgo(n);

            // Right: distance + direction, hops
            std::string right = whereTo(nodes[i]);
            const std::string hops = hopsShort(n);
            if (!hops.empty())
                right += (right.empty() ? "" : "  ") + hops;
            uint16_t rightW = 0;
            if (!right.empty()) {
                printAt(width() - 3, mid, right, RIGHT, MIDDLE);
                rightW = getTextWidth(right) + 6;
            }

            // Left: short name (faux bold), then how long ago
            const bool info = hasInfo(nodes[i]);
            const std::string name = info ? shortNameOf(nodes[i]) : shortId(nodes[i]);
            setCrop(0, y, width() - rightW, rowH);
            printAt(4, mid, name, LEFT, MIDDLE);
            printAt(5, mid, name, LEFT, MIDDLE);
            std::string when = a == UINT32_MAX ? std::string("nunca") : lost ? "perdido · " + ago(a) : ago(a);
            if (!info)
                when = "sin ficha · " + when;
            when = parse(when);
            printAt(42, mid, when, LEFT, MIDDLE);
            resetCrop();
            if (lost) // struck through
                drawLine(3, mid, std::min<int16_t>(width() - rightW, 42 + getTextWidth(when)) + 1, mid, fg);
            setTextColor(BLACK);
        }
        drawScrollHints(top > 0, top + rows < total);
    }

    void renderCard()
    {
        const meshtastic_NodeInfoLite *n = nodeDB->getMeshNode(selected);
        if (hasInfo(selected))
            drawBar(longNameOf(selected), shortNameOf(selected), true);
        else
            drawBar(hexifyNodeNum(selected), "sin ficha", true);

        const int16_t y0 = barHeight() + 3;
        const uint16_t gap = 3;
        const uint16_t bw = (width() - 3 * gap) / 2;
        const uint16_t bh = fontSmall.lineHeight() + fontMedium.lineHeight() + 6;
        const int16_t x0 = gap, x1 = 2 * gap + bw, y1 = y0 + bh + gap;

        const uint32_t a = heardAgo(n);
        drawBox(x0, y0, bw, bh, parse("Oído"),
                a == UINT32_MAX ? std::string("nunca") : parse(a < 60 ? std::string("recién") : "hace " + ago(a)), "");
        std::string link = hopsLong(n);
        if (n && n->has_hops_away && n->hops_away == 0)
            link += fmt(" %.0fdB", n->snr);
        drawBox(x1, y0, bw, bh, "Enlace", link, "");
        const std::string where = whereTo(selected);
        drawBox(x0, y1, bw, bh, "Distancia", where.empty() ? std::string("--") : where, "");
        meshtastic_DeviceMetrics dm = meshtastic_DeviceMetrics_init_zero;
        std::string bat = "--";
        if (nodeDB->copyNodeTelemetry(selected, dm) && dm.has_battery_level)
            bat = dm.battery_level > 100 ? std::string("enchufado") : fmt("%lu%%", (unsigned long)dm.battery_level);
        drawBox(x1, y1, bw, bh, parse("Batería"), bat, "");

        const bool fav = n && nodeInfoLiteIsFavorite(n);
        Action list[ACTIONS];
        actionList(list);
        setFont(fontSmall);
        const uint16_t rowH = fontSmall.lineHeight() + 4;
        int16_t y = y1 + bh + gap + 1;
        for (uint8_t i = 0; i < ACTIONS; i++) {
            const uint16_t fg = beginRow(y, rowH, i == action);
            const char *label = "";
            switch (list[i]) {
            case MESSAGE:
                label = "Mandarle un mensaje";
                break;
            case MEASURE:
                label = "Trazar ruta";
                break;
            case TRACK:
                label = "Rastrearlo (brújula)";
                break;
            case ASK:
                label = "Pedir datos";
                break;
            case FAVORITE:
                label = fav ? "Quitar favorito" : "Marcar favorito";
                break;
            case FORGET:
                label = "Olvidar nodo";
                break;
            }
            printAt(6, y + rowH / 2, parse(label), LEFT, MIDDLE);
            if (list[i] == TRACK)
                drawChevron(width() - 9, y + rowH / 2, fg);
            setTextColor(BLACK);
            y += rowH;
        }
        if (!notice.empty())
            printAt(4, height() - 2, parse(notice), LEFT, BOTTOM);
    }

    // ---------- Trazar ruta ----------
    struct Hop {
        NodeNum from, to;
        int8_t snrQ4; // INT8_MIN = unknown
    };

    // The hops of one direction. towards: us -> route[] -> target, SNR as heard by the receiving end.
    // back: target -> route_back[] -> us; our own SNR may be missing (we are the last hop): use rxSnr.
    std::vector<Hop> hops(bool towards)
    {
        StatusApplet *st = status();
        const meshtastic_RouteDiscovery &r = st->lastRoute();
        std::vector<NodeNum> path;
        const NodeNum me = nodeDB->getNodeNum();
        path.push_back(towards ? me : selected);
        const uint32_t *mid = towards ? r.route : r.route_back;
        const pb_size_t count = towards ? r.route_count : r.route_back_count;
        for (pb_size_t i = 0; i < count; i++)
            path.push_back(mid[i]);
        path.push_back(towards ? selected : me);
        const int8_t *snr = towards ? r.snr_towards : r.snr_back;
        const pb_size_t snrCount = towards ? r.snr_towards_count : r.snr_back_count;
        std::vector<Hop> out;
        for (size_t i = 0; i + 1 < path.size(); i++) {
            int8_t q = i < snrCount ? snr[i] : INT8_MIN;
            if (!towards && i + 2 == path.size() && i >= snrCount)
                q = (int8_t)std::clamp<long>(lroundf(st->lastRxSnr() * 4), -127, 127);
            out.push_back({path[i], path[i + 1], q});
        }
        return out;
    }

    // Quality of a hop, the cuts of CalandriApp and Calandria Base: 3 bueno (>= -5 dB), 2 justo (>= -12), 1 flojo
    static uint8_t hopLevel(int8_t q) { return q >= -5 * 4 ? 3 : q >= -12 * 4 ? 2 : 1; }
    static const char *quality(int8_t q) { return hopLevel(q) == 3 ? "bueno" : hopLevel(q) == 2 ? "justo" : "flojo"; }

    std::string snrText(int8_t q) { return q == INT8_MIN ? std::string("?") : fmt("%+.0f", q / 4.0f); }

    // A relay that did not write itself down comes as NODENUM_BROADCAST
    std::string hopName(NodeNum n) { return n == NODENUM_BROADCAST ? std::string("?") : shortNameOf(n); }

    static constexpr uint16_t ARROW_W = 12, BARS_W = 11;

    // "→", drawn: the font has no arrow
    void drawHopArrow(int16_t x, int16_t cy)
    {
        drawLine(x + 2, cy, x + 9, cy, BLACK);
        drawLine(x + 6, cy - 3, x + 9, cy, BLACK);
        drawLine(x + 6, cy + 3, x + 9, cy, BLACK);
    }

    // Signal bars, readable without color: 3 bueno, 2 justo, 1 flojo (hollow bars for the missing ones)
    void drawBars(int16_t x, int16_t bottom, uint8_t filled)
    {
        for (uint8_t i = 0; i < 3; i++) {
            const int16_t h = 3 + 2 * i;
            if (i < filled)
                fillRect(x + i * 4, bottom - h + 1, 3, h, BLACK);
            else
                drawRect(x + i * 4, bottom - h + 1, 3, h, BLACK);
        }
    }

    // "Ida:    VOS → RPT1 +6 ▮▮▮ → MC4 -8 ▮▮▯": each node with the SNR it heard the previous one with.
    // Wraps under the first node. Returns the y below it.
    int16_t drawChain(int16_t y, const char *title, const std::vector<Hop> &h)
    {
        setFont(fontSmall);
        setTextColor(BLACK);
        const uint16_t lh = fontSmall.lineHeight() + 4;
        const int16_t indent = 4 + getTextWidth("Vuelta:") + 6;
        int16_t mid = y + lh / 2;
        printAt(4, mid, title, LEFT, MIDDLE);
        printAt(5, mid, title, LEFT, MIDDLE); // faux bold
        int16_t x = indent;
        if (h.empty())
            return y + lh;
        const std::string first = hopName(h.front().from);
        printAt(x, mid, first, LEFT, MIDDLE);
        x += getTextWidth(first);
        for (const Hop &hop : h) {
            const std::string name = hopName(hop.to), snr = snrText(hop.snrQ4);
            const bool known = hop.snrQ4 != INT8_MIN;
            const uint16_t w = ARROW_W + getTextWidth(name) + 3 + getTextWidth(snr) + (known ? 3 + BARS_W : 0);
            if (x + w > width() - 2 && x > indent) {
                x = indent;
                y += lh;
                mid = y + lh / 2;
            }
            drawHopArrow(x, mid);
            x += ARROW_W;
            printAt(x, mid, name, LEFT, MIDDLE);
            x += getTextWidth(name) + 3;
            printAt(x, mid, snr, LEFT, MIDDLE);
            x += getTextWidth(snr);
            if (known) {
                drawBars(x + 3, mid + 3, hopLevel(hop.snrQ4));
                x += 3 + BARS_W;
            }
        }
        return y + lh;
    }

    void renderResult()
    {
        StatusApplet *st = status();
        drawBar("TRAZAR RUTA", shortNameOf(selected), true);
        setFont(fontSmall);
        const uint8_t state = st ? (uint8_t)st->traceStateFor(selected) : (uint8_t)StatusApplet::TRACE_FAILED;
        shownTraceState = state;
        const std::string again = parse(notice.empty() ? std::string("Clic: trazar de nuevo") : notice);
        if (state == StatusApplet::TRACE_PENDING) {
            setFont(fontMedium);
            printAt(X(0.5f), Y(0.45f), parse(fmt("Trazando… %lu s", (unsigned long)st->traceElapsedSeconds())), CENTER, MIDDLE);
            setFont(fontSmall);
            printAt(X(0.5f), Y(0.45f) + fontMedium.lineHeight(), "puede tardar hasta 90 s", CENTER, MIDDLE);
            return;
        }
        if (state != StatusApplet::TRACE_DONE) {
            setFont(fontMedium);
            printAt(X(0.5f), Y(0.45f), parse("No contestó"), CENTER, MIDDLE);
            setFont(fontSmall);
            printAt(X(0.5f), Y(0.45f) + fontMedium.lineHeight(), again, CENTER, MIDDLE);
            return;
        }

        const std::vector<Hop> out = hops(true), back = hops(false);

        // Summary: relays, then the weakest hop of either direction
        const unsigned relaysOut = out.size() - 1, relaysBack = back.size() - 1;
        std::string relays;
        if (relaysOut == 0 && relaysBack == 0)
            relays = "Directo";
        else if (relaysOut == relaysBack)
            relays = fmt("%u repetidor%s", relaysOut, relaysOut == 1 ? "" : "es");
        else
            relays = fmt("%u repet. ida, %u vuelta", relaysOut, relaysBack);
        Hop worst = {0, 0, INT8_MIN};
        for (const std::vector<Hop> *dir : {&out, &back})
            for (const Hop &h : *dir)
                if (h.snrQ4 != INT8_MIN && (worst.snrQ4 == INT8_MIN || h.snrQ4 < worst.snrQ4))
                    worst = h;

        int16_t y = barHeight() + 4;
        setFont(fontMedium);
        printAt(4, y, relays);
        y += fontMedium.lineHeight() + 2;
        setFont(fontSmall);
        if (worst.snrQ4 != INT8_MIN) {
            const std::string w = parse("Más flojo: " + hopName(worst.from) + " » " + hopName(worst.to) + " " +
                                        snrText(worst.snrQ4) + " dB, " + quality(worst.snrQ4));
            printWrapped(4, y, width() - 8, w);
            y += getWrappedTextHeight(4, width() - 8, w) + 3;
        }
        dottedLine(y);
        y += 4;
        y = drawChain(y, "Ida:", out);
        y = drawChain(y + 2, "Vuelta:", back);
        printAt(4, height() - 2, again, LEFT, BOTTOM);
    }
};

} // namespace NicheGraphics::InkHUD

#endif
