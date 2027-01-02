#include "horizon_target.h"

#if defined(HORIZON_PACKET_LINK) && defined(ESP_PLATFORM)
// Check the actual ESP-IDF crypto configuration and Arduino FS interface for
// both panels. No global key, enrollment, handler or change of live rights.
#include "HzGameGrantStore.h"
#include <FS.h>
template class HzGameGrant::GrantStore<fs::FS>;
#endif
