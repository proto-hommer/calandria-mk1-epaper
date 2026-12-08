#pragma once

#include "configuration.h"

/*

Our own position. With a fix it comes from the GPS (on the touch connector since 1.1); without one,
from the phone (or a fixed position), which PositionModule only takes while the GPS has no fix.
`localPosition` lives in RAM, so after a reboot it is zero until the GPS or the phone gives one.
The NodeDB keeps the last one in flash: restore() copies it back into `localPosition` at boot so
Radar / Nodes / Positions keep working meanwhile.

It is assigned directly, NOT with NodeDB::setLocalPosition(): that would mark it "fresh since
boot", and PositionModule only broadcasts fresh positions. A restored one is shown, never sent.

*/

#include "GPSStatus.h"
#include "NodeDB.h"
#include "RTC.h"
#include "TypeConversions.h"
#if !MESHTASTIC_EXCLUDE_GPS
#include "gps/GPS.h"
#endif

#include <cstdio>
#include <string>

namespace OwnPosition
{

inline bool have()
{
    return localPosition.latitude_i != 0 || localPosition.longitude_i != 0;
}

// lateInitVariant(): NodeDB is loaded, nothing has drawn yet
inline void restore()
{
    if (have() || !nodeDB)
        return;
    meshtastic_PositionLite saved;
    if (!nodeDB->copyNodePosition(nodeDB->getNodeNum(), saved) || (saved.latitude_i == 0 && saved.longitude_i == 0))
        return;
    localPosition = TypeConversions::ConvertToPosition(saved);
    LOG_INFO("Own position restored from NodeDB: lat=%d lon=%d time=%u", saved.latitude_i, saved.longitude_i, saved.time);
}

// "3 h", "40 s"; empty if the position has no timestamp or we don't know the time
inline std::string age()
{
    const uint32_t now = getValidTime(RTCQualityDevice);
    const uint32_t t = localPosition.timestamp ? localPosition.timestamp : localPosition.time;
    if (!now || !t || t > now)
        return "";
    const uint32_t s = now - t;
    char buf[16];
    if (s < 60)
        snprintf(buf, sizeof(buf), "%lu s", (unsigned long)s);
    else if (s < 3600)
        snprintf(buf, sizeof(buf), "%lu min", (unsigned long)(s / 60));
    else if (s < 2 * 86400UL)
        snprintf(buf, sizeof(buf), "%lu h", (unsigned long)(s / 3600));
    else
        snprintf(buf, sizeof(buf), "%lu d", (unsigned long)(s / 86400));
    return buf;
}

// The GPS is on and running (not switched off from the app, and the module answered)
inline bool gpsOn()
{
#if !MESHTASTIC_EXCLUDE_GPS
    return gps && gpsStatus && config.position.gps_mode == meshtastic_Config_PositionConfig_GpsMode_ENABLED;
#else
    return false;
#endif
}

inline bool gpsFix()
{
    return gpsOn() && gpsStatus->getHasLock();
}

// "GPS: 7 satélites", "GPS buscando (3 sat.)", "GPS sin respuesta", "GPS apagado"; empty when there is no GPS
inline std::string gpsLine()
{
#if !MESHTASTIC_EXCLUDE_GPS
    if (!gps)
        return "";
    if (config.position.gps_mode != meshtastic_Config_PositionConfig_GpsMode_ENABLED)
        return "GPS apagado";
    if (!gpsStatus || !gpsStatus->getIsConnected())
        return "GPS sin respuesta";
    char buf[40];
    const unsigned sats = gpsStatus->getNumSatellites();
    if (gpsStatus->getHasLock())
        snprintf(buf, sizeof(buf), "GPS: %u satélites", sats);
    else
        snprintf(buf, sizeof(buf), "GPS buscando (%u sat.)", sats);
    return buf;
#else
    return "";
#endif
}

// One line for "Estado": where our position comes from and how old it is
inline std::string statusLine()
{
    if (config.position.fixed_position)
        return have() ? "Posición fija" : "Posición fija, sin cargar";
    if (gpsFix())
        return "Posición: " + gpsLine();
    const std::string g = gpsOn() ? gpsLine() + ". " : "";
    if (!have())
        return g + (gpsOn() ? "Sin posición todavía" : "Sin posición: conectá el celu");
    const std::string a = age();
    if (nodeDB && nodeDB->hasLocalPositionSinceBoot()) {
        const char *from = localPosition.location_source == meshtastic_Position_LocSource_LOC_INTERNAL ? "del último fix"
                                                                                                        : "del celu";
        return g + (a.empty() ? std::string("Posición: ") + from : std::string("Posición: ") + from + " hace " + a);
    }
    return g + (a.empty() ? "Posición guardada" : "Posición guardada, hace " + a);
}

} // namespace OwnPosition
