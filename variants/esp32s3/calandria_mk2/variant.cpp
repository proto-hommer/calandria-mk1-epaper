#include "configuration.h"
#include "CalandriaBeacon.h"

void lateInitVariant()
{
    // "I am a Calandria MK2" on a private port, for CalandriApp
    new CalandriaBeacon();
}
