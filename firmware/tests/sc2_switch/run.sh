#!/bin/sh
# Host-side test: raw Steam Controller reports in, console-decoded Pro Controller reports out.
cd "$(dirname "$0")"; R=../../src
gcc -O1 -fsanitize=address,undefined -w -DCONFIG_SC2_SWITCHER -DCONFIG_USB -Istub -I$R -I$R/usb/usbd test.c \
  $R/usb/usbd/modes/switch_pro_proto.c $R/usb/usbh/hid/devices/vendors/valve/sc2_map.c $R/apps/usb2usb/sc2_cfg.c -lm -o /tmp/sc2_test && /tmp/sc2_test
