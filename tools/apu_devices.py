"""APU coperte dai dati generati.

Il kext di questo ramo accetta solo `NRed::DeviceID` (0x1636); le tabelle generate restano complete perché i
controlli le confrontano voce per voce con le cache di riferimento.
"""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
DEVICES = (0x1638, 0x15D8, 0x15DD, 0x15E7, 0x1636, 0x164C)


def supported_devices():
    match = re.search(r'constexpr UInt16 DeviceID\s*=\s*(0x[0-9A-Fa-f]+);', (ROOT / 'NootedRed/NRed.hpp').read_text())
    if not match or int(match[1], 16) not in DEVICES:
        raise ValueError('NRed::DeviceID non è tra le APU coperte dai dati generati')
    return list(DEVICES)
