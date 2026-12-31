#!/bin/sh
# Host-side test: raw Steam Controller reports in, console-decoded Pro Controller reports out.
cd "$(dirname "$0")"; R=../../src
gcc -O1 -fsanitize=address,undefined -w -DCONFIG_SC2_SWITCHER -DCONFIG_USB -Istub -I$R -I$R/usb/usbd test.c \
  $R/usb/usbd/modes/switch_pro_proto.c $R/usb/usbh/hid/devices/vendors/valve/sc2_map.c $R/apps/usb2usb/sc2_cfg.c -lm -o /tmp/sc2_test && /tmp/sc2_test || exit 1
gcc -O1 -fsanitize=address,undefined -fno-sanitize=alignment -w -DCONFIG_SC2_SWITCHER -DCONFIG_USB -DDISABLE_USB_HOST -Istub_ps5 -I$R/lib/tinyusb/src -I$R -I$R/usb/usbd -I$R/apps/usb2usb test_ps5.c -lm -o /tmp/ps5_test && /tmp/ps5_test || exit 1
gcc -O1 -fsanitize=address,undefined -fno-sanitize=alignment -w -DCONFIG_SC2_SWITCHER -DCONFIG_USB -DCFG_TUH_ENABLED=1 -DCFG_TUH_HID=8 -Istub_ps5 -I$R/lib/tinyusb/src -I$R -I$R/usb/usbd test_steam.c -o /tmp/steam_test && /tmp/steam_test
