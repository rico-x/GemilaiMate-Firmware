# Attribution and modification notice

GemilaiMate is derived from **GaggiMate**, by **jniebuhr and the GaggiMate contributors**: https://github.com/jniebuhr/gaggimate. The original project's README specifies CC BY-NC-SA 4.0: https://creativecommons.org/licenses/by-nc-sa/4.0/.

**Gemilai adaptation, board design and maintenance: Rico-X.** Current fork: https://github.com/rico-x/GemilaiMate-Firmware. Original GemilaiMate hardware and firmware history: https://github.com/rico-x/GemilaiMate.

The fork starts from GaggiMate v1.10.0 and adds the Gemilai 3007Z boards, manufacturing files and their documentation. Shield and Compact have been tested on a low-voltage bench. Validation in the coffee machine remains pending. Third-party source and asset notices are retained.

Compact Shield hardware adaptation: Rico-X. ESP32-S3 module, USB, regulator and logic connections follow the cited manufacturers' pin tables and design guidance; all sources and package choices are recorded in `hardware/shield-compact/sources.json`. KiCad footprints and 3D models are derived from the KiCad library contributors' libraries, CC BY-SA 4.0 with the KiCad libraries exception: https://www.kicad.org/libraries/license/. Local modifications include assembly marking layers, the WROOM thermal drills and custom nominal socket/SSOP layouts. Simplified daughterboard envelopes are project-authored visual aids, not manufacturer CAD or measured clone models.
