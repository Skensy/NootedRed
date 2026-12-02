// Version-independent interface to the `AMDRadeonX5000_AMDHWMemory` class
//
// Copyright © 2025 ChefKiss. Licensed under the Thou Shalt Not Profit License version 1.5.
// See LICENSE for details.

#pragma once
#include <PenguinWizardry/ObjectField.hpp>

class AMDRadeonX5000_AMDHWMemory
{
    struct Constants
    {
        static constexpr ObjectField<UInt64 (*)(AMDRadeonX5000_AMDHWMemory*)> vtGetVisibleSize{0x1D8};
    };

public:
    auto getVisibleSize() { return Constants::vtGetVisibleSize(getMember<void*>(this, 0))(this); }
};
