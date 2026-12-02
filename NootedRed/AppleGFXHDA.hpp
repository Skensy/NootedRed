// External Audio Patches
//
// Copyright © 2022-2025 ChefKiss. Licensed under the Thou Shalt Not Profit License version 1.5.
// See LICENSE for details.

#pragma once
#include <Headers/kern_patcher.hpp>
#include <Headers/kern_util.hpp>
#include <IOKit/IOService.h>
#include <PenguinWizardry/ObjectField.hpp>

struct GFXHDAController
{
    static constexpr ObjectField<IOService*> provider{0x98};
    static constexpr ObjectField<UInt32> vendorID{0xEF0};
    static constexpr ObjectField<UInt32> deviceID{0xEF4};
    static constexpr ObjectField<UInt16> integratedCodecAddressMask{0x2CA};
    static constexpr ObjectField<UInt16> codecAddressMask{0x2CC};
    static constexpr ObjectField<bool> useRirb{0x414};
    static constexpr ObjectField<UInt32> inputSampleLatency{0xE6C};
    static constexpr ObjectField<UInt8> intIndex{0xE69};
    static constexpr ObjectField<UInt32> timeIntervalFilterOrder{0x418};
    static constexpr ObjectField<UInt32> outputSampleLatency{0xE70};
    static constexpr ObjectField<UInt32> inputSafetyOffset{0xE74};
    static constexpr ObjectField<UInt32> outputSafetyOffset{0xE78};
    static constexpr ObjectField<UInt32> inputSafetyOffsetLowPower{0xE7C};
    static constexpr ObjectField<UInt32> outputSafetyOffsetLowPower{0xE80};
    static constexpr ObjectField<UInt32> inputEntrySize{0x420};
    static constexpr ObjectField<UInt32> outputEntrySize{0x424};
    static constexpr ObjectField<bool> regAccessReady{0xEDC};
};

class AppleGFXHDA
{
    GFXHDAController  controller;
    OSMetaClass*      orgFunctionGroupTahiti{nullptr};
    OSMetaClass*      orgWidget1002AAA0{nullptr};
    mach_vm_address_t orgProbe{0};
    mach_vm_address_t orgCreateAppleHDAFunctionGroup{0};
    mach_vm_address_t orgCreateAppleHDAWidget{0};

public:
    static AppleGFXHDA& singleton();

    void processKext(KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size);

private:
    static IOService* wrapProbe(IOService* that, IOService* provider, SInt32* score);
    static void*      wrapCreateAppleHDAFunctionGroup(void* devId);
    static void*      wrapCreateAppleHDAWidget(void* devId);
};
