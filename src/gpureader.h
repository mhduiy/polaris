// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QVariantMap>

#include <dlfcn.h>

/**
 * @brief Graphics card telemetry through NVML.
 *
 * NVML is opened at runtime rather than linked: the driver library is optional,
 * and neither a machine without an NVIDIA card nor a build without the driver
 * headers should care that this exists.
 *
 * No privileges are needed — the same query works as a normal user, which is why
 * this lives in the applet rather than in the helper service.
 */
namespace polaris {

inline QVariantMap readGpu()
{
    using InitFn = int (*)();
    using HandleFn = int (*)(unsigned int, void **);
    using NameFn = int (*)(void *, char *, unsigned int);
    using QueryFn = int (*)(void *, unsigned int *);
    using IndexedQueryFn = int (*)(void *, unsigned int, unsigned int *);
    struct FanSpeed
    {
        unsigned int version;
        unsigned int fan;
        unsigned int speed;
    };
    struct Utilization
    {
        unsigned int gpu;
        unsigned int memory;
    };
    struct Memory
    {
        unsigned long long total;
        unsigned long long free;
        unsigned long long used;
    };

    // Opened once: the library is either there for the life of the process or it
    // is not, and a failed open must not be retried every two seconds.
    static void *library = ::dlopen("libnvidia-ml.so.1", RTLD_LAZY | RTLD_LOCAL);
    if (!library)
        return {};

    static auto init = reinterpret_cast<InitFn>(::dlsym(library, "nvmlInit_v2"));
    static auto handleAt = reinterpret_cast<HandleFn>(::dlsym(library, "nvmlDeviceGetHandleByIndex_v2"));
    static auto nameOf = reinterpret_cast<NameFn>(::dlsym(library, "nvmlDeviceGetName"));
    static auto powerOf = reinterpret_cast<QueryFn>(::dlsym(library, "nvmlDeviceGetPowerUsage"));
    static auto fanCount = reinterpret_cast<QueryFn>(::dlsym(library, "nvmlDeviceGetNumFans"));
    static auto fanRpm = reinterpret_cast<int (*)(void *, FanSpeed *)>(::dlsym(library, "nvmlDeviceGetFanSpeedRPM"));
    static auto fanPercentAt = reinterpret_cast<IndexedQueryFn>(::dlsym(library, "nvmlDeviceGetFanSpeed_v2"));
    static auto fanPercent = reinterpret_cast<QueryFn>(::dlsym(library, "nvmlDeviceGetFanSpeed"));
    static auto temperatureOf = reinterpret_cast<IndexedQueryFn>(::dlsym(library, "nvmlDeviceGetTemperature"));
    static auto clockOf = reinterpret_cast<IndexedQueryFn>(::dlsym(library, "nvmlDeviceGetClockInfo"));
    static auto utilizationOf = reinterpret_cast<int (*)(void *, Utilization *)>(::dlsym(library, "nvmlDeviceGetUtilizationRates"));
    static auto memoryOf = reinterpret_cast<int (*)(void *, Memory *)>(::dlsym(library, "nvmlDeviceGetMemoryInfo"));
    if (!init || !handleAt)
        return {};

    static const bool initialised = [] {
        return init() == 0; // NVML_SUCCESS
    }();
    if (!initialised)
        return {};

    void *device = nullptr;
    if (handleAt(0, &device) != 0 || !device)
        return {};

    QVariantMap gpu;
    unsigned int value;
    if (powerOf && powerOf(device, &value) == 0)
        gpu.insert(QStringLiteral("watts"), qreal(value) / 1000.0);
    if (temperatureOf && temperatureOf(device, 0, &value) == 0) // NVML_TEMPERATURE_GPU
        gpu.insert(QStringLiteral("temperature"), value);
    if (clockOf && clockOf(device, 0, &value) == 0) // NVML_CLOCK_GRAPHICS
        gpu.insert(QStringLiteral("graphicsMHz"), value);
    if (clockOf && clockOf(device, 2, &value) == 0) // NVML_CLOCK_MEM
        gpu.insert(QStringLiteral("memoryMHz"), value);
    Utilization utilization;
    if (utilizationOf && utilizationOf(device, &utilization) == 0)
        gpu.insert(QStringLiteral("utilization"), utilization.gpu);
    Memory memory;
    if (memoryOf && memoryOf(device, &memory) == 0 && memory.total > 0) {
        gpu.insert(QStringLiteral("usedKiB"), memory.used / 1024);
        gpu.insert(QStringLiteral("totalKiB"), memory.total / 1024);
    }

    QVariantList fans;
    unsigned int count;
    if ((fanRpm || fanPercentAt) && fanCount && fanCount(device, &count) == 0) {
        for (unsigned int i = 0; i < count; ++i) {
            // NVML encodes the structure size and version in the same field.
            FanSpeed speed{sizeof(FanSpeed) | (1u << 24), i, 0};
            if (fanRpm && fanRpm(device, &speed) == 0)
                fans.append(QVariantMap{{QStringLiteral("index"), i}, {QStringLiteral("rpm"), speed.speed}});
            else if (fanPercentAt && fanPercentAt(device, i, &value) == 0)
                fans.append(QVariantMap{{QStringLiteral("index"), i}, {QStringLiteral("percent"), value}});
        }
    }
    if (fans.isEmpty() && fanPercent && fanPercent(device, &value) == 0)
        fans.append(QVariantMap{{QStringLiteral("percent"), value}});
    if (!fans.isEmpty())
        gpu.insert(QStringLiteral("fans"), fans);

    char buffer[96] = {};
    if (!gpu.isEmpty() && nameOf && nameOf(device, buffer, sizeof(buffer)) == 0 && buffer[0])
        gpu.insert(QStringLiteral("name"), QString::fromUtf8(buffer));
    return gpu;
}

} // namespace polaris
