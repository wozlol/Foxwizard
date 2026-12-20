FoxWizard firmware, the current release

These are the three firmware files that run on a FoxWizard, the same ones woz.lol/fox installs. Every FoxWizard runs the main firmware. The Hella also runs the other two.

foxwizard-firmware-2.38.uf2        Main firmware 2.38, every FoxWizard. Source: FoxWizard_Main, tag v2.38.
foxwizard-host-13.uf2              USB Host side 13, the Hella's right USB port. Source: FoxWizard_USB_Host.
foxwizard-bluetooth-18-full.bin    Bluetooth side 18, the Hella's Bluetooth and left USB port. Source: FoxWizard_Bluetooth, tag bluetooth-18.

The USB Host side file is tested on hardware. Bluetooth side 18 is tested on hardware. Main firmware 2.38 is tested on hardware.

The easy way: open https://woz.lol/fox/ in Chrome, connect the FoxWizard, and click the yellow badge, then Update Now. It updates all three.

By hand: the main firmware steps are in MANUAL.md under Firmware Update. The USB Host side and Bluetooth side steps are in HARDWARE.md under Updating a module by hand.
