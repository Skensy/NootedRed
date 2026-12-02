// Version-independent interface to the `AMDRadeonX5000_AMDHWInterface` class
//
// Copyright © 2025 ChefKiss. Licensed under the Thou Shalt Not Profit License version 1.5.
// See LICENSE for details.

#pragma once
#include <GPUDriversAMD/Accel/HWAlignManager.hpp>
#include <GPUDriversAMD/Accel/HWMemory.hpp>
#include <PenguinWizardry/ObjectField.hpp>

class AMDRadeonX5000_AMDHWInterface
{
    struct Constants
    {
        static constexpr ObjectField<void* (*)(AMDRadeonX5000_AMDHWInterface*)> vtGetHWInfo{0x1C0};
        static constexpr ObjectField<AMDRadeonX5000_AMDHWAlignManager* (*)(AMDRadeonX5000_AMDHWInterface*)> vtGetHWAlignManager{0x300};
        static constexpr ObjectField<AMDRadeonX5000_AMDHWMemory* (*)(AMDRadeonX5000_AMDHWInterface*)> vtGetHWMemory{0x2D8};
        static constexpr ObjectField<UInt32> hwInfoAddrConfig{0xA0};
    };

public:
    auto getHWInfo() { return Constants::vtGetHWInfo(getMember<void*>(this, 0))(this); }
    auto getHWMemory() { return Constants::vtGetHWMemory(getMember<void*>(this, 0))(this); }
    auto getHWAlignManager() { return Constants::vtGetHWAlignManager(getMember<void*>(this, 0))(this); }

    auto getAddrConfig() { return Constants::hwInfoAddrConfig(this->getHWInfo()); }
};
