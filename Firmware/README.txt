FoxWizard firmware, the current release

These are the three firmware files that run on a FoxWizard, the same ones woz.lol/fox installs. Every FoxWizard runs the main firmware. The Hella also runs the other two.

foxwizard-firmware-2.22.uf2        Main firmware 2.22, every FoxWizard. Source: FoxWizard_Main, tag v2.22.
foxwizard-host-13.uf2              USB Host side 13, the Hella's right USB port. Source: FoxWizard_USB_Host.
foxwizard-bluetooth-17-full.bin    Bluetooth side 17, the Hella's Bluetooth and left USB port. Source: FoxWizard_Bluetooth, tag bluetooth-17.

The USB Host side file is tested on hardware. Bluetooth side 17 runs the link on either GPIO44/43 or GPIO13/12, tested on hardware wired to 13 and 12, not yet on the 44 and 43 wiring. Main firmware 2.22 is 2.21 with only the version number changed, and 2.22 itself has not been flashed on hardware.

The easy way: open https://woz.lol/fox/ in Chrome, connect the FoxWizard, and click the yellow badge, then Update Now. It updates all three.

By hand: the main firmware steps are in MANUAL.md under Firmware Update. The USB Host side and Bluetooth side steps are in HARDWARE.md under Updating a module by hand.
