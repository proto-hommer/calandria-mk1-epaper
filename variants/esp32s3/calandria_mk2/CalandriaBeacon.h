#pragma once

// Calandria identity beacon for CalandriApp (port 323): see ../calandria_common/CalandriaBeaconCore.h.
// hw_model stays SEEED_XIAO_S3 so the official apps still know the board; the name comes from here.

#define CALANDRIA_MODEL_NAME "Calandria MK2"
// The MK2's own version (releases "calandria-mk2-x.y.z" in proto-hommer/calandria-mk2)
#define CALANDRIA_VERSION_STR "0.2.3"
#define CALANDRIA_TAG_PREFIX "calandria-mk2-"

#include "../calandria_common/CalandriaBeaconCore.h"
