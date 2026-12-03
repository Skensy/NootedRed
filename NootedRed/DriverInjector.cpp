// IOKit Personality Injector
//
// Copyright © 2025 ChefKiss. Licensed under the Thou Shalt Not Profit License version 1.5.
// See LICENSE for details.

#include <DriverInjector.hpp>
#include <Headers/kern_patcher.hpp>
#include <Headers/kern_util.hpp>
#include <libkern/OSTypes.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSMetaClass.h>
#include <libkern/c++/OSObject.h>
#include <libkern/c++/OSString.h>

static DriverInjector moduleInstance;

static const char com_apple_kext_AMDRadeonX5000[] = {
#embed "Personalities/com.apple.kext.AMDRadeonX5000.xml" suffix(, '\0')
};
static const char com_apple_kext_AMDRadeonX5000HWServices[] = {
#embed "Personalities/com.apple.kext.AMDRadeonX5000HWServices.xml" suffix(, '\0')
};
static const char com_apple_kext_AMDRadeonX6000Framebuffer[] = {
#embed "Personalities/com.apple.kext.AMDRadeonX6000Framebuffer.xml" suffix(, '\0')
};
static const char com_apple_driver_AppleGFXHDA[] = {
#embed "Personalities/com.apple.driver.AppleGFXHDA.xml" suffix(, '\0')
};

DriverInjector::DriverInjector() :
    drivers{
        Driver("com.apple.kext.AMDRadeonX6000Framebuffer", com_apple_kext_AMDRadeonX6000Framebuffer),
        Driver("com.apple.driver.AppleGFXHDA", com_apple_driver_AppleGFXHDA),
        Driver("com.apple.kext.AMDRadeonX5000", com_apple_kext_AMDRadeonX5000),
        Driver("com.apple.kext.AMDRadeonX5000HWServices", com_apple_kext_AMDRadeonX5000HWServices),
    }
{ }

DriverInjector& DriverInjector::singleton() { return moduleInstance; }

void DriverInjector::processPatcher(KernelPatcher& patcher)
{
    const auto count = checkKernelArgument("-NRedNoAccel") ? 2 : arrsize(this->drivers);
    this->targetDrivers = static_cast<UInt8>((1U << count) - 1);
    KernelPatcher::RouteRequest request{"__ZN11IOCatalogue10addDriversEP7OSArrayb", wrapAddDrivers,
                                        this->orgAddDrivers};
    PANIC_COND(!patcher.routeMultipleLong(KernelPatcher::KernelID, &request, 1), "DriverInjector",
               "Failed to route addDrivers");
}

bool DriverInjector::wrapAddDrivers(void* const self, OSArray* const array, const bool doNubMatching)
{
    auto& injector = singleton();
    const auto original = FunctionCast(wrapAddDrivers, injector.orgAddDrivers);
    const UInt8 missing = injector.targetDrivers & ~__atomic_load_n(&injector.matchedDrivers, __ATOMIC_RELAXED);
    if (!missing || !array) { return original(self, array, doNubMatching); }

    OSArray* augmented = nullptr;
    UInt8 appended = 0;
    const auto driverCount = array->getCount();
    for (UInt32 i = 0; i < driverCount && appended != missing; ++i) {
        auto* dict = OSDynamicCast(OSDictionary, array->getObject(i));
        if (dict == nullptr) { continue; }
        auto* bundleIdentifier = OSDynamicCast(OSString, dict->getObject("CFBundleIdentifier"));
        if (!bundleIdentifier) { continue; }

        for (size_t j = 0; j < arrsize(injector.drivers); ++j) {
            const auto bit = static_cast<UInt8>(1U << j);
            const auto& driver = injector.drivers[j];
            if (!(missing & bit) || (appended & bit) || !bundleIdentifier->isEqualTo(driver.identifier)) { continue; }
            if (!augmented) {
                augmented = OSArray::withArray(array);
                if (!augmented) { return original(self, array, doNubMatching); }
            }
            if (augmented->merge(driver.personalities)) { appended |= bit; }
            break;
        }
    }

    // IOCatalogue serializes registration and coalesces equal personalities. Concurrent callers may
    // submit the same personality from independent arrays while the first registration is pending.
    const bool registered = original(self, appended ? augmented : array, doNubMatching);
    if (registered && appended) { __atomic_fetch_or(&injector.matchedDrivers, appended, __ATOMIC_RELAXED); }
    OSSafeReleaseNULL(augmented);
    return registered;
}
