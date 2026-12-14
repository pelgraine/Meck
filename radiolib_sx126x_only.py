# Leaves out of the build the RadioLib source folders that an SX126x board
# does not use.
#
# PlatformIO compiles every source file of a library. For RadioLib that means
# the drivers for every radio chip it supports and all of its protocol
# add-ons, even though the linker then leaves the unused ones out of the
# firmware. This script takes the folders listed below out of the compile
# list. The firmware does not change; the build has fewer files to compile.
#
# Used by [LilyGo_TDeck_Pro_Max] in variants/lilygo_tdeck_max/platformio.ini
# (extra_scripts = pre:radiolib_sx126x_only.py). The MAX's radio is an SX1262
# (RADIO_CLASS=CustomSX1262).
#
# Still compiled: RadioLib's top-level files, hal/Arduino, utils,
# modules/SX126x and protocols/PhysicalLayer. A folder that a later RadioLib
# release adds is compiled until it is listed here. If the firmware ever needs
# one of the listed folders, the link step fails with "undefined reference":
# take that folder off the list.
#
# To switch this off, delete the "pre:radiolib_sx126x_only.py" line from the
# build file.

Import("env")

# Folder names under RadioLib's src folder (RadioLib 7.8.1 layout).
UNUSED_RADIOLIB_FOLDERS = (
    "hal/ESP-IDF",
    "hal/RPiPico",
    "hal/Stm32duino",
    "modules/CC1101",
    "modules/LLCC68",
    "modules/LR11x0",
    "modules/LR2021",
    "modules/RF69",
    "modules/RFM2x",
    "modules/SX123x",
    "modules/SX127x",
    "modules/SX128x",
    "modules/Si443x",
    "modules/nRF24",
    "protocols/ADSB",
    "protocols/AFSK",
    "protocols/APRS",
    "protocols/AX25",
    "protocols/BellModem",
    "protocols/ExternalRadio",
    "protocols/FSK4",
    "protocols/Hellschreiber",
    "protocols/LoRaWAN",
    "protocols/Morse",
    "protocols/Pager",
    "protocols/Print",
    "protocols/RTTY",
    "protocols/SSTV",
)


def skip_unused_radiolib(node):
    # Returning None takes the file out of the build; returning the node
    # keeps it.
    path = node.srcnode().get_abspath().replace("\\", "/")
    if "RadioLib" in path:
        for folder in UNUSED_RADIOLIB_FOLDERS:
            if "/src/" + folder + "/" in path:
                return None
    return node


env.AddBuildMiddleware(skip_unused_radiolib, "*RadioLib*")
