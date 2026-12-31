#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#define CFG_TUH_DEVICE_MAX 10
#define CFG_TUH_HID 8
enum { HID_ITF_PROTOCOL_NONE, HID_ITF_PROTOCOL_KEYBOARD, HID_ITF_PROTOCOL_MOUSE };
enum { HID_REPORT_TYPE_INPUT=1, HID_REPORT_TYPE_OUTPUT, HID_REPORT_TYPE_FEATURE };
bool tuh_hid_set_report(uint8_t,uint8_t,uint8_t,uint8_t,void*,uint16_t);
bool tuh_hid_send_report(uint8_t,uint8_t,uint8_t,const void*,uint16_t);
uint8_t tuh_hid_interface_protocol(uint8_t,uint8_t);
bool tuh_vid_pid_get(uint8_t dev, uint16_t* vid, uint16_t* pid);
