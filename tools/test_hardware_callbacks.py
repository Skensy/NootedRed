"""Regression checks for the Renoir scanout, personality injection and optional driver hooks."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "NootedRed"
FIXTURES = ROOT / "tools/fixtures"


def compile_and_run(work, fixture):
    executable = work / fixture
    subprocess.run(
        ["xcrun", "clang++", "-std=c++17", "-O2", "-fsanitize=address,undefined",
         "-I", str(SOURCE), "-I", str(work), "-x", "c++", str(FIXTURES / (fixture + ".cpp.in")),
         "-o", str(executable)], check=True, timeout=120)
    subprocess.run([executable], check=True, timeout=30)


class HardwareCallbacks(unittest.TestCase):
    def test_scanout_layout(self):
        headers = "\n".join((SOURCE / "GPUDriversAMD/Accel" / name).read_text()
                            for name in ("HWDisplay.hpp", "HWAlignManager.hpp"))
        definitions = [re.search(r"enum struct " + name + r"\b[^}]+\};", headers)[0]
                       for name in ("CRTHWDepth", "CRTHWFormat", "ATIPixelMode", "ATIFormat")]
        for name in ("AMDHWDisplayState", "ATIFEDSParamInfo2", "CRTHWSpecificInfo"):
            definitions.append(re.search(r"struct " + name + r"\n\{.*?\n\};", headers, re.S)[0])
        source = (SOURCE / "X5000.cpp").read_text()
        start = source.index("bool X5000::fixedGetDisplayInfo")
        end = source.index("void X5000::fixedGetSurfaceInfo", start)
        with tempfile.TemporaryDirectory() as temp:
            work = Path(temp)
            (work / "display-layout-types.inc").write_text("\n".join(definitions))
            (work / "display-layout-callback.inc").write_text(source[start:end].replace("X5000::", "", 1))
            compile_and_run(work, "scanout-layout")

    def test_personality_injector(self):
        source = (SOURCE / "DriverInjector.cpp").read_text()
        with tempfile.TemporaryDirectory() as temp:
            work = Path(temp)
            (work / "driver-injector-callbacks.inc").write_text(source[source.index("void DriverInjector::processPatcher"):])
            compile_and_run(work, "driver-injector")

    def test_hdmi_factory_fallbacks(self):
        source = (SOURCE / "AppleGFXHDA.cpp").read_text()
        for name in ("AppleHDAWidget", "AppleHDAFunctionGroup"):
            body = source.split(f"void* AppleGFXHDA::wrapCreate{name}(", 1)[1].split("\n}", 1)[0]
            self.assertIn(f"FunctionCast(wrapCreate{name}, singleton().orgCreate{name})(devId)", body)

    def test_backlight_gate_precedes_registration_and_routing(self):
        source = (SOURCE / "Backlight.cpp").read_text()
        init = source.split("void Backlight::init()", 1)[1].split("\n}", 1)[0]
        self.assertLess(init.index('PE_parse_boot_argn("AMDBacklight"'), init.index("this->enabled = bkltArg != 0"))
        self.assertLess(init.index("if (!this->enabled) { return; }"), init.index("lilu.onKextLoadForce"))
        route = source.split("void Backlight::processKext(", 1)[1].split("\n}", 1)[0]
        self.assertLess(route.index("if (!this->enabled) { return; }"), route.index("if (kext"))


if __name__ == "__main__":
    unittest.main()
