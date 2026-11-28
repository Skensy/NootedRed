"""DVPF：内核显示只读证据、Mach-O 采集与热路径边界。"""
from __future__ import annotations

import re
import struct
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / 'build/vpf/kernel-display-evidence'
sys.path.insert(0, str(ROOT / 'tools/vpf'))


def _compiler() -> list[str]:
    result = subprocess.run(['xcrun', '--find', 'clang++'], capture_output=True, text=True, timeout=10)
    return ['xcrun', 'clang++'] if result.returncode == 0 else ['clang++']


def _harness() -> str:
    return r'''
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include <IOKit/IOTypes.h>
#include <NRed.hpp>
#include <KernelDisplayEvidence.hpp>
#include <KernelDisplayEvidence.cpp>

static std::vector<UInt8> macho(UInt64 source, UInt8 seed) {
    std::vector<UInt8> bytes(72);
    auto put = [&](UInt32 offset, UInt32 value) { memcpy(bytes.data() + offset, &value, 4); };
    put(0, 0xFEEDFACF); put(4, 0x01000007); put(8, 3); put(12, 6); put(16, 2); put(20, 40);
    put(32, 0x1B); put(36, 24);
    for (UInt32 i = 0; i < 16; ++i) bytes[40 + i] = UInt8(seed + i);
    put(56, 0x2A); put(60, 16);
    memcpy(bytes.data() + 64, &source, 8);
    return bytes;
}

int main() {
    using namespace KernelDisplayEvidence;
    Properties::clear();
    resetForTest();
    auto valid = macho(0x1122334455667788ULL, 0x20);
    captureKext(Kext::X5000, reinterpret_cast<UInt64>(valid.data()), valid.size());
    recordGFX9(0x1638, 0x80, 0x91, 0xA1, 0x1C, 0x123456789ULL);
    recordFramebuffer(24, true, false, false);
    recordComputeVTable(true);
    publish();
    assert(Properties::map().at("NRedKernelKextValid") == 1);
    assert(Properties::map().at("NRedKernelKextError") == 0);
    assert(Properties::map().at("NRedKernelX5000KextSize") == valid.size());
    assert(Properties::map().at("NRedKernelX5000KextUUID0") == 0x23222120U);
    assert(Properties::map().at("NRedKernelX5000KextUUID1") == 0x27262524U);
    assert(Properties::map().at("NRedKernelX5000SourceVersionLow") == 0x55667788U);
    assert(Properties::map().at("NRedKernelX5000SourceVersionHigh") == 0x11223344U);
    assert(Properties::map().at("NRedKernelGFX9DeviceID") == 0x1638);
    assert(Properties::map().at("NRedKernelGFX9Revisions") == (0x80U | (0x91U << 8) | (0xA1U << 16)));
    assert(Properties::map().at("NRedKernelGFX9Attributes") == 0x1C);
    assert(Properties::map().at("NRedKernelFramebufferDarwin") == 24);
    assert(Properties::map().at("NRedKernelFramebufferFlags") == 1);
    assert(Properties::map().at("NRedKernelComputeVTable") == 1);

    // 无效 Mach-O 必须清除对应 valid 位并记录错误，而不是伪造成已采集。
    resetForTest();
    std::vector<UInt8> invalid(32, 0);
    captureKext(Kext::X6000FB, reinterpret_cast<UInt64>(invalid.data()), invalid.size());
    publish();
    assert((Properties::map().at("NRedKernelKextValid") & 2U) == 0);
    assert((Properties::map().at("NRedKernelKextError") & 2U) != 0);

    // 只有状态变化才返回 true；同一模式重复调用不增加发布次数。
    resetForTest();
    assert(recordScanout(0, 32, 8, 8, 3, 0));
    assert(!recordScanout(0, 32, 8, 8, 3, 0));
    assert(recordScanout(0, 32, 10, 10, 3, 0));
    publish();
    assert(Properties::map().at("NRedKernelScanoutChanges") == 2);
    assert(recordFlipParameters(0, 8, 1920, 0));
    assert(!recordFlipParameters(0, 8, 1920, 0));
    assert(recordFlipParameters(0, 8, 2560, 0));
    assert(!recordFlipWait(0, 5));
    assert(recordFlipWait(0, 12));
    assert(!recordFlipWait(0, 0));
    publish();
    assert(Properties::map().at("NRedKernelFlipWaitCount") == 3);
    assert(Properties::map().at("NRedKernelFlipWaitMax") == 12);
    assert(Properties::map().at("NRedKernelFlipWaitTotal") == 17);
    printf("PASS kernel display evidence: Mach-O UUID/version, invalid rejection, change-only scanout/flip waits\n");
}
'''


def _build() -> Path:
    stub = WORK / 'stubs/IOKit'
    stub.mkdir(parents=True, exist_ok=True)
    (stub / 'IOTypes.h').write_text(
        '#pragma once\n#include <cstdint>\n'
        'using UInt8=uint8_t;using UInt16=uint16_t;using UInt32=uint32_t;using UInt64=uint64_t;\n'
    )
    (WORK / 'stubs/NRed.hpp').write_text(
        '#pragma once\n#include <IOKit/IOTypes.h>\n#include <map>\n#include <string>\n'
        'struct Properties {\n'
        '    static std::map<std::string, UInt32>& map() {\n'
        '        static std::map<std::string, UInt32> value; return value;\n'
        '    }\n'
        '    static void clear() { map().clear(); }\n'
        '};\n'
        'class NRed {\n'
        'public:\n'
        '    static NRed& singleton() { static NRed value; return value; }\n'
        '    void setProp32(const char* key, UInt32 value) const { Properties::map()[key] = value; }\n'
        '};\n'
    )
    source = WORK / 'probe.cpp'
    source.write_text(_harness())
    executable = WORK / 'probe'
    subprocess.run(_compiler() + [
        '-std=c++23', '-O2', '-Wall', '-Wextra', '-Werror', '-DKERNEL_DISPLAY_EVIDENCE_HOST',
        '-I' + str(WORK / 'stubs'), '-I' + str(ROOT / 'NootedRed'), str(source), '-o', str(executable),
    ], check=True, timeout=120)
    return executable


class KernelDisplayEvidenceTests(unittest.TestCase):
    def test_scanout_layout_queries(self):
        root = ROOT / 'NootedRed'
        headers = '\n'.join((root / 'GPUDriversAMD/Accel' / name).read_text()
                            for name in ('HWDisplay.hpp', 'HWAlignManager.hpp'))
        definitions = [re.search(r'enum struct ' + name + r'\b[^}]+\};', headers)[0]
                       for name in ('CRTHWDepth', 'CRTHWFormat', 'ATIPixelMode', 'ATIFormat')]
        for name in ('AMDHWDisplayState', 'ATIFEDSParamInfo2', 'CRTHWSpecificInfo'):
            definitions.append(re.search(r'struct ' + name + r'\n\{.*?\n\};', headers, re.S)[0])
        source = (root / 'X5000.cpp').read_text()
        start = source.index('bool X5000::fixedGetDisplayInfo')
        end = source.index('void X5000::fixedGetSurfaceInfo', start)
        WORK.mkdir(parents=True, exist_ok=True)
        (WORK / 'display-layout-types.inc').write_text('\n'.join(definitions))
        (WORK / 'display-layout-callback.inc').write_text(source[start:end].replace('X5000::', '', 1))
        executable = WORK / 'scanout-layout'
        subprocess.run(_compiler() + ['-std=c++17', '-O2', '-fsanitize=address,undefined', '-I' + str(root),
                                      '-I' + str(WORK), '-x', 'c++', str(ROOT / 'tools/fixtures/scanout-layout.cpp.in'),
                                      '-o', str(executable)], check=True)
        subprocess.run([str(executable)], check=True)

    def test_independent_display_flips(self):
        root = ROOT / 'NootedRed'
        header = (root / 'AMDGFX9DCNDisplay.hpp').read_text()
        source = (root / 'AMDGFX9DCNDisplay.cpp').read_text()
        display = 'AMDRadeonX5000_AMDGFX9DCNDisplay'
        expansion = re.search(r'struct Expansion\n    \{.*?\n    \};', header, re.S)[0]
        methods = [re.search(r'(?:void|bool) ' + display + '::' + name + r'\(.*?\n\}', source, re.S)[0]
                   for name in ('setCurrentDisplayOffset', 'isFlipPending')]
        WORK.mkdir(parents=True, exist_ok=True)
        test = WORK / 'independent-flips.cpp'
        test.write_text('''
#include <cassert>
#include <cstdint>
using UInt32 = uint32_t;
using UInt64 = uint64_t;
enum class AMDSwapInterval { Immediate };
struct AMDRadeonX5000_AMDHWDisplay {};
struct AMDDCNDisplayRegisterOffsets {
    bool isValid = true;
    unsigned hubpreqPrimarySurfaceAddressHigh, hubpreqPrimarySurfaceAddress;
    unsigned hubpreqSurfaceEarliestInuseHigh, hubpreqSurfaceEarliestInuse;
};
struct AMDDCNDisplayRegisterShiftsMasks { bool isValid = true; unsigned primarySurfaceHi = 0xffff; };
struct AMDDCNDisplaySavedState {};
struct Registers {
    UInt32 words[4]{};
    void write(unsigned reg, UInt32 value) { words[reg] = value; }
    UInt32 read(unsigned reg) const { return words[reg]; }
};
void IODelay(unsigned) { assert(false && "simulated flips complete immediately"); }
namespace KernelDisplayEvidence {
    bool recordFlipWait(unsigned, unsigned) { return false; }
    void publish() {}
}
struct AMDRadeonX5000_AMDGFX9DCNDisplay : AMDRadeonX5000_AMDHWDisplay {
    static constexpr unsigned MAX_SUPPORTED_DISPLAYS_RV = 4;
''' + expansion + '''
    Expansion state{};
    Registers registers;
    Expansion& getExpansion() { return state; }
    Registers* getHWRegisters() { return &registers; }
    static void setFlipControlRegister(AMDRadeonX5000_AMDHWDisplay*, UInt32, AMDSwapInterval) {}
    static void setCurrentDisplayOffset(AMDRadeonX5000_AMDHWDisplay*, UInt32, UInt64);
    static bool isFlipPending(AMDRadeonX5000_AMDHWDisplay*, UInt32);
};
''' + '\n'.join(methods) + '''
int main() {
    AMDRadeonX5000_AMDGFX9DCNDisplay display;
    for (unsigned i = 0; i < 2; ++i) {
        display.state.regOffs[i] = {true, 2*i+1, 2*i, 2*i+1, 2*i};
        display.setCurrentDisplayOffset(&display, i, (UInt64(i+1) << 32) | 0x1200);
    }
    assert(!display.isFlipPending(&display, 0));
    assert(!display.isFlipPending(&display, 1));
    display.registers.words[0] = 0x3400;
    assert(display.isFlipPending(&display, 0));
    assert(!display.isFlipPending(&display, 1));
}
''')
        exe = WORK / 'independent-flips'
        subprocess.run(_compiler() + ['-std=c++17', '-fsanitize=address,undefined', str(test), '-o', str(exe)],
                       check=True)
        subprocess.run([str(exe)], check=True)

    def test_framebuffer_status_bits(self):
        header = (ROOT / 'NootedRed/GPUDriversAMD/Accel/HWDisplay.hpp').read_text()
        status = header.split('struct AMDHWDisplayState\n{', 1)[1].split('} status;', 1)[0] + '};'
        WORK.mkdir(parents=True, exist_ok=True)
        source = WORK / 'display-status.cpp'
        source.write_text('''#include <cassert>
#include <cstdint>
#include <cstring>
using UInt8 = uint8_t;
using UInt32 = uint32_t;
constexpr unsigned MACOS_13 = 13;
constexpr unsigned currentKernelVersion() { return TEST_OS; }
template<class T> constexpr T getBit(T n) { return T(1) << n; }
''' + status + '''
Status::Constants Status::constants;

int main() {
    struct Flag {
        unsigned shift;
        void (Status::*set)(bool);
        bool (Status::*get)() const;
    };
    constexpr unsigned accel = TEST_OS >= MACOS_13 ? 5 : 6;
    const Flag flags[] = {
        {0, &Status::setIsEnabled, &Status::isEnabled},
        {1, &Status::setIsInterlaced, &Status::isInterlaced},
        {2, &Status::setIsBuiltIn, &Status::isBuiltIn},
        {accel, &Status::setIsAccelBacked, &Status::isAccelBacked},
        {accel+1, &Status::setIsIOFBFlipEnabled, &Status::isIOFBFlipEnabled},
        {accel+2, &Status::setIsWSAASupported, &Status::isWSAASupported},
        {accel+3, &Status::setIsDPTSupported, &Status::isDPTSupported},
    };
    static_assert(sizeof(Status) == sizeof(UInt32));
    for (const auto& flag : flags) {
        for (UInt32 low = 0; low < 1024; ++low) {
            UInt32 raw = low | 0xa5a50000;
            UInt32 mask = 1U << flag.shift;
            Status status;
            memcpy(&status, &raw, sizeof(raw));
            assert((status.*flag.get)() == bool(raw & mask));
            for (unsigned on = 0; on < 2; ++on) {
                (status.*flag.set)(on);
                UInt32 after;
                memcpy(&after, &status, sizeof(after));
                assert(after == (on ? raw | mask : raw & ~mask));
            }
        }
    }
}
''')
        for major in (12, 26):
            executable = WORK / f'display-status-{major}'
            subprocess.run(_compiler() + ['-std=c++17', '-O2', f'-DTEST_OS={major}', str(source),
                                          '-o', str(executable)], check=True)
            subprocess.run([str(executable)], check=True)

    def test_scanout_pixel_formats(self):
        root = ROOT / 'NootedRed'
        headers = '\n'.join((root / 'GPUDriversAMD/Accel' / name).read_text()
                            for name in ('HWDisplay.hpp', 'HWAlignManager.hpp'))
        enums = [re.search(r'enum struct ' + name + r'\b[^}]+\};', headers)[0]
                 for name in ('CRTHWDepth', 'CRTHWFormat', 'ATIPixelMode', 'ATIFormat')]
        source = (root / 'AMDGFX9DCNDisplay.cpp').read_text()
        prefix = 'AMDRadeonX5000_AMDGFX9DCNDisplay::'
        methods = source[source.index('ATIPixelMode ' + prefix + 'getPixelMode'):
                         source.index('void ' + prefix + 'fillFlipTilingParameters')]
        WORK.mkdir(parents=True, exist_ok=True)
        test = WORK / 'scanout-formats.cpp'
        test.write_text('#include <cstdint>\n#include <cassert>\nusing UInt8=uint8_t;\n'
                        'class AMDRadeonX5000_AMDHWDisplay;\n#define DBGLOG(...)\n'
                        + '\n'.join(enums) + '\n' + methods.replace(prefix, '') + '''
int main() {
    auto format = [](CRTHWFormat component) {
        return getPixelFormat(nullptr, getPixelMode(nullptr, CRTHWDepth::DEPTH_32, component));
    };
    assert(format(CRTHWFormat::FORMAT_8) == ATIFormat::BGRA8);
    assert(format(CRTHWFormat::FORMAT_10) == ATIFormat::ARGB2101010);
}
''')
        exe = WORK / 'scanout-formats'
        subprocess.run(_compiler() + ['-std=c++17', '-O2', str(test), '-o', str(exe)], check=True)
        subprocess.run([str(exe)], check=True)

    def test_probe_passes(self):
        result = subprocess.run([str(_build())], check=True, capture_output=True, text=True, timeout=120)
        self.assertIn('PASS', result.stdout)

    def test_sanitized_probe_passes(self):
        executable = WORK / 'probe-sanitize'
        source = WORK / 'probe.cpp'
        subprocess.run(_compiler() + [
            '-std=c++23', '-O2', '-Wall', '-Wextra', '-Werror', '-DKERNEL_DISPLAY_EVIDENCE_HOST',
            '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
            '-I' + str(WORK / 'stubs'), '-I' + str(ROOT / 'NootedRed'), str(source), '-o', str(executable),
        ], check=True, timeout=120)
        result = subprocess.run([str(executable)], check=True, capture_output=True, text=True, timeout=120)
        self.assertIn('PASS', result.stdout)

    def test_production_integration(self):
        nred = (ROOT / 'NootedRed/NRed.cpp').read_text()
        x5000 = (ROOT / 'NootedRed/X5000.cpp').read_text()
        x6000 = (ROOT / 'NootedRed/X6000FB.cpp').read_text()
        dcn = (ROOT / 'NootedRed/AMDGFX9DCNDisplay.cpp').read_text()
        evidence = (ROOT / 'NootedRed/KernelDisplayEvidence.cpp').read_text()
        project = (ROOT / 'NootedRed.xcodeproj/project.pbxproj').read_text()
        for text in (nred, x5000, x6000, dcn):
            self.assertIn('KernelDisplayEvidence', text)
        self.assertIn('recordGFX9', nred)
        self.assertIn('captureKext(KernelDisplayEvidence::Kext::X5000', x5000)
        self.assertIn('recordComputeVTable', x5000)
        self.assertIn('captureKext(KernelDisplayEvidence::Kext::X6000FB', x6000)
        self.assertIn('recordFramebuffer', x6000)
        self.assertIn('recordScanout', dcn)
        self.assertIn('recordFlipParameters', dcn)
        self.assertIn('recordFlipWait', dcn)
        self.assertIn('while (self->isFlipPending(self, fbIndex))', dcn)
        self.assertNotIn('HDRIntegerFilter', evidence)
        self.assertNotIn('isFlipPending', evidence)
        self.assertIn('KernelDisplayEvidence.cpp in Sources', project)
        self.assertIn('KernelDisplayEvidence.cpp', project)
        self.assertIn('KernelDisplayEvidence.hpp', project)


if __name__ == '__main__':
    unittest.main(verbosity=2)
