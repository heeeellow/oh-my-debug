#include "application/device/device_discovery.h"

#include "adapters/adb/adb_transport.h"

namespace testtools {

DeviceScanResult DeviceDiscovery::scanAdbDevices(const std::atomic<bool>& cancel, bool ensureServer) const
{
    DeviceScanResult result;
    testtools::AdbTransport transport;
    result.devices = transport.availableDevices(result.error, cancel, ensureServer);
    return result;
}

} // namespace testtools
